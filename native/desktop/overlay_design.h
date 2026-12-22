#pragma once
#include "indicator.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QWindow>

namespace kol {
// Shared by the desktop window and the in-app preview.
constexpr int controlDwellMs = 170;
constexpr int controlLeaveMs = 100;
constexpr int controlFadeMs = 55;
inline const QString captionSample = QStringLiteral("Your words as you speak");
bool systemReducedMotion();
void showFloatingWindow(QWindow* window);
QPoint overlayOrigin(const QRect& area, const QSize& window, const QString& position, int margin);
void positionOverlay(QWindow* window, const QString& position, int margin, const QString& scope);
Levels simulatedLevels(qint64 ms, const QJsonArray& peaks = {});
QJsonArray previewLevels(int environment);
IndicatorFrame loopingLevels(qint64 ms, int smoothness = 35);
struct OverlayCaption {
    QRectF pill;
    qreal overflow = 0;
};
struct OverlayIndicators {
    bool timer, meter, marker;
};
struct OverlayDesign {
    QJsonObject values;
    QString position, shape, recordingColor, loadingColor, background, border, foreground;
    // Only the frame and meter stretch. Labels, dots and controls keep their aspect ratio.
    qreal scale = 1, width = 242, height = 62;
    bool reduced = false;
    explicit OverlayDesign(const QJsonObject& prefs = {});
    QSizeF contentSize(bool words) const;
    QPointF offset(bool words) const;
    QRectF body() const { return QRectF(width * 6 / 242, height * 5 / 62, width * 230 / 242, height * 50 / 62); }
    QRectF controls() const { return QRectF((width - 242) / 2, body().center().y() - 30, 242, 62); }
    OverlayCaption caption(const QString& words) const;
    QString label(const QString& stage, const QString& detail) const;
    OverlayIndicators indicators(bool recording, bool hasLabel, qint64 durationMs = 0) const;
    qint64 exampleDuration(bool recording, qint64 elapsed) const;
};
struct OverlayScene {
    QString stage, detail, words;
    qreal scrollBack = 0;
    qint64 ms = 0, duration = 0;
    IndicatorFrame audio;
    bool controls = false, imageAction = false, attached = false;
    int hover = 0, pressed = 0;
    qreal opacity = 1;
};
// The shell, shadow and transcript are stable across many meter frames.
// Keep a single raster per surface and drop it when the overlay is dismissed.
struct OverlayBackdrop {
    IndicatorCache indicatorCache;
    QImage pixels;
    QTransform transform;
    QJsonObject preferences;
    QString words;
    qreal scrollBack = 0;
};
void drawOverlay(QPainter& p, const OverlayDesign& design, const OverlayScene& scene,
                 OverlayBackdrop* backdrop = nullptr);
} // namespace kol
