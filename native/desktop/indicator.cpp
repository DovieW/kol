#include "indicator.h"
#include <QPainter>
#include <QPainterPath>
#include <cmath>

namespace kol {
namespace {
// Exact update of two cascaded exponential filters for a held target. Compute
// the weights once per frame so a dropped repaint doesn't change the response.
struct Response {
    double follow, damp, carry;
    Response(qint64 elapsed, double time, double damping)
        : follow(std::exp(-elapsed / time)), damp(std::exp(-elapsed / damping)),
          carry(time / (time - damping) * (follow - damp)) {}
    void apply(float target, float& envelope, float& display) const {
        const auto delta = envelope - target;
        display = target + (display - target) * damp + delta * carry;
        envelope = target + delta * follow;
    }
};
} // namespace

void IndicatorMotion::advance(const Levels& sample, qint64 elapsedMs, int smoothness) {
    // Empty updates let the current frame decay as silence.
    const auto& input = sample.bars;
    if (input.isEmpty() && display_.bars.isEmpty())
        return;
    double energy = 0;
    float peak = 0;
    for (const auto bar : input) {
        energy += bar * bar;
        peak = qMax(peak, bar);
    }
    const auto amplitude = input.isEmpty() ? 0.f : float(std::sqrt(energy / input.size()));
    if (smoothness <= 0) {
        display_ = envelope_ = {input, amplitude, peak};
        bytes_ = sample.bytes;
        return;
    }

    // Track each syllable as the audio window scrolls, but ease the final
    // pixels in place. A buffer can move by several bars between two paints.
    auto& bars = envelope_.bars;
    if (bytes_ >= WaveWindowBytes && sample.bytes > bytes_ && !bars.isEmpty()) {
        const double shift = double(sample.bytes - bytes_) * bars.size() / WaveWindowBytes;
        for (int i = 0; i < bars.size(); ++i) {
            const double previous = qMin(i + shift, double(bars.size() - 1));
            const int left = int(previous);
            bars[i] = std::lerp(bars[left], bars.value(left + 1, bars[left]), float(previous - left));
        }
    }
    bytes_ = sample.bytes;
    if (!input.isEmpty()) {
        bars.resize(input.size());
        display_.bars.resize(input.size());
    }

    const auto dt = qMax<qint64>(0, elapsedMs);
    const double scale = smoothness / 50.;
    const double riseMs = 65 * scale, fallMs = 200 * scale;
    const Response attack(dt, riseMs, 32 * scale), release(dt, fallMs, 32 * scale);
    const float neighbor = .15f * qMin(1., scale);
    for (int i = 0; i < bars.size(); ++i) {
        const auto value = input.value(i);
        const auto target =
            value + neighbor * (input.value(i - 1, value) + input.value(i + 1, value) - 2 * value);
        (target > bars[i] ? attack : release).apply(target, bars[i], display_.bars[i]);
    }
    (peak > envelope_.peak ? attack : release).apply(peak, envelope_.peak, display_.peak);
    // Keep the gentler second stage of the two continuous speech curves.
    const Response curve(dt, amplitude > envelope_.amplitude ? riseMs : fallMs, 85 * scale);
    curve.apply(amplitude, envelope_.amplitude, display_.amplitude);
}

namespace {
// Accumulate antialiased coverage in device pixels and shade once per frame.
// All segments and dots share the same gradient. Fall back to painter paths
// when a transform or surface would require a large or rotated scratch image.
class IndicatorLayer {
    QPainter& p;
    QTransform matrix;
    QRect area;
    QImage* mask = nullptr;

