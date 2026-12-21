#include "overlay.h"
#include <QCursor>
#include <QGuiApplication>
#include <QIcon>
#include <QImageReader>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QStyleHints>
#include <QTextLayout>
#include <algorithm>
#include <cmath>
#ifdef KOL_LAYERS
#include <LayerShellQt/Window>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace kol {
namespace {
constexpr int baseWidth = 242, baseHeight = 62;
constexpr int controlFadeMs = 110;
constexpr int exitMs = 135;
const QColor ink("#f8f8fc");
constexpr QRectF pill(6, 5, 230, 50);
constexpr QPointF finishCenter(161, 30);
QPointF cancelCenter(bool recording) {
    return {recording ? 81. : 121., 30};
}
} // namespace
void drawControls(QPainter& p, bool recording, int hover, int pressed) {
    const auto button = [&](int id, QPointF center, QColor color) {
        p.save();
        p.translate(center);
        p.setPen(Qt::NoPen);
        auto tint = color;
        tint.setAlpha(pressed == id ? 95 : hover == id ? 65 : 34);
        p.setBrush(tint);
        p.drawEllipse(QPointF(), 19, 19);
        p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        if (id == 2) {
            p.drawLine(QPointF(-8,-5), QPointF(8,-5));
            p.drawLine(QPointF(-3,-8), QPointF(3,-8));
            QPainterPath bin;
            bin.moveTo(-6,-5);
            bin.lineTo(-5,6);
            bin.quadTo(-5,8,-3,8);
            bin.lineTo(3,8);
            bin.quadTo(5,8,5,6);
            bin.lineTo(6,-5);
            p.drawPath(bin);
            for (int x : {-2,2}) p.drawLine(QPointF(x,-1.5), QPointF(x,4));
        } else {
            p.setBrush(color);
            p.drawRoundedRect(QRectF(-6,-6,12,12),2,2);
        }
        p.restore();
    };
    button(2, cancelCenter(recording), QColor("#ff737b"));
    if (recording) button(1, finishCenter, QColor("#55df98"));
}
namespace {
// Exact update of two cascaded exponential filters for a held target. Compute
// the weights once per frame so a dropped repaint doesn't change the response.
struct Response {
    double follow, damp, carry;
    Response(qint64 elapsed, double time, double damping)
        : follow(std::exp(-elapsed / time)), damp(std::exp(-elapsed / damping)),
          carry(time / (time - damping) * (follow - damp)) {}
    void apply(float target, float& envelope, float& display) const {
        const auto delta = envelope - target;
        display = target + (display - target) * damp + delta * carry;
        envelope = target + delta * follow;
    }
};
} // namespace

void IndicatorMotion::advance(const Levels& sample, qint64 elapsedMs, int smoothness) {
    // Empty updates let the current frame decay as silence.
    const auto& input = sample.bars;
    if (input.isEmpty() && display_.bars.isEmpty())
        return;
    double energy = 0;
    float peak = 0;
    for (const auto bar : input) {
        energy += bar * bar;
        peak = qMax(peak, bar);
    }
    const auto amplitude = input.isEmpty() ? 0.f : float(std::sqrt(energy / input.size()));
    if (smoothness <= 0) {
        display_ = envelope_ = {input, amplitude, peak};
        bytes_ = sample.bytes;
        return;
    }

    // Track each syllable as the audio window scrolls, but ease the final
    // pixels in place. A buffer can move by several bars between two paints.
    auto& bars = envelope_.bars;
    if (bytes_ >= WaveWindowBytes && sample.bytes > bytes_ && !bars.isEmpty()) {
        const double shift = double(sample.bytes - bytes_) * bars.size() / WaveWindowBytes;
        for (int i = 0; i < bars.size(); ++i) {
            const double previous = qMin(i + shift, double(bars.size() - 1));
            const int left = int(previous);
            bars[i] = std::lerp(bars[left], bars.value(left + 1, bars[left]), float(previous - left));
        }
    }
    bytes_ = sample.bytes;
    if (!input.isEmpty()) {
        bars.resize(input.size());
        display_.bars.resize(input.size());
    }

    const auto dt = qMax<qint64>(0, elapsedMs);
    const double scale = smoothness / 50.;
    const double riseMs = 65 * scale, fallMs = 200 * scale;
    const Response attack(dt, riseMs, 32 * scale), release(dt, fallMs, 32 * scale);
    const float neighbor = .15f * qMin(1., scale);
    for (int i = 0; i < bars.size(); ++i) {
        const auto value = input.value(i);
        const auto target =
            value + neighbor * (input.value(i - 1, value) + input.value(i + 1, value) - 2 * value);
        (target > bars[i] ? attack : release).apply(target, bars[i], display_.bars[i]);
    }
    (peak > envelope_.peak ? attack : release).apply(peak, envelope_.peak, display_.peak);
    // Keep the gentler second stage of the two continuous speech curves.
    const Response curve(dt, amplitude > envelope_.amplitude ? riseMs : fallMs, 85 * scale);
    curve.apply(amplitude, envelope_.amplitude, display_.amplitude);
}

