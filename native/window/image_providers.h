#pragma once
#include "core/profiles.h"
#include "desktop/icons.h"
#include "desktop/overlay_design.h"
#include <QMutex>
#include <QPainter>
#include <QQuickImageProvider>

namespace kol {
class GlyphProvider final : public QQuickImageProvider {
  public:
    GlyphProvider() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override {
        const auto image = iconImage(id.section('/',0,0), QColor("#" + id.section('/',1,1)),
                                     qBound(1, requested.width(), 512));
        if (size)
            *size = image.size();
        return image;
    }
};
// The window has one overlay editor. Share a single design and audio envelope
// across its preview and the visible thumbnails. URLs only carry a revision,
// animation time and style. No per-frame serialization or filesystem access.
class IndicatorPreview final : public QQuickImageProvider {
  public:
    IndicatorPreview() : QQuickImageProvider(Image) {}
    QVariantMap configure(const QVariantMap& options, const QVariantList& peaks, bool loading) {
        QMutexLocker lock(&mutex_);
        const auto prefs = QJsonObject::fromVariantMap(options);
        recordingDesign_ = OverlayDesign(prefs);
        loadingDesign_ = prefs["loadingOverrides"].toObject().isEmpty()
                             ? recordingDesign_ : OverlayDesign(loadingValues(prefs));
        const auto& design = loading ? loadingDesign_ : recordingDesign_;
        const auto levels = QJsonArray::fromVariantList(peaks);
        if (levels != levels_) {
            levels_ = levels;
            resetMotion();
        }
        const auto caption = design.caption(captionSample);
        return {{"revision", ++revision_},
                {"caption", caption.pill},
                {"overflow", caption.overflow},
                {"scale", design.scale},
                {"body", design.body()},
                {"controlDwell", controlDwellMs},
                {"controlLeave", controlLeaveMs},
                {"controlFade", controlFadeMs},
                {"normal", design.contentSize(false) * design.scale},
                {"words", design.contentSize(true) * design.scale}};
    }
    void release() {
        QMutexLocker lock(&mutex_);
        backdrop_ = {};
        recordingCache_ = loadingCache_ = {};
        levels_ = {};
        resetMotion();
    }
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override {
        QMutexLocker lock(&mutex_);
        const auto parts = id.split('/');
        const auto ms = parts.value(2).toLongLong();
        const bool recording = parts.value(1) == "record" || parts.value(1) == "Recording" ||
                               parts.value(1) == "Starting";
        const auto& design = recording ? recordingDesign_ : loadingDesign_;
        const auto& prefs = design.values;
        if (parts.first() == "frame") {
            OverlayScene scene;
            scene.stage = parts.value(1);
            scene.ms = ms;
            scene.duration = design.exampleDuration(recording, ms);
            scene.controls = parts.value(4) == "controls";
            scene.opacity = parts.value(5, "1").toDouble();
            if (prefs["preview"].toBool() && scene.stage != "Starting") {
                scene.words = captionSample;
                scene.scrollBack = parts.value(6).toDouble();
            }
            if (scene.stage == "Recording")
                scene.audio = recordingFrame(ms);
            const auto logical = design.contentSize(!scene.words.isEmpty());
            // The request already includes display scaling. Match the live
            // transform without deriving it from the shorter rounded side.
            const auto dpr = parts.value(7, "1").toDouble();
            const auto scale = design.scale * parts.value(8, "1").toDouble();
            auto factor = scale * dpr;
            // Qt can request the new pixel size before QML gets the new
            // window scale. Fit even that first frame inside the new buffer.
            if (!requested.isEmpty() && requested != (logical * scale).toSize() * dpr)
                factor = qMin(requested.width() / logical.width(), requested.height() / logical.height());
            QImage image(requested.isEmpty() ? (logical * factor).toSize() : requested,
                         QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            if (size)
                *size = image.size();
            QPainter p(&image);
            p.scale(factor, factor);
            drawOverlay(p, design, scene, &backdrop_);
            return image;
        }

        const bool reactive = !recording && prefs["loadingReactive"].toBool();
        const auto elapsed = design.reduced ? 0 : ms * prefs["overlaySpeed"].toInt(100) / 100;
        IndicatorFrame frame;
        if (recording)
            frame = recordingFrame(ms);
        else if (reactive)
            frame = loopingLevels(elapsed, prefs["visualSmoothness"].toInt(35));
        const auto pixels = requested.isEmpty() ? QSize(146, 32) : requested;
        const auto factor = qMin(pixels.width() / 146., pixels.height() / 32.);
        QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        if (size)
            *size = image.size();
        QPainter p(&image);
        p.translate((pixels.width() - 146 * factor) / 2, (pixels.height() - 32 * factor) / 2);
        p.scale(factor, factor);
        p.setRenderHint(QPainter::Antialiasing);
        drawIndicator(p, parts.first(), {6, 2, 134, 28}, elapsed, recording || reactive ? &frame : nullptr,
                      recording ? design.recordingColor : design.loadingColor,
                      prefs["visualSensitivity"].toInt(100), recording && prefs["recordingLoop"].toBool(),
                      recording ? &recordingCache_ : &loadingCache_);
        return image;
    }

  private:
    void resetMotion() {
        motion_ = {};
        lastFrame_ = -1;
    }
    IndicatorFrame recordingFrame(qint64 ms) {
        if (ms < lastFrame_)
            resetMotion();
        if (ms != lastFrame_) {
            motion_.advance(simulatedLevels(ms, levels_), lastFrame_ < 0 ? 17 : ms - lastFrame_,
                            recordingDesign_.values["visualSmoothness"].toInt(35));
            lastFrame_ = ms;
        }
        return motion_.frame();
    }
    QMutex mutex_;
    OverlayDesign recordingDesign_, loadingDesign_;
    OverlayBackdrop backdrop_;
    IndicatorCache recordingCache_, loadingCache_;
    QJsonArray levels_;
    IndicatorMotion motion_;
    qint64 lastFrame_ = -1;
    int revision_ = 0;
};
} // namespace kol