  public:
    IndicatorLayer(QPainter& painter, QRectF box, IndicatorCache* cache)
        : p(painter), matrix(p.deviceTransform()) {
        if (!cache || matrix.type() > QTransform::TxScale || matrix.m11() < .5 || matrix.m22() < .5)
            return;
        area = matrix.mapRect(box.adjusted(-4, -4, 4, 4)).toAlignedRect();
        if (!area.isEmpty() && area.width() <= 4096 && area.height() <= 1024) {
            auto& image = cache->coverage;
            if (image.size() != area.size())
                image = QImage(area.size(), QImage::Format_ARGB32_Premultiplied);
            if (!image.isNull()) {
                image.fill(Qt::transparent);
                mask = &image;
            }
        }
    }
    explicit operator bool() const { return mask; }
    void dot(QPointF point, double radius, double opacity) {
        if (!mask) {
            p.setOpacity(opacity);
            p.drawEllipse(point, radius, radius);
            return;
        }
        const auto local = matrix.map(point) - area.topLeft();
        const auto rx = radius * matrix.m11(), ry = radius * matrix.m22();
        const auto l = qMax(0, int(std::floor(local.x() - rx)));
        const auto r = qMin(mask->width(), int(std::ceil(local.x() + rx)));
        const auto top = qMax(0, int(std::floor(local.y() - ry)));
        const auto end = qMin(mask->height(), int(std::ceil(local.y() + ry)));
        if (l >= r)
            return;
        for (int y = top; y < end; ++y) {
            auto* row = reinterpret_cast<QRgb*>(mask->scanLine(y));
            // Integrate horizontal coverage at a few evenly spaced heights.
            constexpr int steps = 8;
            double spans[steps];
            for (int i = 0; i < steps; ++i) {
                const double dy = (y + (i + .5) / steps - local.y()) / ry;
                spans[i] = rx * std::sqrt(qMax(0., 1 - dy * dy));
            }
            for (int x = l; x < r; ++x) {
                double coverage = 0;
                const auto left = x - local.x();
                for (const auto span : spans)
                    coverage += qMax(0., qMin(left + 1, span) - qMax(left, -span));
                const int prev = qAlpha(row[x]);
                const int alpha = prev + qRound((255 - prev) * opacity * coverage / steps);
                row[x] = qRgba(0, 0, 0, alpha);
            }
        }
    }
    // Each segment covers a capsule. Project each nearby pixel onto its
    // centerline in logical units, then fade over one device pixel across
    // the edge. Use max coverage so adjacent segments do not brighten joins.
    void segment(QPointF a, QPointF b, double radius, double opacity) {
        if (!mask) {
            p.setOpacity(opacity);
            p.drawLine(a, b);
            return;
        }
        const auto delta = b - a;
        const double squared = QPointF::dotProduct(delta, delta);
        if (squared < 1.e-12)
            return;
        const double sx = matrix.m11(), sy = matrix.m22();
        const auto first = matrix.map(a) - area.topLeft();
        const auto last = matrix.map(b) - area.topLeft();
        const int l = qMax(0, int(std::floor(qMin(first.x(), last.x()) - radius * sx)));
        const int r = qMin(mask->width(), int(std::ceil(qMax(first.x(), last.x()) + radius * sx)));
        const int top = qMax(0, int(std::floor(qMin(first.y(), last.y()) - radius * sy)));
        const int end = qMin(mask->height(), int(std::ceil(qMax(first.y(), last.y()) + radius * sy)));
        const double dx = delta.x(), dy = delta.y();
        const double pixel = std::sqrt(squared / (dy * dy / (sx * sx) + dx * dx / (sy * sy)));
        const double limit = radius + .5 / pixel;
        const double inv = 1. / squared;
        for (int y = top; y < end; ++y) {
            auto* row = reinterpret_cast<QRgb*>(mask->scanLine(y));
            const double py = (y + .5 - first.y()) / sy;
            for (int x = l; x < r; ++x) {
                const double px = (x + .5 - first.x()) / sx;
                const double f = qBound(0., (px * dx + py * dy) * inv, 1.);
                const double ux = px - f * dx, uy = py - f * dy;
                const double dist = ux * ux + uy * uy;
                if (dist >= limit * limit)
                    continue;
                const double coverage = qMin(1., .5 + (radius - std::sqrt(dist)) * pixel);
                const auto alpha = qRound(255 * opacity * coverage);
                if (alpha > qAlpha(row[x]))
                    row[x] = qRgba(0, 0, 0, alpha);
            }
        }
    }
    // Open polylines only. Curved paths below sample their own parameters.
    void trace(const QPainterPath& path, double width, double opacity = 1) {
        if (!mask) {
            p.setOpacity(opacity);
            p.strokePath(path, QPen(p.brush(), width, Qt::SolidLine, Qt::RoundCap, Qt::BevelJoin));
            return;
        }
        for (int i = 1; i < path.elementCount(); ++i)
            segment(path.elementAt(i - 1), path.elementAt(i), width / 2, opacity);
    }
    void draw() {
        if (!mask)
            return;
        QPainter shader(mask);
        shader.setCompositionMode(QPainter::CompositionMode_SourceIn);
        shader.translate(-area.topLeft());
        shader.setWorldTransform(matrix, true);
        shader.fillRect(matrix.inverted().mapRect(QRectF(area)).adjusted(-1, -1, 1, 1), p.brush());
        shader.end();
        const auto pixel = 1. / p.device()->devicePixelRatioF();
        p.resetTransform();
        p.scale(pixel, pixel);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(area.topLeft(), *mask);
    }
};
QRectF studioCell(double x, double center, double pitch, int row) {
    return {x, center + 9 - row * 4, pitch - 1.4, 2.6};
}
} // namespace
// Studio and Level use fixed grids. Paint rounded corners and gradient once at
// device resolution. Split halfway through the gaps so adjacent cells cannot
// share a pixel, even on fractional-DPI displays.
bool IndicatorGrid::prepare(QPainter& painter, QRectF bounds, int count, bool level) {
    const auto transform = painter.deviceTransform();
    if (transform.type() > QTransform::TxScale || transform.m11() < .72 || transform.m22() < .72 ||
        painter.device()->devType() != QInternal::Image)
        return false;
    if (matrix == transform && brush == painter.brush() && box == bounds && !cells.isNull() &&
        level == !unlit.isNull())
        return true;
    const auto area =
        transform.mapRect(QRectF(bounds.left(), bounds.center().y() - 12, bounds.width(), 25))
            .toAlignedRect();
    if (area.isEmpty() || area.width() > 4096 || area.height() > 1024)
        return false;
    if (area.size() != cells.size())
        cells = QImage(area.size(), QImage::Format_ARGB32_Premultiplied);
    if (cells.isNull())
        return false;
    matrix = transform;
    brush = painter.brush();
    box = bounds;
    pixels = area;
    unlit = {};
    cells.fill(Qt::transparent);
    QPainter layer(&cells);
    layer.translate(-pixels.topLeft());
    layer.setWorldTransform(matrix, true);
    layer.setRenderHint(QPainter::Antialiasing);
    layer.setPen(Qt::NoPen);
    layer.setBrush(brush);
    const auto pitch = box.width() / count;
    const auto center = box.center().y();
    cols.resize(count + 1);
    for (int i = 0; i < count; ++i) {
        const auto x = box.left() + pitch * i;
        cols[i] = i ? qRound(matrix.map(QPointF(x - .7, 0)).x()) : pixels.x();
        if (level)
            layer.drawRoundedRect(QRectF(x, center - 7, pitch - 1.6, 14), 1.8, 1.8);
        else
            for (int j = 0; j < 6; ++j)
                layer.drawRoundedRect(studioCell(x, center, pitch, j), 1, 1);
    }
    cols[count] = pixels.x() + pixels.width();
    if (level) {
        layer.end();
        unlit = cells.copy();
        if (unlit.isNull()) {
            cells = {};
            return false;
        }
        QPainter shade(&unlit);
        shade.setCompositionMode(QPainter::CompositionMode_SourceIn);
        shade.fillRect(unlit.rect(), QColor("#333d47"));
        return true;
    }
    rows[0] = pixels.y() + pixels.height();
    for (int j = 1; j < 6; ++j)
        rows[j] = qRound(matrix.map(QPointF(0, studioCell(0, center, pitch, j - 1).top() - .7)).y());
    rows[6] = pixels.y();
    return true;
}
void IndicatorGrid::column(QPainter& painter, int index, double value) const {
    if (!unlit.isNull()) {
        const QRect column(cols[index], pixels.top(), cols[index + 1] - cols[index], pixels.height());
        const QRect source = column.translated(-pixels.topLeft());
        if (value < 1) {
            painter.setOpacity(1);
            painter.drawImage(column.topLeft(), unlit, source);
        }
        if (value > 0) {
            painter.setOpacity(value);
            painter.drawImage(column.topLeft(), cells, source);
        }
        return;
    }
    const auto strip = [&](int lo, int hi, double alpha) {
        if (lo >= hi)
            return;
        const QRect r(cols[index], rows[hi], cols[index + 1] - cols[index], rows[lo] - rows[hi]);
        painter.setOpacity(alpha);
        painter.drawImage(r.topLeft(), cells, r.translated(-pixels.topLeft()));
    };
    const double height = 1 + 5 * value;
    const int full = int(height);
    strip(0, full, 1);
    if (full < 6) {
        strip(full, full + 1, .11 + .89 * (height - full));
        strip(full + 1, 6, .11);
    }
}
void drawIndicator(QPainter& p, const QString& style, QRectF box, qint64 ms, const IndicatorFrame* audio,
                   const QString& palette, int sensitivity, bool useLoop, IndicatorCache* cache) {
    constexpr auto tau = 6.283185307179586;
    const bool reactive = audio && !useLoop;
    const auto phase = tau * (ms % 3000) / 3000.;
    const auto center = box.center().y();
    const auto xAt = [&](double t) { return box.left() + box.width() * t; };
    // waveform() already uses a logarithmic scale. Leave headroom for louder syllables.
    const double gain = sensitivity / 100.;
    const bool curved = style == "sine" || style == "line";
    const bool meter = style == "level";
    const bool studio = style == "studio";
    const auto peak = [&](double t) {
        if (!reactive) {
            const double loop = .15 + .85 * std::pow(.5 + .5 * std::cos(t * tau - phase), 2);
            return audio ? loop * (.38 + .62 * qBound(0., gain * audio->amplitude, 1.)) : loop;
        }
        double raw;
        if (curved)
            raw = audio->amplitude;
        else if (meter)
            raw = audio->peak;
        else {
            const double position = t * qMax(0, int(audio->bars.size()) - 1);
            const int left = int(position);
            const auto a = audio->bars.value(left);
            const auto b = audio->bars.value(left + 1, a);
            raw = a + (b - a) * (position - left);
        }
        raw = qBound(0., raw, 1.);
        const auto adjusted = gain * raw / (1 + (gain - 1) * raw);
        return studio ? std::pow(adjusted, 1.35) : adjusted;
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
    if (style == "line" && !reactive) {
        IndicatorLayer field(p, box, cache);
        const int count = qMax(5, qRound(box.width() / 5));
        for (int i = 0; i <= count; ++i) {
            const auto t = double(i) / count;
            const auto glow = std::pow(.5 + .5 * std::cos(tau * t - phase * 2), 8.);
            field.dot({xAt(t), center}, 1.25 + 2.5 * glow, .32 + .68 * glow);
        }
        field.draw();
    } else if (style == "ribbon" || style == "scope") {
        const bool scope = style == "scope";
        IndicatorLayer field(p, box, cache);
        // The cycle count is fixed. Sample by phase, independent of the
        // width left after showing the timer, status or screenshot control.
        const int steps = scope ? 176 : 81;
        for (int line = 0; line < (scope ? 1 : 2); ++line) {
            QPainterPath path;
            for (int i = 0; i <= steps; ++i) {
                const double t = double(i) / steps;
                const double wave =
                    scope ? (reactive ? std::sin(48 * t + phase * 6) * peak(t)
                                      : std::sin(44 * t - phase * 2) * peak(t))
                          : std::sin(tau * 1.5 * t - phase + (line ? (reactive ? 1.4 : tau / 2) : 0)) *
                                std::sin(tau * .5 * t) * (reactive ? .12 + .88 * peak(t) : .88);
                const QPointF pt(xAt(t), center - 11 * wave);
                if (!i)
                    path.moveTo(pt);
                else
                    path.lineTo(pt);
            }
            field.trace(path, scope ? 1.6 : 2.7, line ? .58 : 1.);
        }
        field.draw();
    } else if (style == "echo") {
        const auto r = qMin(3.5, box.width() / 28.);
        p.drawEllipse(box.center(), r, r);
        IndicatorLayer field(p, box, cache);
        const int count = qMax(3, qRound(box.width() / 16));
        for (int i = 0; i < count; ++i) {
            const double t = double(i + 1) / count;
            const double level = reactive ? peak(1 - t) : .5 + .5 * std::cos(t * tau - phase * 2);
            const auto dy = 2 + 9 * level;
            const auto opacity = .17 + .83 * level;
            for (const auto side : {-1, 1}) {
                const double x = xAt(.5 + side * t * .46);
                QPointF previous(x, center - dy);
                if (!field) {
                    QPainterPath arc(previous);
                    arc.quadTo(x + side * 5, center, x, center + dy);
                    p.setOpacity(opacity);
                    p.strokePath(arc, QPen(brush, 2.5, Qt::SolidLine, Qt::RoundCap));
                    continue;
                }
                for (int j = 1; j <= 8; ++j) {
                    const double s = j / 8.;
                    const QPointF point(x + side * 10 * s * (1 - s), center + dy * (2 * s - 1));
                    field.segment(previous, point, 1.25, opacity);
                    previous = point;
                }
            }
        }
        field.draw();
    } else if (style == "fireflies") {
        IndicatorLayer field(p, box, cache);
        // Deterministic seeds keep the orbits continuous when frames are dropped.
        for (int i = 0; i < 22; ++i) {
            const double seed = i * 2.399963;
            const double t = (i + .5) / 22;
            const double angle = seed + phase * (1 + i % 2);
            const auto level = peak(t);
            const double x = reactive ? t : .5 + .46 * std::cos(angle);
            const double y = reactive ? 7 - level * (9 + 8 * std::sin(angle))
                                      : 10 * std::sin(angle) * (i % 2 ? 1. : .56);
            const auto r = 1. + 1.4 * level;
            field.dot({xAt(x), center + y}, r, .38 + .62 * level);
        }
        field.draw();
    } else if (style == "prism") {
        const int count = qMax(5, qRound(box.width() / 10));
        for (int i = 0; i < count; ++i) {
            const double t = (i + .5) / count;
            const double level = reactive ? peak(1 - std::abs(2 * t - 1)) : peak(t);
            const auto x = xAt(t), w = box.width() / count * .46, h = 2 + 10 * level;
            const QPointF left(x - w, center), right(x + w, center);
            p.setOpacity(.36 + .64 * level);
            p.drawPolygon(QPolygonF{left, QPointF(x, center - h), right});
            p.setOpacity(.16 + .52 * level);
            p.drawPolygon(QPolygonF{left, QPointF(x, center + h), right});
        }
    } else if (style == "pulse") {
        QPainterPath trace;
        trace.moveTo(box.left(), center);
        for (int i = 0; i <= 152; ++i) {
            const double t = i / 152.;
            const double x = t * 3 - phase / tau;
            const double u = x - std::floor(x) - .5;
            const auto lobe = [](double z) { return std::exp(-z * z); };
            const double y = .25 * lobe((u + .18) * 16) - .28 * lobe((u + .06) * 28) + lobe(28 * u) -
                             .55 * lobe((u - .065) * 24) + .3 * lobe((u - .22) * 13);
            trace.lineTo(xAt(t), center - y * (3 + 9 * peak(t)));
        }
        IndicatorLayer field(p, box, cache);
        field.trace(trace, 1.85);
        field.draw();
    } else if (style == "waterfall") {
        IndicatorLayer field(p, box, cache);
        const int count = qMax(6, qRound(box.width() / 5.));
        for (int i = 0; i < count; ++i) {
            const auto t = (i + .5) / count;
            const double amount = peak(t);
            for (int j = 0; j < 6; ++j) {
                const auto row = std::fmod(j + phase / tau * 6 + t * 4, 6.);
                const auto r = .6 + amount * (1 - row / 8.);
                field.dot({xAt(t), center + 4 * (row - 3)}, r,
                          (.15 + .85 * amount) * (1 - std::abs(3 - row) / 3));
            }
        }
        field.draw();
    } else if (style == "radial") {
        IndicatorLayer field(p, box, cache);
        p.setPen(QPen(brush, 1.7, Qt::SolidLine, Qt::RoundCap));
        const int groups = box.width() > 110 ? 5 : box.width() > 74 ? 3 : 1;
        for (int k = 0; k < groups; ++k) {
            const auto x = xAt((k + .5) / groups);
            for (int j = 0; j < 16; ++j) {
                const double t = j / 16.;
                const auto level = peak((k + t) / groups);
                const double a = tau * t + phase;
                const QPointF unit(std::cos(a), std::sin(a));
                const QPointF start(x, center);
                field.segment(start + 4.2 * unit, start + (5.6 + 6 * level) * unit, .85, .4 + .6 * level);
            }
        }
        field.draw();
    } else if (style == "stars") {
        IndicatorLayer field(p, box, cache);
        QPointF previous;
        const int count = qMax(4, qRound(box.width() / 13.));
        for (int i = 0; i <= count; ++i) {
            const double t = double(i) / count;
            const double level = peak(t);
            const QPointF pt(xAt(t), center - (3 + 7 * level) * std::sin(phase + i * 2.39));
            if (i) {
                p.setPen(QPen(brush, 1.15));
                field.segment(previous, pt, .575, .45);
            }
            p.setPen(Qt::NoPen);
            field.dot(pt, 1.4 + 1.5 * level, .65 + .35 * level);
            previous = pt;
        }
        field.draw();
    } else if (style == "peaks") {
        // Avoid long, straight facets on a wide or high-DPI meter.
        const int steps = qBound(24, qCeil(box.width() * p.deviceTransform().m11() / 2), 512);
        p.setPen(Qt::NoPen);
        for (const int direction : {1, -1}) {
            QPainterPath path;
            path.moveTo(box.left(), center + 10);
            for (int i = 0; i <= steps; ++i) {
                const double t = double(i) / steps;
                const double u = direction > 0 ? t : 1 - t;
                const auto hill = .5 * (1 + std::cos(tau * u - phase));
                const double y = std::sin(tau * .5 * t) * (.3 + .7 * peak(u)) * (.55 + .45 * hill);
                path.lineTo(xAt(t), center + 10 - 22 * y);
            }
            path.closeSubpath();
            p.setOpacity(direction > 0 ? .85 : .45);
            p.drawPath(path);
        }
    } else if (style == "comets") {
        IndicatorLayer field(p, box, cache);
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 12; ++j) {
                const double angle = phase + i * tau / 3 - .052 * j;
                const double t = .5 + .46 * std::sin(angle);
                const auto level = peak(t);
                const auto r = (1 - j / 13.) * (1.8 + 1.65 * level);
                field.dot({xAt(t), center + (3.5 + 6 * level) * std::sin(angle * 2)}, r, 1 - j / 12.);
            }
        }
        field.draw();
    } else if (style == "fountain") {
        IndicatorLayer field(p, box, cache);
        for (int i = 0; i < 42; ++i) {
            const auto t = std::fmod(i * .61803399 + phase / tau * 2, 1.);
            const auto level = peak(i / 42.);
            const double dx = (i % 2 ? 1 : -1) * (.1 + .39 * (i % 9) / 8.);
            const double y = 10 - (5 + 17 * level) * 4 * t * (1 - t);
            field.dot({xAt(.5 + dx * t), center + y}, 1.1 + level,
                      (.42 + .58 * level) * std::sin(tau * .5 * t));
        }
        field.draw();
    } else if (style == "ripples") {
        IndicatorLayer field(p, box, cache);
        for (int i = 0; i < 5; ++i) {
            const auto t = std::fmod((i + phase / tau) / 5., 1.);
            const auto level = peak(1 - t);
            const double opacity = .1 + .9 * std::sin(tau * .5 * t);
            const double rx = .48 * box.width() * t, ry = 1 + (3 + 8 * level) * t;
            if (!field) {
                p.setOpacity(opacity);
                p.setPen(QPen(brush, 1 + level, Qt::SolidLine, Qt::RoundCap));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(box.center(), rx, ry);
                continue;
            }
            if (rx <= 0)
                continue;
            auto point = box.center() + QPointF(rx, 0);
            const auto count = qMax(24, qRound(9 * std::sqrt(rx)));
            for (int j = 1; j <= count; ++j) {
                const auto a = tau * j / count;
                const auto next = box.center() + QPointF(rx * std::cos(a), ry * std::sin(a));
                field.segment(point, next, .5 + .5 * level, opacity);
                point = next;
            }
        }
        field.draw();
    } else if (style == "braid") {
        IndicatorLayer field(p, box, cache);
        for (int k = 0; k < 3; ++k) {
            QPainterPath path;
            for (int i = 0; i <= 96; ++i) {
                const auto t = i / 96.;
                const double y = (3 + 8 * peak(t)) * std::sin(t * tau * 2.5 + phase + k * tau / 3);
                const QPointF pt(xAt(t), center + y);
                if (i)
                    path.lineTo(pt);
                else
                    path.moveTo(pt);
            }
            field.trace(path, 2.1, 1 - k * .25);
        }
        field.draw();
    } else if (style == "needle") {
        const double spread = qMin(34., box.width() * .4);
        const auto gauges = box.width() > 108 ? 2 : 1;
        for (int i = 0; i < gauges; ++i) {
            const double x = xAt((i + .5) / gauges);
            const auto level = peak(.3 + .4 * i);
            const auto pos = [&](double t, double r) {
                const double a = (t - .5) * 2.6;
                return QPointF(x + r * spread * std::sin(a), center + 10 - r * 21 * std::cos(a));
            };
            p.setPen(QPen(brush, 1.5, Qt::SolidLine, Qt::RoundCap));
            for (int j = 0; j <= 16; ++j) {
                p.setOpacity(level >= j / 16. ? 1 : .28);
                p.drawLine(pos(j / 16., .88), pos(j / 16., 1.));
            }
            p.setOpacity(1);
            p.drawLine(pos(level, 0), pos(level, .8));
            p.drawEllipse(pos(level, 0), 1.5, 1.5);
        }
    } else if (curved) {
        IndicatorLayer field(p, box, cache);
        const double amplitude = reactive ? 2 + 9 * peak(.5) : 7;
        QPainterPath curve;
        const int steps = style == "line" ? qMax(2, qRound(box.width() / 5)) : 64;
        for (int i = 0; i <= steps; ++i) {
            const double t = double(i) / steps;
            const auto y = center - amplitude * std::sin(tau * 1.5 * t - phase) * std::sin(tau * .5 * t);
            if (style == "line")
                field.dot({xAt(t), y}, 1.55, 1.);
            else if (i == 0)
                curve.moveTo(xAt(t), y);
            else
                curve.lineTo(xAt(t), y);
        }
        if (!curve.isEmpty())
            field.trace(curve, 2.);
        field.draw();
    } else if (style == "dots") {
        for (int i = 0; i < 5; ++i) {
            const auto t = i / 4.;
            const auto intensity = peak(t * .8);
            const auto radius = 2 + 2.3 * intensity;
            p.setOpacity(.5 + .5 * intensity);
            p.drawEllipse(QPointF(xAt(.14 + .72 * t), center + 2 - 5 * intensity), radius, radius);
        }
    } else {
        const auto count = qMax(1, qRound(box.width() / (style == "wave" ? 4 : 6)));
        const double pitch = box.width() / count;
        const auto brightness = [&](int i) {
            const auto value = peak(double(i) / count);
            if (!meter)
                return value;
            return reactive ? qBound(0., value * count - i, 1.) : qBound(0., (value - .21) * 6, 1.);
        };
        if ((studio || meter) && cache && cache->grid.prepare(p, box, count, meter)) {
            const auto pixel = 1. / p.device()->devicePixelRatioF();
            p.resetTransform();
            p.scale(pixel, pixel);
            p.setRenderHint(QPainter::SmoothPixmapTransform, false);
            for (int i = 0; i < count; ++i)
                cache->grid.column(p, i, brightness(i));
            p.restore();
            return;
        }

        IndicatorLayer field(p, box, style == "wave" ? cache : nullptr);
        for (int i = 0; i < count; ++i) {
            const auto value = brightness(i);
            const auto x = xAt(double(i) / count);
            if (meter) {
                const QRectF segment(x, center - 7, pitch - 1.6, 14);
                if (value < 1) {
                    p.setBrush(QColor("#333d47"));
                    p.drawRoundedRect(segment, 1.8, 1.8);
                }
                if (value > 0) {
                    p.setOpacity(value);
                    p.setBrush(brush);
                    p.drawRoundedRect(segment, 1.8, 1.8);
                    p.setOpacity(1);
                }
            } else if (studio) {
                for (int j = 0; j < 6; ++j) {
                    const auto lit = qBound(0., 1. + value * 5 - j, 1.);
                    p.setOpacity(.11 + .89 * lit);
                    p.drawRoundedRect(studioCell(x, center, pitch, j), 1, 1);
                }
            } else {
                const auto h = 3 + value * 22;
                if (field) {
                    const auto radius = .33 * pitch;
                    const auto half = qMax(.01, h / 2 - radius);
                    field.segment({x + radius, center - half}, {x + radius, center + half}, radius,
                                  .55 + .45 * value);
                } else {
                    p.setOpacity(.55 + .45 * value);
                    p.drawRoundedRect(QRectF(x, center - h / 2, pitch * .66, h), 1.3, 1.3);
                }
            }
        }
        field.draw();
    }
    p.restore();
}
} // namespace kol