void drawIndicator(QPainter& p, const QString& style, QRectF box, qint64 ms, const IndicatorFrame* audio,
                   const QString& palette, int sensitivity) {
    constexpr auto tau = 6.283185307179586;
    const auto phase = tau * (ms % 3000) / 3000.;
    const auto center = box.center().y();
    const auto xAt = [&](double t) { return box.left() + box.width() * t; };
    // waveform() already uses a logarithmic scale. Leave headroom for louder syllables.
    const double gain = sensitivity / 100.;
    const bool curved = style == "sine" || style == "line";
    const bool meter = style == "level";
    const bool studio = style == "studio";
    const auto peak = [&](double t) {
        if (!audio)
            return .15 + .85 * std::pow(.5 + .5 * std::cos(t * tau - phase), 2);
        double raw;
        if (curved)
            raw = audio->amplitude;
        else if (meter)
            raw = audio->peak;
        else {
            const double position = t * qMax(0, int(audio->bars.size()) - 1);
            const int left = int(position);
            const auto a = audio->bars.value(left);
            const auto b = audio->bars.value(left + 1, a);
            raw = a + (b - a) * (position - left);
        }
        raw = qBound(0., raw, 1.);
        const auto adjusted = gain * raw / (1 + (gain - 1) * raw);
        return studio ? std::pow(adjusted, 1.35) : adjusted;
    };
    p.save();
    p.setPen(Qt::NoPen);
    const auto stops = palette.split(',');
    QBrush brush{QColor(stops.first())};
    if (stops.size() > 1) {
        QLinearGradient colors(box.topLeft(), box.topRight());
        for (int i = 0; i < stops.size(); ++i)
            colors.setColorAt(double(i) / (stops.size() - 1), QColor(stops[i]));
        brush = QBrush(colors);
    }
    p.setBrush(brush);
    if (style == "line" && !audio) {
        const int count = qMax(5, qRound(box.width() / 5));
        for (int i = 0; i <= count; ++i) {
            const auto t = double(i) / count;
            const auto glow = std::pow(.5 + .5 * std::cos(tau * t - phase * 2), 8.);
            p.setOpacity(.32 + .68 * glow);
            p.drawEllipse(QPointF(xAt(t), center), 1.25 + 2.5 * glow, 1.25 + 2.5 * glow);
        }
    } else if (style == "ribbon" || style == "scope") {
        const bool scope = style == "scope";
        p.setBrush(Qt::NoBrush);
        const int steps = qMax(32, qRound(box.width()));
        for (int line = 0; line < (scope ? 1 : 2); ++line) {
            QPainterPath path;
            for (int i = 0; i <= steps; ++i) {
                const double t = double(i) / steps;
                const double wave =
                    scope ? (audio ? std::sin(48 * t + phase * 6) * peak(t) : std::sin(44 * t - phase * 2) * peak(t))
                          : std::sin(tau * 1.5 * t - phase + (line ? (audio ? 1.4 : tau / 2) : 0)) *
                                std::sin(tau * .5 * t) * (audio ? .12 + .88 * peak(t) : .88);
                const QPointF pt(xAt(t), center - 11 * wave);
                if (!i)
                    path.moveTo(pt);
                else
                    path.lineTo(pt);
            }
            p.setOpacity(line ? .58 : 1.);
            p.setPen(QPen(brush, scope ? 1.6 : 2.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(path);
        }
        if (scope && !audio) {
            p.setPen(QPen(brush, 2.0));
            const double x = xAt(phase / tau);
            p.drawLine(QPointF(x, center - 10), QPointF(x, center + 10));
        }
    } else if (style == "echo") {
        const auto r = qMin(3.5, box.width() / 28.);
        p.drawEllipse(box.center(), r, r);
        p.setBrush(Qt::NoBrush);
        const int count = qMax(3, qRound(box.width() / 16));
        for (int i = 0; i < count; ++i) {
            const double t = double(i + 1) / count;
            const double level = audio ? peak(1 - t) : .5 + .5 * std::cos(t * tau - phase * 2);
            const auto dy = 2 + 9 * level;
            p.setOpacity(.17 + .83 * level);
            p.setPen(QPen(brush, 2.5, Qt::SolidLine, Qt::RoundCap));
            for (const auto side : {-1, 1}) {
                const double x = xAt(.5 + side * t * .46);
                QPainterPath arc;
                arc.moveTo(x, center - dy);
                arc.quadTo(x + side * 5, center, x, center + dy);
                p.drawPath(arc);
            }
        }
    } else if (style == "fireflies") {
        // Deterministic seeds keep the orbits continuous when frames are dropped.
        for (int i = 0; i < 22; ++i) {
            const double seed = i * 2.399963;
            const double t = (i + .5) / 22;
            const double angle = seed + phase * (1 + i % 2);
            const auto level = peak(t);
            const double x = audio ? t : .5 + .46 * std::cos(angle);
            const double y =
                audio ? 7 - level * (9 + 8 * std::sin(angle)) : 10 * std::sin(angle) * (i % 2 ? 1. : .56);
            const auto r = 1. + 1.4 * level;
            p.setOpacity(.38 + .62 * level);
            p.drawEllipse(QPointF(xAt(x), center + y), r, r);
        }
    } else if (style == "prism") {
        const int count = qMax(5, qRound(box.width() / 10));
        for (int i = 0; i < count; ++i) {
            const double t = (i + .5) / count;
            const double level = audio ? peak(1 - std::abs(2 * t - 1)) : peak(t);
            const auto x = xAt(t), w = box.width() / count * .46, h = 2 + 10 * level;
            const QPointF left(x - w, center), right(x + w, center);
            p.setOpacity(.36 + .64 * level);
            p.drawPolygon(QPolygonF{left, QPointF(x, center - h), right});
            p.setOpacity(.16 + .52 * level);
            p.drawPolygon(QPolygonF{left, QPointF(x, center + h), right});
        }
    } else if (curved) {
        const double amplitude = audio ? 2 + 9 * peak(.5) : 7;
        QPainterPath curve;
        const int steps = style == "line" ? qRound(box.width() / 5) : qRound(box.width());
        for (int i = 0; i <= steps; ++i) {
            const double t = double(i) / steps;
            const auto y = center - amplitude * std::sin(tau * 1.5 * t - phase) * std::sin(tau * .5 * t);
            if (style == "line")
                p.drawEllipse(QPointF(xAt(t), y), 1.55, 1.55);
            else if (i == 0)
                curve.moveTo(xAt(t), y);
            else
                curve.lineTo(xAt(t), y);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(brush, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(curve);
    } else if (style == "dots") {
        for (int i = 0; i < 5; ++i) {
            const auto t = i / 4.;
            const auto intensity = peak(t * .8);
            const auto radius = 2 + 2.3 * intensity;
            p.setOpacity(.5 + .5 * intensity);
            p.drawEllipse(QPointF(xAt(.14 + .72 * t), center + 2 - 5 * intensity), radius, radius);
        }
    } else {
        const auto count = qRound(box.width() / (style == "wave" ? 4 : 6));
        const double pitch = box.width() / count;

        for (int i = 0; i < count; ++i) {
            const auto t = double(i) / count;
            const auto value = peak(t);
            const auto x = xAt(t);
            if (meter) {
                const QRectF segment(x, center - 7, pitch - 1.6, 14);
                const auto lit = audio ? qBound(0., value * count - i, 1.) : double(value > .38);
                if (lit < 1) {
                    p.setBrush(QColor("#333d47"));
                    p.drawRoundedRect(segment, 1.8, 1.8);
                }
                if (lit > 0) {
                    p.setOpacity(lit);
                    p.setBrush(brush);
                    p.drawRoundedRect(segment, 1.8, 1.8);
                    p.setOpacity(1);
                }
            } else if (studio) {
                for (int j = 0; j < 6; ++j) {
                    const auto lit = qBound(0., 1. + value * 5 - j, 1.);
                    p.setOpacity(.11 + .89 * lit);
                    p.drawRoundedRect(QRectF(x, center + 9 - j * 4, pitch - 1.4, 2.6), 1, 1);
                }
            } else {
                const auto h = 3 + value * 22;
                p.setOpacity(.55 + .45 * value);
                p.drawRoundedRect(QRectF(x, center - h / 2, pitch * .66, h), 1.3, 1.3);
            }
        }
    }
    p.restore();
}
QIcon appIcon() {
    QIcon icon;
    for (int size : {16, 22, 32, 48, 64, 128, 256}) {
        QImageReader reader(":/kol.svg");
        reader.setScaledSize(QSize(size, size));
        icon.addPixmap(QPixmap::fromImage(reader.read()));
    }
    return icon;
}
Overlay::Overlay() {
    setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
             Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint);
    auto format = requestedFormat();
    format.setAlphaBufferSize(8);
    setFormat(format);
    setTitle("Kol dictation");
    resize(baseWidth, baseHeight);
    problemTimeout_.setSingleShot(true);
    connect(&problemTimeout_, &QTimer::timeout, this, [this] { state(Dictation::State::Idle); });
    capacityTimeout_.setSingleShot(true);
    connect(&capacityTimeout_, &QTimer::timeout, this, [this] { update(); });
    tick_.setTimerType(Qt::PreciseTimer);
    dismiss_.setSingleShot(true);
    connect(&dismiss_, &QTimer::timeout, this, &Overlay::finishExit);
    connect(&tick_, &QTimer::timeout, this, [this] {
        if (!exit_.isValid() && inside_ && fade_.isValid() && fade_.elapsed() >= controlFadeMs)
            tick_.stop();
        update();
    });
    connect(this, &QWindow::screenChanged, this, [this] {
        if (isVisible())
            position();
    });
}
void Overlay::configure(const QJsonObject& preferences) {
    if (exit_.isValid())
        finishExit();
    if (!problem_.isEmpty())
        state(Dictation::State::Idle);
    scale_ = preferences["scale"].toDouble(100) / 100.;
    placement_ = preferences["overlay"].toString("bottom");
    style_ = preferences["style"].toString("wave");
    const auto shape = preferences["pillShape"].toString();
    radius_ = shape == "square" ? 4 : shape == "rounded" ? 14 : 25;
    sensitivity_ = preferences["visualSensitivity"].toInt(100);
    smoothness_ = preferences["visualSmoothness"].toInt(50);
    loadingStyle_ = preferences["loadingStyle"].toString("sine");
    const auto accent = preferences["accentColor"].toString("#48bc78");
    recordingColor_ = preferences["recordingColor"].toString();
    loadingColor_ = preferences["loadingColor"].toString();
    if (recordingColor_.isEmpty()) recordingColor_ = accent;
    if (loadingColor_.isEmpty()) loadingColor_ = accent;
    timer_ = preferences["timer"].toBool();
    hoverControls_ = preferences["hoverControls"].toBool(true);
    setFlag(Qt::WindowTransparentForInput, !hoverControls_);
    meter_ = preferences["meter"].toBool(true);
    statusWords_ = preferences["statusWords"].toBool();
    previewEnabled_ = preferences["preview"].toBool();
    if (!previewEnabled_)
        preview({});
    reduced_ = preferences["reduceMotion"].toBool();
    layoutQueue();
    if (isVisible()) {
        position();
        animation();
        update();
    }
}
bool Overlay::recording() const {
    return status_ == Dictation::State::Recording || status_ == Dictation::State::Starting;
}
void Overlay::animation() {
    if (exit_.isValid())
        return;
    if (!isVisible() || reduced_ || !problem_.isEmpty() || status_ == Dictation::State::NeedsAttention) {
        tick_.stop();
        return;
    }
    if (inside_ && status_ != Dictation::State::Cancelling) {
        if (fade_.isValid() && fade_.elapsed() < controlFadeMs)
            tick_.start(16);
        else
            tick_.stop();
    } else if (status_ == Dictation::State::Selecting || (status_ == Dictation::State::Recording && !meter_)) {
        tick_.stop();
    } else {
        tick_.start(17);
    }
}
void Overlay::levels(const Levels& sample) {
    const auto changed = sample_.milliseconds() / 1000 != sample.milliseconds() / 1000;
    sample_ = sample;
    if (isVisible() && recording() && !inside_ && !tick_.isActive() &&
        ((meter_ && !reduced_) || (timer_ && changed)))
        update();
}
void Overlay::position() {
    const auto top = placement_ == "top";
    const int margin = qRound(22 * scale_);
#ifdef KOL_LAYERS
    if (QGuiApplication::platformName().startsWith("wayland")) {
        using Window = LayerShellQt::Window;
        auto* layer = Window::get(this);
        if (layer) {
            layer->setScope("kol-dictation");
            layer->setLayer(Window::LayerOverlay);
            layer->setExclusiveZone(0);
            layer->setKeyboardInteractivity(Window::KeyboardInteractivityNone);
            layer->setAnchors(top ? Window::AnchorTop : Window::AnchorBottom);
            layer->setMargins(QMargins(0, top ? margin : 0, 0, top ? 0 : margin));
            layer->setDesiredSize(size());
            return;
        }
    }
#endif
    auto* current = QGuiApplication::screenAt(QCursor::pos());
    if (!current)
        current = screen();
    if (!current)
        return;
    const auto area = current->availableGeometry();
    setPosition(area.center().x() - width() / 2,
                top ? area.top() + margin : area.bottom() - height() - margin);
}
int Overlay::stackHeight() const {
    return stacked_.size() * 22 + (issue_.isEmpty() ? 0 : 46);
}
QPointF Overlay::bodyOffset() const {
    return {(width() / scale_ - (text_.isEmpty() ? baseWidth : 430)) / 2., double(stackHeight())};
}
void Overlay::layoutQueue() {
    const int w = qMax(text_.isEmpty() ? baseWidth : 430, issue_.isEmpty() ? 0 : 368);
    const int h =
        stackHeight() +
        (issue_.isEmpty() || activeId_ != blockedId_ ? (text_.isEmpty() ? baseHeight : 120) : 2);
    const QSize target(qRound(w * scale_), qRound(h * scale_));
    if (target != size()) {
        resize(target);
        if (isVisible())
            position();
    }
    setFlag(Qt::WindowTransparentForInput, !hoverControls_ && issue_.isEmpty() && !imageAction_);
    update();
}
void Overlay::queue(const QJsonArray& jobs, Dictation::State current, const QString& selecting) {
    if (jobs.size() < 5)
        capacityTimeout_.stop();
    if (exit_.isValid())
        finishExit();
    const auto old = activeId_;
    const auto oldBlocked = blockedId_;
    const auto oldImage = imageId_;
    // A crop can belong to a later clip while delivery waits at the head.
    // Keep live mic controls available, but never skip a different image.
    const bool focusPicker = !selecting.isEmpty() && current != Dictation::State::Starting &&
                             current != Dictation::State::Recording;
    stacked_.clear();
    activeId_.clear();
    blockedId_.clear();
    imageId_.clear();
    imageAction_ = attached_ = lateImage_ = false;
    issue_.clear();
    for (int i = 0; i < jobs.size(); ++i) {
        const auto job = jobs.at(i).toObject();
        const auto id = job["id"].toString();
        const auto state = job["state"].toString();
        const bool active = focusPicker ? id == selecting : job["active"].toBool();
        if (active) {
            activeId_ = id;
            imageAction_ = !selecting.isEmpty() || (job["wantsImage"].toBool() && state != "Cleaning" &&
                                                    state != "NeedsAttention");
            imageId_ = selecting.isEmpty() ? id : selecting;
            attached_ = selecting.isEmpty() && job["hasImage"].toBool();
        }
        if (i == 0 && state == "NeedsAttention") {
            issue_ = job["issue"].toString();
            lateImage_ = issue_ == "Screenshot" && job["hasImage"].toBool();
            blockedId_ = id;
        } else if (!active) {
            const QString label = state == "Selecting"        ? "Selecting area"
                                  : state == "Waiting"        ? "Waiting to paste"
                                  : state == "Cleaning"       ? "Cleaning up"
                                  : state == "Inserting"      ? "Pasting"
                                  : state == "NeedsAttention" ? "Needs attention"
                                                              : "Transcribing";
            stacked_.append(QString("%1 · %2").arg(i + 1).arg(label));
        }
    }
    if (old != activeId_ || oldBlocked != blockedId_ || oldImage != imageId_) {
        hover_ = pressed_ = 0;
        inside_ = false;
        text_.clear();
        if (old != activeId_) {
            sample_ = {};
            motion_ = {};
            clock_.start();
            lastFrame_ = 0;
        }
    }
    layoutQueue();
    state(focusPicker ? Dictation::State::Selecting : current);
}
bool Overlay::showCapacity() {
    if (!isVisible() || stacked_.isEmpty())
        return false;
    // Borrow a status row so the Retry/Skip buttons never move under the cursor.
    capacityTimeout_.start(2200);
    update();
    return true;
}
void Overlay::paintQueue(QPainter& p) const {
    p.save();
    const auto mid = width() / scale_ / 2.;
    auto font = QGuiApplication::font();
    font.setPixelSize(12);
    p.setFont(font);
    for (int i = 0; i < stacked_.size(); ++i) {
        const auto w = 186. + 8 * i;
        p.setBrush(QColor("#161b22"));
        p.setPen(QColor("#30363d"));
        p.drawRoundedRect(QRectF(mid - w / 2., 22 * i + 1, w, 34), 15, 15);
        const bool full = i == 0 && capacityTimeout_.isActive();
        p.setPen(QColor(full ? "#ffcc80" : "#b1bac4"));
        p.drawText(QRectF(mid - w / 2., 22 * i + 1, w, 23), Qt::AlignCenter,
                   full ? QStringLiteral("Five dictations pending") : stacked_.at(i));
    }
    if (!issue_.isEmpty()) {
        p.translate(mid - 184, stacked_.size() * 22);
        p.setBrush(QColor("#161b22"));
        p.setPen(QColor("#66512c"));
        p.drawRoundedRect(QRectF(2, 2, 364, 42), 17, 17);
        p.setPen(QColor("#ffcc80"));
        const QString title = issue_ == "Enter"        ? "Enter not sent"
                              : issue_ == "Copy"       ? "Copy failed"
                              : issue_ == "Clipboard"  ? "Next copy ready"
                              : issue_ == "Paste"      ? "Check paste"
                              : issue_ == "Cleanup"    ? "Cleanup failed"
                              : lateImage_             ? "Image ready"
                              : issue_ == "Screenshot" ? "Screenshot"
                                                       : "Transcription failed";
        p.drawText(QRectF(14, 4, 120, 38), Qt::AlignVCenter, title);
        const auto action = [&](int button, int left, int width, const QString& label) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(hover_ == button ? "#374653" : "#242c35"));
            p.drawRoundedRect(QRectF(left + 2, 8, width - 4, 30), 11, 11);
            p.setPen(ink);
            p.drawText(QRectF(left, 8, width, 30), Qt::AlignCenter, label);
        };
        action(5, 134, 68, issue_ == "Clipboard" ? "Copy" : lateImage_ ? "Use image" : "Retry");
        if (issue_ == "Paste" || issue_ == "Screenshot" || issue_ == "Cleanup")
            action(6, 202, 104,
                   issue_ == "Paste"     ? "Copy instead"
                   : issue_ == "Cleanup" ? "Use original"
                                         : "Without image");
        action(7, 306, 54, "Skip");
    }
    p.restore();
}
void Overlay::preview(const QString& value) {
    if (exit_.isValid())
        return;
    const auto next = previewEnabled_ && placement_ != "off" && status_ != Dictation::State::Idle
                          ? value.right(600).simplified()
                          : QString{};
    if (text_ == next)
        return;
    const bool resizeNeeded = text_.isEmpty() != next.isEmpty();
    text_ = next;
    if (resizeNeeded)
        layoutQueue();
    update();
}
bool Overlay::problem(const QString& message, const QString& id) {
    if (placement_ == "off" || message.isEmpty())
        return false;
    if (exit_.isValid())
        finishExit();
    tick_.stop();
    status_ = Dictation::State::Idle;
    text_.clear();
    pressed_ = hover_ = 0;
    inside_ = false;
    problem_ = message.simplified();
    reviewId_ = id;
    setFlag(Qt::WindowTransparentForInput, false);
    const int width = problem_.size() <= 16 ? 172 : 288;
    resize(qRound(width * scale_), qRound(44 * scale_));
    position();
    show();
    update();
    problemTimeout_.start(3200);
    return true;
}
void Overlay::finishExit() {
    dismiss_.stop();
    tick_.stop();
    exit_.invalidate();
    hide();
    setFlag(Qt::WindowTransparentForInput, !hoverControls_);
    frame_ = {};
    text_.clear();
    activeId_.clear();
    blockedId_.clear();
    imageId_.clear();
    stacked_.clear();
    issue_.clear();
    imageAction_ = attached_ = false;
    inside_ = false;
    resize(qRound(baseWidth * scale_), qRound(baseHeight * scale_));
}
void Overlay::suppress(bool hidden, QScreen* display) {
    suppressed_ = hidden;
    if (hidden) {
        hide();
        animation();
    } else if (status_ != Dictation::State::Idle) {
        if (display && !isVisible())
            setScreen(display);
        state(status_);
        // Mapping an existing X11 surface restores its previous stacking
        // order underneath the new area picker. Wayland uses LayerOverlay.
        if (isVisible() && !QGuiApplication::platformName().startsWith("wayland"))
            raise();
    }
}
void Overlay::state(Dictation::State next) {
    if (exit_.isValid()) {
        if (next == Dictation::State::Idle)
            return;
        finishExit();
    }
    if (next == Dictation::State::Idle || placement_ == "off") {
        const bool fadeOut = isVisible() && !reduced_ && placement_ != "off" &&
                             problem_.isEmpty() && !frame_.isNull();
        status_ = Dictation::State::Idle;
        problemTimeout_.stop();
        problem_.clear();
        reviewId_.clear();
        pressed_ = hover_ = 0;
        inside_ = false;
        unsetCursor();
        if (fadeOut) {
            exit_.start();
            tick_.start(16);
            dismiss_.start(exitMs + 100); // Fallback if the surface stops receiving paint events.
        } else {
            finishExit();
        }
        return;
    }
    if (!problem_.isEmpty()) {
        problemTimeout_.stop();
        setFlag(Qt::WindowTransparentForInput, !hoverControls_);
        problem_.clear();
        reviewId_.clear();
        pressed_ = hover_ = 0;
        inside_ = false;
        unsetCursor();
        layoutQueue();
        if (isVisible()) position();
    }
    const auto old = status_;
    status_ = next;
    if (old != next) {
        pressed_ = hover_ = 0;
        unsetCursor();
    }
    if (old == Dictation::State::Idle) {
        frame_ = {};
        initialEnter_ = recording();
        waitForExit_ = false;
        fade_.invalidate();
        sample_ = {};
        motion_ = {};
        lastFrame_ = 0;
        clock_.start();
    }
    if (!isVisible() && !suppressed_) {
        position();
#ifdef Q_OS_WIN
        create();
        const HWND hwnd = reinterpret_cast<HWND>(winId());
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
                          GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
#endif
        show();
    }
    animation();
    update();
}
int Overlay::button(QPointF point) const {
    if (exit_.isValid())
        return 0;
    if (!problem_.isEmpty()) {
        if (!QRectF(0, 0, width(), height()).contains(point)) return 0;
        return point.x() >= width() - 40 * scale_ || reviewId_.isEmpty() ? 4 : 3;
    }
    point /= scale_;
    if (!issue_.isEmpty()) {
        auto pt = point - QPointF(width() / scale_ / 2. - 184, stacked_.size() * 22);
        if (pt.y() >= 7 && pt.y() <= 39) {
            if (pt.x() >= 134 && pt.x() < 202)
                return 5;
            if (pt.x() >= 202 && pt.x() < 306 &&
                (issue_ == "Paste" || issue_ == "Screenshot" || issue_ == "Cleanup"))
                return 6;
            if (pt.x() >= 306 && pt.x() < 360)
                return 7;
        }
        if (activeId_ == blockedId_)
            return 0;
    }
    point -= bodyOffset();
    if (!text_.isEmpty())
        point -= QPointF(94, placement_ == "top" ? 0 : 58);
    if (!inside_ || status_ == Dictation::State::Cancelling)
        return 0;
    if (imageAction_ && QLineF(point, QPointF(205, 30)).length() <= 19)
        return 8;
    if (!hoverControls_ || status_ == Dictation::State::Selecting)
        return 0;
    if (recording() && QLineF(point, finishCenter).length() <= 22)
        return 1;
    if (QLineF(point, cancelCenter(recording())).length() <= 22)
        return 2;
    return 0;
}
void Overlay::mousePressEvent(QMouseEvent* event) {
    pressed_ = event->button() == Qt::LeftButton ? button(event->position()) : 0;
    update();
}
void Overlay::mouseReleaseEvent(QMouseEvent* event) {
    const auto clicked = std::exchange(pressed_, 0);
    if (clicked && event->button() == Qt::LeftButton && clicked == button(event->position())) {
        if (clicked >= 5) {
            const auto action = clicked == 5          ? "retry"
                                : clicked == 7        ? "skip"
                                : clicked == 8        ? "omit"
                                : issue_ == "Paste"   ? "copy"
                                : issue_ == "Cleanup" ? "raw"
                                                      : "omit";
            emit resolve(clicked == 8 ? imageId_ : blockedId_, action);
        } else if (clicked == 4) {
            state(Dictation::State::Idle);
        } else if (clicked == 3) {
            const auto id = reviewId_;
            state(Dictation::State::Idle);
            emit review(id);
        } else if (clicked == 1)
            emit stop();
        else
            emit cancel();
    }
    update();
}
void Overlay::mouseMoveEvent(QMouseEvent* event) {
    pointer(event->position());
}
void Overlay::pointer(QPointF point) {
    if (exit_.isValid())
        return;
    auto local = point / scale_ - bodyOffset();
    if (!text_.isEmpty())
        local -= QPointF(94, placement_ == "top" ? 0 : 58);
    const bool wasInside = inside_;
    const bool overPill = pill.contains(local);
    if (!overPill)
        waitForExit_ = false;
    inside_ = (hoverControls_ || imageAction_) && overPill && !waitForExit_ && problem_.isEmpty() &&
              status_ != Dictation::State::Cancelling;
    if (wasInside != inside_) {
        if (inside_)
            fade_.start();
        else
            fade_.invalidate();
        animation();
    }
    const auto hit = button(point);
    if (wasInside != inside_ || hover_ != hit) {
        hover_ = hit;
        setCursor(hit ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}
bool Overlay::event(QEvent* event) {
    if (event->type() == QEvent::Enter) {
        // Wayland reports the initial pointer location on map, not before show().
        if (initialEnter_ && clock_.elapsed() < 150)
            waitForExit_ = true;
        initialEnter_ = false;
        pointer(static_cast<QEnterEvent*>(event)->position());
    }
    if (event->type() == QEvent::Leave) {
        initialEnter_ = waitForExit_ = false;
        fade_.invalidate();
        inside_ = false;
        animation();
        pressed_ = hover_ = 0;
        unsetCursor();
        update();
    }
    return QRasterWindow::event(event);
}
void Overlay::paintEvent(QPaintEvent*) {
    if (recording() && meter_ && !reduced_) {
        const auto now = clock_.elapsed();
        motion_.advance(sample_, now - lastFrame_, smoothness_);
        lastFrame_ = now;
    }
    if (status_ == Dictation::State::Idle) {
        const bool finalFrame = exit_.isValid() && exit_.elapsed() >= exitMs;
        QPainter painter(this);
        paint(painter);
        if (finalFrame && tick_.isActive()) {
            tick_.stop();
            dismiss_.start(20); // Let the transparent frame reach the compositor.
        }
        return;
    }
    // Keep the last presented pixels, including hover controls and preview.
    // Reuse the backing image so ending a session never recomputes its visual.
    const auto ratio = devicePixelRatio();
    if (frame_.size() != size() * ratio || frame_.devicePixelRatio() != ratio) {
        frame_ = QImage(size() * ratio, QImage::Format_ARGB32_Premultiplied);
        frame_.setDevicePixelRatio(ratio);
    }
    {
        QPainter buffer(&frame_);
        paint(buffer);
    }
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.drawImage(QPoint{}, frame_);
}
void Overlay::paint(QPainter& p) const {
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(QRect(QPoint{}, size()), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    if (status_ == Dictation::State::Idle && problem_.isEmpty()) {
        if (exit_.isValid()) {
            const auto remaining = qMax(0., 1. - double(exit_.elapsed()) / exitMs);
            p.setOpacity(remaining * remaining * (3. - 2. * remaining));
            p.drawImage(QPoint{}, frame_);
        }
        return;
    }
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(scale_, scale_);
    if (!problem_.isEmpty()) {
        const qreal w = width() / scale_;
        p.setPen(QColor("#484f58"));
        p.setBrush(QColor(22, 27, 34, 250));
        p.drawRoundedRect(QRectF(2, 2, w - 4, 40), 14, 14);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#e3b341"));
        p.drawEllipse(QPointF(16, 22), 3, 3);
        auto font = QGuiApplication::font();
        font.setPixelSize(13);
        p.setFont(font);
        p.setPen(ink);
        p.drawText(QRectF(26, 2, w - 66, 40), Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(problem_, Qt::ElideRight, int(w - 66)));
        p.translate(w - 21, 22);
        if (hover_ == 4) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, pressed_ == 4 ? 55 : 28));
            p.drawEllipse(QPointF(), 13, 13);
        }
        p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(-4, -4, 4, 4);
        p.drawLine(-4, 4, 4, -4);
        return;
    }
    paintQueue(p);
    if (!issue_.isEmpty() && activeId_ == blockedId_)
        return;
    p.translate(bodyOffset());
    if (!text_.isEmpty()) {
        p.save();
        const int y = placement_ == "top" ? 61 : 4;
        p.setPen(QColor(255, 255, 255, 36));
        p.setBrush(QColor(13, 17, 23, 244));
        p.drawRoundedRect(QRectF(5, y, 420, 54), 16, 16);
        auto f = QGuiApplication::font();
        f.setPixelSize(15);
        QTextLayout layout(text_, f);
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        option.setAlignment(Qt::AlignHCenter);
        layout.setTextOption(option);
        layout.beginLayout();
        for (;;) {
            auto line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(390);
        }
        layout.endLayout();
        p.setPen(ink);
        const int start = qMax(0, layout.lineCount() - 2);
        for (int i = start; i < layout.lineCount(); ++i) {
            auto line = layout.lineAt(i);
            line.draw(&p, QPointF(20, y + 27 - (layout.lineCount() - start) * 10 + (i - start) * 20));
        }
        p.restore();
        p.translate(94, placement_ == "top" ? 0 : 58);
    }
    const int radius = radius_;
    p.setPen(Qt::NoPen);
    for (int i = 5; i > 0; --i) {
        p.setBrush(QColor(0, 0, 0, 11));
        p.drawRoundedRect(pill.adjusted(-i, -i + 2, i, i + 2), radius + i, radius + i);
    }
    QLinearGradient glass(0, 5, 0, 55);
    glass.setColorAt(0, QColor("#21262d"));
    glass.setColorAt(1, QColor("#0d1117"));
    p.setBrush(glass);
    p.setPen(QPen(QColor(255, 255, 255, 50), 1));
    p.drawRoundedRect(pill, radius, radius);
    QFont label = QGuiApplication::font();
    label.setPixelSize(14);
    label.setWeight(QFont::DemiBold);
    p.setFont(label);
    const auto elapsed = reduced_ ? 0 : clock_.elapsed();
    if (imageAction_ || attached_) {
        p.save();
        p.translate(inside_ && imageAction_ ? 205 : 219, 30);
        if (inside_ && imageAction_) {
            p.setBrush(QColor(hover_ == 8 ? "#65333d" : "#45242a"));
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(), 17, 17);
        } else {
            p.scale(.62, .62);
        }
        p.setPen(QPen(QColor(inside_ && imageAction_ ? "#ff8386"
                             : attached_             ? "#55df98"
                                                     : "#b1bac4"),
                      1.8, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(-8, -6, 16, 12), 2, 2);
        p.drawEllipse(QPointF(3, -2), 1.2, 1.2);
        if (imageAction_ && inside_)
            p.drawLine(-9, 8, 9, -8);
        p.restore();
    }
    if (inside_ && (hoverControls_ || imageAction_) && status_ != Dictation::State::Cancelling) {
        if (!reduced_ && fade_.isValid())
            p.setOpacity(qMin(1., double(fade_.elapsed()) / controlFadeMs));
        if (hoverControls_ && status_ != Dictation::State::Selecting)
            drawControls(p, recording(), hover_, pressed_);
        else {
            p.setPen(ink);
            p.drawText(QRectF(16, 5, 164, 50), Qt::AlignCenter, "Skip screenshot →");
        }
        return;
    }
    if (status_ == Dictation::State::Selecting) {
        p.setPen(ink);
        p.drawText(QRectF(16, 5, 186, 50), Qt::AlignCenter, "Select area");
    } else if (recording()) {
        if (status_ == Dictation::State::Starting) {
            p.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap));
            p.drawArc(QRectF(56, 24, 12, 12), -int(elapsed % 1000 * 5760 / 1000), 16 * 255);
            p.drawText(QRectF(72, 5, 118, 50), Qt::AlignCenter, "Starting mic…");
        } else {
            const auto sec = sample_.milliseconds() / 1000;
            const auto minutes = sec >= 60 ? QString::number(sec / 60) : QStringLiteral("0");
            const auto seconds = QString::number(sec % 60).rightJustified(2, '0');
            p.setPen(ink);
            if (timer_) {
                const auto time = minutes + ":" + seconds;
                const auto rect = meter_ ? QRectF(144, 5, 62, 50) : QRectF(94, 5, 55, 50);
                p.drawText(rect, Qt::AlignVCenter | (meter_ ? Qt::AlignRight : Qt::AlignHCenter), time);
            }
            else if(statusWords_ && !meter_) p.drawText(QRectF(51,5,141,50),Qt::AlignCenter,"Recording");
            if (meter_) {
                const QRectF box = timer_ ? QRectF(30, 18, sec < 60 ? 126 : 102, 25) : QRectF(39, 18, 164, 25);
                const IndicatorFrame still;
                drawIndicator(p, style_, box, elapsed, reduced_ ? &still : &motion_.frame(),
                              recordingColor_, sensitivity_);
            }
        }
    } else {
        const auto box = statusWords_ ? QRectF(30, 18, 54, 25)
                                     : QRectF(39, 18, 164, 25);
        drawIndicator(p, loadingStyle_, box, elapsed, nullptr, loadingColor_);
        p.setPen(ink);
        const auto message = status_ == Dictation::State::Cleaning     ? "Cleaning up…"
                             : status_ == Dictation::State::Inserting  ? "Pasting…"
                             : status_ == Dictation::State::Cancelling ? "Cancelling…"
                             : status_ == Dictation::State::Copying    ? "Preparing…"
                                                                       : "Transcribing…";
        if (statusWords_) p.drawText(QRectF(87, 5, 129, 50), Qt::AlignCenter, message);
    }
}
} // namespace kol
