#include "overlay.h"
#include <QCursor>
#include <QGuiApplication>
#include <QIcon>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTextLayout>
#include <QStyleHints>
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
            QPainterPath plane;
            plane.moveTo(-9,-1);
            plane.lineTo(8,-8);
            plane.lineTo(2,9);
            plane.lineTo(-1,2);
            plane.closeSubpath();
            plane.moveTo(-1,2);
            plane.lineTo(8,-8);
            p.drawPath(plane);
        }
        p.restore();
    };
    button(2, cancelCenter(recording), QColor("#ff737b"));
    if (recording) button(1, finishCenter, QColor("#55df98"));
}
// Each audio update replaces a third of a second of peak data. Ease the display
// toward those peaks at paint time, independently of buffer size or refresh rate.
static bool curved(const QString& style) {
    return style == "sine" || style == "line";
}

void WaveEnvelope::advance(const Levels& sample, qint64 elapsed) {
    // Average energy across the audio block, then damp the motion separately
    // so a single loud consonant cannot reverse the curve in one frame.
    double energy = 0;
    for (const auto bar : sample.bars)
        energy += bar * bar;
    const auto target = std::sqrt(energy / qMax(1, int(sample.bars.size())));
    const auto dt = std::clamp<qint64>(elapsed, 0, 50);
    level += (target - level) * (1 - std::exp(-dt / (target > level ? 65. : 220.)));
    amplitude += (level - amplitude) * (1 - std::exp(-dt / 85.));
}

