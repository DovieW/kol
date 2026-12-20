#pragma once
#include <QCoreApplication>
#include <QQuickWindow>
#include <QScopedValueRollback>
#include <QWheelEvent>

namespace kol {
// Scale once at the window boundary. Qt still owns inertia, hit testing and nested scrolling.
class ScrollFilter final : public QObject {
  public:
    void setSpeed(int value) {
        if (speed == value)
            return;
        speed = qBound(25, value, 500);
        pixelCarry = angleCarry = 0;
    }

  private:
    int speed = 100, pixelCarry = 0, angleCarry = 0;
    int adjust(int value, int& carry) const {
        if (!value)
            return 0;
        if ((value < 0) != (carry < 0))
            carry = 0;
        auto total = qint64(value) * speed + carry;
        carry = int(total % 100);
        return int(total / 100);
    }
    bool forwarding = false;
    bool eventFilter(QObject* target, QEvent* event) override {
        if (forwarding || event->type() != QEvent::Wheel || !qobject_cast<QQuickWindow*>(target))
            return false;
        auto* wheel = static_cast<QWheelEvent*>(event);
        // Touchpads commonly send zero delta for both gesture boundaries.
        if (wheel->phase() == Qt::ScrollBegin)
            pixelCarry = angleCarry = 0;
        auto pixels = wheel->pixelDelta();
        auto angles = wheel->angleDelta();
        const auto delta = pixels.isNull() ? angles : pixels;
        if (wheel->modifiers() || !delta.y() || qAbs(delta.x()) > qAbs(delta.y()))
            return false;
        // At 100% leave touchpad phase, inertia and wheel units completely native.
        if (speed == 100)
            return false;
        const bool precise = !pixels.isNull();
        pixels.setY(adjust(pixels.y(), pixelCarry));
        angles.setY(adjust(angles.y(), angleCarry));
        if ((precise ? !pixels.y() : !angles.y()) && wheel->phase() != Qt::ScrollEnd &&
            wheel->phase() != Qt::ScrollBegin) {
            wheel->accept();
            return true;
        }
        QWheelEvent scaled(wheel->position(), wheel->globalPosition(), pixels, angles, wheel->buttons(),
                           wheel->modifiers(), wheel->phase(), wheel->inverted(), wheel->source(),
                           wheel->pointingDevice());
        scaled.setTimestamp(wheel->timestamp());
        QScopedValueRollback guard(forwarding, true);
        QCoreApplication::sendEvent(target, &scaled);
        wheel->setAccepted(scaled.isAccepted());
        return true;
    }
};
} // namespace kol
