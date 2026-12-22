#pragma once
#include <QFontMetrics>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QQuickItem>
#include <QPointer>
#include <QScopedValueRollback>
#include <QStyleHints>
#include <QWheelEvent>

namespace kol {
// Wayland can report finger motion in small compositor axis units alongside
// wheel angles. Match the larger system line distance for those gestures.
// On Windows only, handle physical vertical detents independently of gestures.
class ScrollFilter final : public QObject {
  public:
    explicit ScrollFilter(bool wayland = QGuiApplication::platformName().startsWith("wayland"),
                          bool windows = QGuiApplication::platformName() == "windows")
        : wayland_(wayland), windows_(windows) {}

  private:
    const bool wayland_, windows_;
    QPointer<QQuickItem> lastPage_;
    qreal remainder_ = 0;
    bool physicalWheel(QQuickItem* item, QWheelEvent* event) {
        if (event->modifiers() || event->phase() != Qt::NoScrollPhase ||
            event->source() != Qt::MouseEventNotSynthesized || !event->pixelDelta().isNull() ||
            !event->angleDelta().y() || event->angleDelta().x() ||
            !item->inherits("QQuickFlickable") || !item->isEnabled() ||
            (!item->property("interactive").toBool() &&
             !(item->parentItem() && item->parentItem()->inherits("QQuickScrollView"))))
            return false;
        const auto range = item->property("contentHeight").toReal() - item->height();
        if (range <= 0)
            return false;
        const auto lines = QGuiApplication::styleHints()->wheelScrollLines();
        const auto start = item->property("originY").toReal();
        const auto y = item->property("contentY").toReal();
        const auto angle = event->angleDelta().y();
        if ((angle > 0 ? y <= start : y >= start + range) && lines) {
            // Keep delivering to the containing page at a nested boundary.
            event->ignore();
            return true;
        }
        // Apply the system's line count synchronously. Qt Quick's kinetic
        // wheel animation can coalesce successive physical detents.
        const auto step = qMax(24, QFontMetrics(QGuiApplication::font()).lineSpacing());
        const auto distance = lines < 0 ? item->height() : qMin(item->height(), qreal(lines) * step);
        if (lastPage_ != item)
            remainder_ = 0;
        lastPage_ = item;
        const auto next = qBound(start, y + remainder_ - angle * distance / 120., start + range);
        QMetaObject::invokeMethod(item, "cancelFlick");
        item->setProperty("contentY", next);
        remainder_ = next - item->property("contentY").toReal();
        event->accept();
        return true;
    }
    bool forwarding_ = false;
    qreal fraction_ = 0;
    bool eventFilter(QObject* target, QEvent* event) override {
        if (forwarding_ || event->type() != QEvent::Wheel)
            return false;
        auto* wheel = static_cast<QWheelEvent*>(event);
        // Use Qt Quick's actual wheel delivery order. The topmost item found
        // with childAt() can be a transparent layer above the whole window.
        if (windows_)
            if (auto* item = qobject_cast<QQuickItem*>(target))
                return physicalWheel(item, wheel);
        if (!wayland_ || !qobject_cast<QQuickWindow*>(target))
            return false;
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
