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
    bool physicalWheel(QQuickWindow* window, QWheelEvent* event) {
        if (!windows_ || event->modifiers() || event->phase() != Qt::NoScrollPhase ||
            event->source() != Qt::MouseEventNotSynthesized || !event->pixelDelta().isNull() ||
            !event->angleDelta().y() || event->angleDelta().x())
            return false;
        auto* item = window->contentItem();
        while (auto* child = item->childAt(item->mapFromScene(event->position()).x(),
                                           item->mapFromScene(event->position()).y()))
            item = child;
        const auto lines = QGuiApplication::styleHints()->wheelScrollLines();
        // Apply system lines in logical pixels synchronously. Qt Quick's
        // kinetic wheel animation can coalesce successive physical detents.
        for (; item; item = item->parentItem()) {
            if (!item->inherits("QQuickFlickable") || !item->isEnabled() ||
                (!item->property("interactive").toBool() &&
                 !(item->parentItem() && item->parentItem()->inherits("QQuickScrollView"))))
                continue;
            const auto range = item->property("contentHeight").toReal() - item->height();
            if (range <= 0)
                continue;
            const auto start = item->property("originY").toReal();
            const auto y = item->property("contentY").toReal();
            // Preserve Qt Quick’s 24 logical pixels per line at normal font sizes.
            const auto step = qMax(24, QFontMetrics(QGuiApplication::font()).lineSpacing());
            const auto distance = lines < 0 ? item->height() : qMin(item->height(), qreal(lines) * step);
            if ((event->angleDelta().y() > 0 ? y <= start : y >= start + range) && lines)
                continue; // let the outer page take over at a nested boundary
            if (lastPage_ != item)
                remainder_ = 0;
            lastPage_ = item;
            const auto next = qBound(start, y + remainder_ - event->angleDelta().y() * distance / 120.,
                                     start + range);
            QMetaObject::invokeMethod(item, "cancelFlick");
            item->setProperty("contentY", next);
            remainder_ = next - item->property("contentY").toReal();
            event->accept();
            return true;
        }
        return false;
    }
    bool forwarding_ = false;
    qreal fraction_ = 0;
    bool eventFilter(QObject* target, QEvent* event) override {
        if (forwarding_ || event->type() != QEvent::Wheel ||
            !qobject_cast<QQuickWindow*>(target))
            return false;
        auto* wheel = static_cast<QWheelEvent*>(event);
        if (physicalWheel(static_cast<QQuickWindow*>(target), wheel))
            return true;
        if (!wayland_)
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
