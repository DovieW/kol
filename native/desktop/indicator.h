#pragma once
#include "audio/wave.h"
#include <QPainter>
#include <array>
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
// One cache per live surface or thumbnail. No cross-window or thread state.
struct IndicatorGrid {
    bool prepare(QPainter& painter, QRectF bounds, int count, bool level);
    void column(QPainter& painter, int index, double value) const;
    QImage cells;

  private:
    QImage unlit;
    QTransform matrix;
    QBrush brush;
    QRectF box;
    QRect pixels;
    QList<int> cols;
    std::array<int, 7> rows{};
};
struct IndicatorCache {
    IndicatorGrid grid;
    QImage coverage;
};
void drawIndicator(QPainter&, const QString&, QRectF, qint64, const IndicatorFrame*,
                   const QString& palette, int sensitivity = 100, bool useLoop = false,
                   IndicatorCache* cache = nullptr);
void drawControls(QPainter&, bool recording, int hover, int pressed, bool enter, bool imageAction, bool enterAvailable);
} // namespace kol
