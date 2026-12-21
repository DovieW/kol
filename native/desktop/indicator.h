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
    // Below a fraction of a pixel, including the slower syllable envelope.
    bool atRest() const {
        return display_.peak < .001f && envelope_.peak < .001f && display_.amplitude < .001f;
    }

  private:
    IndicatorFrame envelope_, display_;
    qint64 bytes_ = 0;
};
void drawIndicator(QPainter&, const QString&, QRectF, qint64, const IndicatorFrame*,
                   const QString& palette, int sensitivity = 100, bool useLoop = false);
void drawControls(QPainter&, bool recording, int hover, int pressed);
} // namespace kol
