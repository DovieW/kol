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
const QColor ink("#f8f8fc"), muted("#a4a6ba"), accent("#58a6ff"), coral("#ff756f");
constexpr QPointF stopAt{31, 31}, cancelAt{214, 31};
void circle(QPainter& p, QPointF center, qreal radius, QColor color) {
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(center, radius, radius);
}
} // namespace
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
    tick_.setInterval(40);
    connect(&tick_, &QTimer::timeout, this, [this] { update(); });
    connect(this, &QWindow::screenChanged, this, [this] {
        if (isVisible())
            position();
    });
}
void Overlay::configure(const QJsonObject& preferences) {
    scale_ = preferences["scale"].toDouble(100) / 100.;
    placement_ = preferences["overlay"].toString("bottom");
    style_ = preferences["style"].toString("wave");
    timer_ = preferences["timer"].toBool(true);
    meter_ = preferences["meter"].toBool(true);
    previewEnabled_ = preferences["preview"].toBool(true);
    reduced_ = preferences["reduceMotion"].toBool();
    resize(qRound(baseWidth * scale_), qRound(baseHeight * scale_));
    if (isVisible())
        position();
}
bool Overlay::recording() const {
    return status_ == Dictation::State::Recording || status_ == Dictation::State::Starting;
}
void Overlay::animation() {
    if (isVisible() && !recording() && !reduced_)
        tick_.start();
    else
        tick_.stop();
}
void Overlay::levels(const Levels& sample) {
    const auto changed = sample_.milliseconds() / 1000 != sample.milliseconds() / 1000;
    sample_ = sample;
    if (isVisible() && recording() && (!reduced_ || changed))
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
void Overlay::state(Dictation::State next) {
    const auto old = status_;
    status_ = next;
    if (next == Dictation::State::Idle || next == Dictation::State::Cancelling)
        preview({});
    if (next == Dictation::State::Idle || placement_ == "off") {
        hide();
        tick_.stop();
        pressed_ = hover_ = 0;
        return;
    }
    if (old == Dictation::State::Idle) {
        sample_ = {};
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
    point /= scale_;
    if (!text_.isEmpty())
        point -= QPointF(94, placement_ == "top" ? 0 : 58);
    if (recording() && QLineF(point, stopAt).length() <= 19)
        return 1;
    if (status_ != Dictation::State::Cancelling && QLineF(point, cancelAt).length() <= 16)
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
        if (clicked == 1)
            emit stop();
        else
            emit cancel();
    }
    update();
}
void Overlay::mouseMoveEvent(QMouseEvent* event) {
    const auto hit = button(event->position());
    if (hover_ != hit) {
        hover_ = hit;
        setCursor(hit ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}
bool Overlay::event(QEvent* event) {
    if (event->type() == QEvent::Leave) {
        hover_ = 0;
        unsetCursor();
        update();
    }
    return QRasterWindow::event(event);
}
void Overlay::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    paint(painter);
}
void Overlay::paint(QPainter& p) const {
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(QRect(QPoint{}, size()), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(scale_, scale_);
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
    const QRectF pill(6, 5, 230, 50);
    const int radius = style_ == "studio" ? 6 : style_=="level" ? 14 : 25;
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
    if (recording()) {
        circle(p, stopAt, 16, QColor(255, 106, 110, hover_ == 1 ? 72 : 32));
        p.setBrush(coral);
        p.drawRoundedRect(QRectF(25, 25, 12, 12), 3, 3);
        if (status_ == Dictation::State::Starting) {
            p.setPen(ink);
            p.drawText(QRectF(50, 5, 143, 50), Qt::AlignCenter, "Opening mic…");
        } else {
            const auto sec = sample_.milliseconds() / 1000;
            const auto minutes = QString::number(sec / 60).rightJustified(2, '0');
            const auto seconds = QString::number(sec % 60).rightJustified(2, '0');
            p.setPen(ink);
            if(timer_) p.drawText(QRectF(meter_?139:94, 5, 55, 50), Qt::AlignCenter, minutes + ":" + seconds);
            else if(!meter_) p.drawText(QRectF(51,5,141,50),Qt::AlignCenter,"Recording");
            p.setPen(Qt::NoPen);
            if(meter_) for (int i = 0; i < 20; ++i) {
                const float peak = sample_.bars.value(i * sample_.bars.size() / 20, 0.f);
                const auto h = reduced_ ? 4. : 3. + peak * 22.;
                auto color = accent;
                color.setAlphaF(0.52 + 0.48 * peak);
                p.setBrush(color);
                const qreal x=(timer_?55:82)+4*i;
                if(style_=="dots"){
                    if(i%2==0) circle(p,{x+2,31},1.6+h*.08,color);
                } else if(style_=="line") {
                    circle(p,{x+1,31+(i%2?1:-1)*(h-3)*.32},1.6,color);
                } else if(style_=="level") {
                    if(i>=int(sample_.bars.value(0)*20)) p.setBrush(QColor("#30363d"));
                    p.drawRect(QRectF(x,25,3,12));
                } else if(style_=="studio"){
                    p.setBrush(QColor("#3fb950"));
                    p.drawRect(QRectF(x,43-h,3,h));
                } else p.drawRoundedRect(QRectF(x,30.5-h/2,2.6,h),1.3,1.3);
            }
        }
    } else {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(88, 166, 255, 60), 2.4));
        p.drawEllipse(QRectF(21, 21, 19, 19));
        p.setPen(QPen(accent, 2.4, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(21, 21, 19, 19), reduced_ ? 0 : -int(clock_.elapsed() % 980) * 360 * 16 / 980,
                  112 * 16);
        p.setPen(ink);
        const auto message = status_ == Dictation::State::Cleaning     ? "Cleaning up…"
                             : status_ == Dictation::State::Inserting  ? "Pasting…"
                             : status_ == Dictation::State::Cancelling ? "Cancelling…"
                             : status_ == Dictation::State::Copying    ? "Preparing…"
                                                                       : "Transcribing…";
        p.drawText(QRectF(45, 5, 146, 50), Qt::AlignCenter, message);
    }
    if (status_ != Dictation::State::Cancelling) {
        if (hover_ == 2)
            circle(p, cancelAt, 13, QColor(255, 255, 255, pressed_ == 2 ? 44 : 25));
        p.setPen(QPen(hover_ == 2 ? ink : muted, 1.7, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(210, 27), QPointF(218, 35));
        p.drawLine(QPointF(218, 27), QPointF(210, 35));
    }
}
} // namespace kol
