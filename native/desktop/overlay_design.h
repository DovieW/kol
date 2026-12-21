#pragma once
#include "indicator.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QWindow>

namespace kol {
// Shared by the desktop window and the in-app preview.
constexpr int controlDwellMs = 170;
constexpr int controlLeaveMs = 100;
constexpr int controlFadeMs = 110;
bool systemReducedMotion();
void showFloatingWindow(QWindow* window);
QPoint overlayOrigin(const QRect& area, const QSize& window, const QString& position, int margin);
void positionOverlay(QWindow* window, const QString& position, int margin, const QString& scope);
Levels simulatedLevels(qint64 ms, const QJsonArray& peaks = {});
IndicatorFrame loopingLevels(qint64 ms);
struct OverlayDesign {
    QJsonObject values;
    QString position, shape, recordingColor, loadingColor, background, border, foreground;
    // Only the frame and meter stretch. Labels, dots and controls keep their aspect ratio.
    qreal scale = 1, width = 242, height = 62;
    bool reduced = false;
    explicit OverlayDesign(const QJsonObject& prefs = {});
    QSizeF contentSize(bool words) const;
    QPointF offset(bool words) const;
    QRectF body() const { return QRectF(6, 5, width - 12, height - 12); }
    QRectF controls() const { return QRectF((width - 242) / 2, (height - 62) / 2, 242, 62); }
    QString label(const QString& stage, const QString& detail) const;
};
struct OverlayScene {
    QString stage, detail, words;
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
};
void drawOverlay(QPainter& p, const OverlayDesign& design, const OverlayScene& scene,
                 OverlayBackdrop* backdrop = nullptr);
} // namespace kol
