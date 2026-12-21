#pragma once
#include "audio/wave.h"
#include <QPainter>
namespace kol {
// One audio snapshot feeds every visual, including the side-by-side previews.
struct IndicatorFrame {
    QVector<float> bars;
    float amplitude = 0;
    float peak = 0;
};
class IndicatorMotion {
  public:
    void advance(const Levels& sample, qint64 elapsedMs, int smoothness);
    const IndicatorFrame& frame() const { return display_; }

  private:
    IndicatorFrame envelope_, display_;
    qint64 bytes_ = 0;
};
void drawIndicator(QPainter&, const QString&, QRectF, qint64, const IndicatorFrame*,
                   const QString& palette, int sensitivity = 100, bool useLoop = false);
void drawControls(QPainter&, bool recording, int hover, int pressed);
} // namespace kol
