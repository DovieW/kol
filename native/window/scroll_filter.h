#pragma once
#include <QFontMetrics>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QScopedValueRollback>
#include <QStyleHints>
#include <QWheelEvent>

namespace kol {
// Wayland can report finger motion in small compositor axis units alongside
// wheel angles. Match the larger system line distance for those gestures.
// Leave native pixel scrolling, mouse wheels and gesture phases alone.
class ScrollFilter final : public QObject {
  public:
    explicit ScrollFilter(bool wayland = QGuiApplication::platformName().startsWith("wayland"))
        : wayland_(wayland) {}

  private:
    const bool wayland_;
    bool forwarding_ = false;
    qreal fraction_ = 0;
    bool eventFilter(QObject* target, QEvent* event) override {
        if (!wayland_ || forwarding_ || event->type() != QEvent::Wheel ||
            !qobject_cast<QQuickWindow*>(target))
            return false;
        auto* wheel = static_cast<QWheelEvent*>(event);
        if (wheel->phase() == Qt::ScrollBegin || wheel->phase() == Qt::ScrollEnd)
            fraction_ = 0;
        auto pixels = wheel->pixelDelta();
        const auto angles = wheel->angleDelta();
        if (wheel->modifiers() || wheel->phase() == Qt::NoScrollPhase ||
            wheel->source() == Qt::MouseEventNotSynthesized || !pixels.y() ||
            pixels.y() * qint64(angles.y()) <= 0 || qAbs(pixels.x()) > qAbs(pixels.y()))
            return false;
        const auto lines = QGuiApplication::styleHints()->wheelScrollLines();
        const auto step = QFontMetrics(QGuiApplication::font()).lineSpacing();
        const auto distance = qreal(angles.y()) * lines * step / 120.;
        if (qAbs(distance) <= qAbs(pixels.y()))
            return false;
        if (fraction_ * distance < 0)
            fraction_ = 0;
        const qreal scaled = qBound(-6.0 * qAbs(pixels.y()), distance, 6.0 * qAbs(pixels.y())) + fraction_;
        pixels.setY(qRound(scaled));
        fraction_ = scaled - pixels.y();
        QWheelEvent adjusted(wheel->position(), wheel->globalPosition(), pixels, angles, wheel->buttons(),
                             wheel->modifiers(), wheel->phase(), wheel->inverted(), wheel->source(),
                             wheel->pointingDevice());
        adjusted.setTimestamp(wheel->timestamp());
        QScopedValueRollback guard(forwarding_, true);
        QCoreApplication::sendEvent(target, &adjusted);
        wheel->setAccepted(adjusted.isAccepted());
        return true;
    }
};
} // namespace kol