void smoothWaveform(Levels& display, const Levels& input, qint64 elapsed) {
    auto& bars = display.bars;
    bars.resize(input.bars.size());
    const auto attack = 1 - std::exp(-elapsed / 50.);
    const auto release = 1 - std::exp(-elapsed / 125.);
    for (int i = 0; i < bars.size(); ++i) {
        const auto peak = input.bars[i];
        const auto target = .7 * peak + .15 * (input.bars.value(i - 1, peak) + input.bars.value(i + 1, peak));
        bars[i] += (target - bars[i]) * (target > bars[i] ? attack : release);
    }
}
void drawIndicator(QPainter& p, const QString& style, QRectF box, qint64 ms, const Levels* audio, const QString& palette, int sensitivity) {
    constexpr auto tau = 6.283185307179586;
    const auto phase = tau * (ms % 3000) / 3000.;
    const auto center = box.center().y();
    const auto xAt = [&](double t) { return box.left() + box.width() * t; };
    // Lift quieter peaks while preserving silence and headroom at full scale.
    const double gain = sensitivity / 100. * (style == "studio" ? 1.85 : 1.);
    const auto peak = [&](double t) {
        if (!audio)
            return .15 + .85 * std::pow(.5 + .5 * std::cos(t * tau - phase), 2);
        const double position = t * qMax(0, int(audio->bars.size()) - 1);
        const int left = int(position);
        const auto a = audio->bars.value(left);
        const auto b = audio->bars.value(left + 1, a);
        const auto raw = qBound(0., a + (b - a) * (position - left), 1.);
        return gain * raw / (1 + (gain - 1) * raw);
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
    if (curved(style)) {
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
        double level = 0;
        for (int i = 0; i < count; ++i)
            level = qMax(level, peak(double(i) / count));
        for (int i = 0; i < count; ++i) {
            const auto t = double(i) / count;
            const auto value = peak(t);
            const auto x = xAt(t);
            if (style == "level") {
                const bool lit = audio ? t < level : value > .38;
                p.setBrush(lit ? brush : QBrush(QColor("#333d47")));
                p.drawRoundedRect(QRectF(x, center - 7, pitch - 1.6, 14), 1.8, 1.8);
            } else if (style == "studio") {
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
        QPixmap px(size, size);
        px.fill(Qt::transparent);
        QPainter p(&px);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / 64., size / 64.);
        p.setPen(Qt::NoPen);
        QLinearGradient gradient(0, 0, 64, 64);
        gradient.setColorAt(0, "#58a6ff");
        gradient.setColorAt(1, "#1f6feb");
        p.setBrush(gradient);
        p.drawRoundedRect(QRectF(2, 2, 60, 60), 18, 18);
        p.setPen(QPen(Qt::white, 5.5, Qt::SolidLine, Qt::RoundCap));
        const int bars[] = {5, 12, 18, 9, 4};
        for (int i = 0; i < 5; ++i)
            p.drawLine(14 + i * 9, 32 - bars[i], 14 + i * 9, 32 + bars[i]);
        p.end();
        icon.addPixmap(px);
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
    tick_.setTimerType(Qt::PreciseTimer);
    connect(&tick_, &QTimer::timeout, this, [this] { update(); });
    connect(this, &QWindow::screenChanged, this, [this] {
        if (isVisible())
            position();
    });
}
void Overlay::configure(const QJsonObject& preferences) {
    if (!problem_.isEmpty())
        state(Dictation::State::Idle);
    scale_ = preferences["scale"].toDouble(100) / 100.;
    placement_ = preferences["overlay"].toString("bottom");
    style_ = preferences["style"].toString("wave");
    const auto shape = preferences["pillShape"].toString();
    radius_ = shape == "square" ? 4 : shape == "rounded" ? 14 : 25;
    sensitivity_ = preferences["visualSensitivity"].toInt(100);
    loadingStyle_ = preferences["loadingStyle"].toString("sine");
    const auto accent = preferences["accentColor"].toString("#58a6ff");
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
    resize(qRound(baseWidth * scale_), qRound(baseHeight * scale_));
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
    if (!isVisible() || reduced_ || (recording() && (!meter_ || (!curved(style_) && style_ != "wave" && style_ != "studio")))) {
        tick_.stop();
        return;
    }
    const auto hz = screen() ? screen()->refreshRate() : 60.;
    tick_.start(qRound(1000. / qBound(60., double(hz), 120.)));
}
void Overlay::levels(const Levels& sample) {
    const auto changed = sample_.milliseconds() / 1000 != sample.milliseconds() / 1000;
    sample_ = sample;
    if (isVisible() && recording() && !tick_.isActive() && (!reduced_ || changed))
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
void Overlay::preview(const QString& value) {
    const auto next = previewEnabled_ && placement_ != "off" && status_ != Dictation::State::Idle
                          ? value.right(600).simplified()
                          : QString{};
    if (text_ == next)
        return;
    const bool resizeNeeded = text_.isEmpty() != next.isEmpty();
    text_ = next;
    if (resizeNeeded) {
        resize(qRound((text_.isEmpty() ? baseWidth : 430) * scale_),
               qRound((text_.isEmpty() ? baseHeight : 120) * scale_));
        if (isVisible())
            position();
    }
    update();
}
bool Overlay::problem(const QString& message, const QString& id, bool saved) {
    if (placement_ == "off" || message.isEmpty())
        return false;
    tick_.stop();
    status_ = Dictation::State::Idle;
    text_.clear();
    pressed_ = hover_ = 0;
    inside_ = false;
    problem_ = message.simplified();
    reviewId_ = id;
    saved_ = saved;
    resize(qRound(420 * scale_), qRound(72 * scale_));
    position();
    show();
    update();
    problemTimeout_.start(7000);
    return true;
}
void Overlay::state(Dictation::State next) {
    if (!problem_.isEmpty()) {
        problemTimeout_.stop();
        problem_.clear();
        reviewId_.clear();
        pressed_ = hover_ = 0;
        inside_ = false;
        unsetCursor();
        resize(qRound(baseWidth * scale_), qRound(baseHeight * scale_));
        if (isVisible()) position();
    }
    const auto old = status_;
    status_ = next;
    if (old != next) {
        pressed_ = hover_ = 0;
        unsetCursor();
    }
    if (next == Dictation::State::Idle || next == Dictation::State::Cancelling)
        preview({});
    if (next == Dictation::State::Idle || placement_ == "off") {
        hide();
        tick_.stop();
        inside_ = false;
        return;
    }
    if (old == Dictation::State::Idle) {
        sample_ = {};
        envelope_ = {};
        waveform_.bars.clear();
        lastFrame_ = 0;
        clock_.start();
    }
    if (!isVisible()) {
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
    if (!problem_.isEmpty())
        return hoverControls_ && !reviewId_.isEmpty() && QRectF(0, 0, width(), height()).contains(point) ? 3 : 0;
    point /= scale_;
    if (!text_.isEmpty())
        point -= QPointF(94, placement_ == "top" ? 0 : 58);
    if (!hoverControls_ || !inside_ || status_ == Dictation::State::Cancelling)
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
        if (clicked == 3) {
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
    auto local = point / scale_;
    if (!text_.isEmpty())
        local -= QPointF(94, placement_ == "top" ? 0 : 58);
    const bool wasInside = inside_;
    inside_ = hoverControls_ && pill.contains(local);
    const auto hit = button(point);
    if (wasInside != inside_ || hover_ != hit) {
        hover_ = hit;
        setCursor(hit ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}
bool Overlay::event(QEvent* event) {
    if (event->type() == QEvent::Enter)
        pointer(static_cast<QEnterEvent*>(event)->position());
    if (event->type() == QEvent::Leave) {
        inside_ = false;
        pressed_ = hover_ = 0;
        unsetCursor();
        update();
    }
    return QRasterWindow::event(event);
}
void Overlay::paintEvent(QPaintEvent*) {
    if (recording() && meter_ && !reduced_ && (curved(style_) || style_ == "wave" || style_ == "studio")) {
        const auto now = clock_.elapsed();
        const auto elapsed = now - lastFrame_;
        lastFrame_ = now;
        if (!curved(style_)) {
            smoothWaveform(waveform_, sample_, elapsed);
        } else {
            envelope_.advance(sample_, elapsed);
        }
    }
    QPainter painter(this);
    paint(painter);
}
void Overlay::paint(QPainter& p) const {
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(QRect(QPoint{}, size()), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(scale_, scale_);
    if (!problem_.isEmpty()) {
        p.setPen(QColor("#bb5359"));
        p.setBrush(QColor(29, 24, 30, 250));
        p.drawRoundedRect(QRectF(4, 4, 412, 64), 16, 16);
        auto font = QGuiApplication::font();
        font.setPixelSize(14);
        font.setWeight(QFont::DemiBold);
        p.setFont(font);
        p.setPen(QColor("#ff9898"));
        p.drawText(QRectF(14, 10, 392, 24), Qt::AlignCenter,
                   p.fontMetrics().elidedText(problem_, Qt::ElideRight, 390));
        font.setWeight(QFont::Normal);
        font.setPixelSize(13);
        p.setFont(font);
        p.setPen(ink);
        QString detail = hoverControls_ && !reviewId_.isEmpty() ? "Click to open dictation" : "Check Kol for details";
        if (saved_) detail.prepend("Audio saved · ");
        p.drawText(QRectF(14, 35, 392, 24), Qt::AlignCenter, detail);
        return;
    }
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
    if (inside_ && hoverControls_ && status_ != Dictation::State::Cancelling) {
        drawControls(p, recording(), hover_, pressed_);
        return;
    }
    if (recording()) {
        if (statusWords_ && status_ == Dictation::State::Starting) {
            p.setPen(ink);
            p.drawText(QRectF(50, 5, 143, 50), Qt::AlignCenter, "Opening mic…");
        } else {
            const auto sec = sample_.milliseconds() / 1000;
            const auto minutes = sec >= 60 ? QString::number(sec / 60) : QString{};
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
                Levels meter;
                if (!reduced_)
                    meter = curved(style_) ? Levels{{envelope_.amplitude}, 0}
                          : (style_ == "wave" || style_ == "studio") && !waveform_.bars.isEmpty() ? waveform_ : sample_;
                drawIndicator(p, style_, box, elapsed, &meter, recordingColor_, sensitivity_);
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
