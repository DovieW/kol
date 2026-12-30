#include "overlay_design.h"
#include "core/profiles.h"
#include "icons.h"
#include <QCursor>
#include <QDir>
#include <QGuiApplication>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <cmath>
#ifdef KOL_LAYERS
#include <LayerShellQt/Window>
#endif
#ifdef Q_OS_WIN
#include "platform/windows_dpi.h"
#endif

namespace kol {
#ifndef Q_OS_MACOS
void showFloatingWindow(QWindow* window) {
#ifdef Q_OS_WIN
    const PerMonitorScope dpi;
    if (QGuiApplication::platformName() == "windows") {
        const auto hwnd = reinterpret_cast<HWND>(window->winId());
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
                          GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
    }
#endif
    window->show();
}
bool systemReducedMotion() {
#ifdef Q_OS_WIN
    BOOL enabled = TRUE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && !enabled;
#else
    const auto path = QStandardPaths::locate(QStandardPaths::ConfigLocation, "kdeglobals");
    if (path.isEmpty())
        return false;
    QSettings globals(path, QSettings::IniFormat);
    return globals.value("KDE/AnimationDurationFactor", 1.).toDouble() == 0.;
#endif
}
#endif

QPoint overlayOrigin(const QRect& area, const QSize& size, const QString& position, int margin) {
    const auto place = [margin](int origin, int length, int width, bool nearEdge, bool farEdge) {
        const int space = qMax(0, length - width);
        const int inset = qMin(space / 2, margin);
        return origin + (nearEdge ? inset : farEdge ? space - inset : space / 2);
    };
    return {place(area.x(), area.width(), size.width(), position.endsWith("left", Qt::CaseInsensitive),
                  position.endsWith("right", Qt::CaseInsensitive)),
            place(area.y(), area.height(), size.height(), position.startsWith("top"),
                  position.startsWith("bottom"))};
}
void positionOverlay(QWindow* window, const QString& position, int margin, const QString& scope) {
#ifdef Q_OS_WIN
    const PerMonitorScope dpi;
#endif
#ifdef KOL_LAYERS
    if (QGuiApplication::platformName().startsWith("wayland")) {
        using Window = LayerShellQt::Window;
        if (auto* layer = Window::get(window)) {
            Window::Anchors anchors;
            if (position.startsWith("top"))
                anchors |= Window::AnchorTop;
            if (position.startsWith("bottom"))
                anchors |= Window::AnchorBottom;
            if (position.endsWith("left", Qt::CaseInsensitive))
                anchors |= Window::AnchorLeft;
            if (position.endsWith("right", Qt::CaseInsensitive))
                anchors |= Window::AnchorRight;
            layer->setScope(scope);
            layer->setLayer(Window::LayerOverlay);
            layer->setExclusiveZone(0);
            layer->setKeyboardInteractivity(Window::KeyboardInteractivityNone);
            layer->setAnchors(anchors);
            layer->setMargins(QMargins(anchors.testFlag(Window::AnchorLeft) ? margin : 0,
                                       anchors.testFlag(Window::AnchorTop) ? margin : 0,
                                       anchors.testFlag(Window::AnchorRight) ? margin : 0,
                                       anchors.testFlag(Window::AnchorBottom) ? margin : 0));
            layer->setDesiredSize(window->size());
            return;
        }
    }
#else
    Q_UNUSED(scope)
#endif
    auto* screen = window->isVisible() ? window->screen() : QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = window->screen();
    if (screen) {
#ifdef Q_OS_WIN
        // Select the target DPI before Windows allocates the translucent surface.
        if (screen != window->screen() && !window->isVisible())
            window->setScreen(screen);
#endif
        window->setPosition(overlayOrigin(screen->availableGeometry(), window->size(), position, margin));
    }
}
QJsonArray previewLevels(int environment) {
    // Build the four envelopes once, lazily. Reuse the offline speech sample
    // bundled for provider tests. No playback, audio device or history lookup.
    static const auto examples = [] {
        std::array<QJsonArray, 4> out;
        QFile sample(":/hello.wav");
        if (!sample.open(QIODevice::ReadOnly) || !sample.seek(WaveHeaderSize))
            return out;
        const auto speech = waveform(sample.readAll(), 100);
        if (speech.size() != 100)
            return out;
        // The sample's spoken part is between the two short silences. Vary
        // the syllable lengths, pauses and emphasis over an eight-second loop.
        QRandomGenerator rng(42);
        const std::array<int, 12> durations{29, 23, 46, 30, 32, 21, 43, 26, 26, 40, 30, 44};
        const std::array<int, 12> pauses{5, 4, 31, 8, 4, 8, 60, 4, 8, 28, 7, 66};
        for (size_t i = 0; i < durations.size(); ++i) {
            const auto emphasis = .63 + .33 * rng.generateDouble();
            for (int j = 0; j < durations[i] + pauses[i]; ++j) {
                const double voice = j < durations[i] ? speech[14 + 56 * j / durations[i]] * emphasis : 0.;
                const double t = out[0].size() / 84.;
                const double noise = rng.generateDouble();
                const double tap = rng.bounded(24) == 0 ? .42 : 0.;
                const double engine = .36 + .05 * std::sin(5 * t) + .12 * noise;
                const std::array<double, 4> levels{
                    voice * .55, qMax(voice, .02 + .05 * noise),
                    qMax(voice, .09 + .16 * noise + tap), qMax(voice, engine)};
                for (size_t k = 0; k < out.size(); ++k)
                    out[k].append(qRound(levels[k] * 255));
            }
        }
        return out;
    }();
    return examples[qBound(0, environment, 3)];
}
Levels simulatedLevels(qint64 ms, const QJsonArray& peaks) {
    Levels result;
    result.bytes = WaveWindowBytes + ms * BytesPerSecond / 1000;
    result.bars.reserve(28);
    const auto pos = peaks.isEmpty() ? 0. : std::fmod(ms * .084, double(peaks.size()));
    const int left = int(pos);
    for (int i = 0; i < 28; ++i) {
        if (!peaks.isEmpty()) {
            const int a = peaks.at((left + i) % peaks.size()).toInt();
            const int b = peaks.at((left + i + 1) % peaks.size()).toInt();
            result.bars.append(float(a + (b - a) * (pos - left)) / 255.f);
        } else {
            const double t = (ms / 1000. + i / 84.) * 6.283185307179586;
            const auto volume = .6 + .25 * std::sin(t) + .15 * std::cos(t * 3);
            result.bars.append(float(volume * (.55 + .3 * std::sin(t * 5) + .15 * std::sin(t * 13))));
        }
    }
    return result;
}
IndicatorFrame loopingLevels(qint64 ms, int smoothness) {
    IndicatorFrame out;
    // Smooth the simulated signal over up to 600 ms of its three-second
    // cycle. Sampling by phase keeps previews and the live overlay identical
    // regardless of how often they repaint or which thumbnail drew first.
    constexpr double turn = 6.283185307179586;
    const auto step = turn * smoothness / 1000.;
    const auto sample = [](double t) {
        return .12 + .68 * std::pow(.5 + .5 * std::cos(t), 2) + .2 * std::pow(std::sin(t * 2), 2);
    };
    for (int i = 0; i < 28; ++i) {
        const double t = turn * (i / 28. - (ms % 3000) / 3000.);
        out.bars.append(float(.25 * sample(t) + .5 * sample(t + step) + .25 * sample(t + 2 * step)));
    }
    out.peak = out.amplitude = out.bars.first();
    return out;
}

namespace {
QString fallback(QString value, const QString& other) {
    return value.isEmpty() ? other : value;
}
QBrush gradient(const QString& value, const QRectF& rect, bool vertical = false) {
    const auto stops = value.split(',');
    if (stops.size() == 1)
        return QColor(stops.first());
    QLinearGradient colors(rect.topLeft(), vertical ? rect.bottomLeft() : rect.topRight());
    for (int i = 0; i < stops.size(); ++i)
        colors.setColorAt(qreal(i) / (stops.size() - 1), QColor(stops[i]));
    return colors;
}
QString tinted(QColor base, QColor accent, double blend) {
    return QColor::fromRgbF(base.redF() * (1 - blend) + accent.redF() * blend,
                            base.greenF() * (1 - blend) + accent.greenF() * blend,
                            base.blueF() * (1 - blend) + accent.blueF() * blend)
        .name();
}
constexpr int captionHeight = 36;
constexpr int captionInset = 14;
QFont captionFont() {
    auto font = QGuiApplication::font();
    font.setPixelSize(13);
    return font;
}
} // namespace

OverlayDesign::OverlayDesign(const QJsonObject& prefs) {
    static const auto keys = overlayKeys() + QStringList{"accentColor", "colorsLinked"};
    values = subset(prefs, keys);
    position = values["overlay"].toString("bottom");
    shape = values["pillShape"].toString("capsule");
    const auto sx = qBound(75, values["scale"].toInt(100), 200) / 100.;
    const auto sy =
        values["overlayHeight"].toInt() ? qBound(75, values["overlayHeight"].toInt(), 200) / 100. : sx;
    scale = qMin(sx, sy);
    width = 242 * sx / scale;
    height = 62 * sy / scale;
    reduced =
        values["followSystemMotion"].toBool() ? systemReducedMotion() : values["reduceMotion"].toBool();
    const auto accent = values["accentColor"].toString("#48bc78");
    recordingColor = fallback(values["recordingColor"].toString(), accent);
    loadingColor = fallback(values["loadingColor"].toString(), accent);
    background = values["overlayBackground"].toString();
    if (background.isEmpty()) {
        const QColor tone(accent.section(',', 0, 0));
        background = tinted(QColor("#21262d"), tone, .09) + "," + tinted(QColor("#0d1117"), tone, .035);
    }
    const QColor base(background.section(',', 0, 0));
    foreground =
        fallback(values["overlayForeground"].toString(), base.lightnessF() > .58 ? "#151922" : "#f8f8fc");
    border = fallback(values["overlayBorder"].toString(), foreground);
}
QSizeF OverlayDesign::contentSize(bool words) const {
    return {width, height + (words ? captionHeight : 0)};
}
QPointF OverlayDesign::offset(bool words) const {
    return {0., words ? qreal(captionHeight) : 0.};
}
OverlayCaption OverlayDesign::caption(const QString& words) const {
    if (words.isEmpty())
        return {};
    const auto natural = std::ceil(QFontMetricsF(captionFont()).horizontalAdvance(words)) + 2 * captionInset;
    const auto w = qMin(natural, qMin(420., body().width()));
    return {QRectF((width - w) * .5, 3., w, 29.), natural - w};
}
QString OverlayDesign::label(const QString& stage, const QString& detail) const {
    if (stage == "Starting")
        return values["statusWords"].toBool() ? QStringLiteral("Starting mic…") : QString{};
    if (stage == "Selecting")
        return "Select area";
    if (!values["statusWords"].toBool())
        return {};
    const auto allowed = values["statusStages"].toArray();
    const auto key = allowed.contains(detail) ? detail : stage;
    if (!allowed.contains(key))
        return {};
    static const QMap<QString, QString> labels{
        {"Recording", "Recording"},       {"Stopping", "Finishing…"},   {"Copying", "Preparing…"},
        {"Connecting", "Connecting…"},    {"Uploading", "Uploading…"},  {"Transcribing", "Transcribing…"},
        {"Receiving", "Receiving text…"}, {"Cleaning", "Cleaning up…"}, {"Waiting", "Waiting…"},
        {"Inserting", "Pasting…"},        {"Copy", "Copying…"},         {"Cancelling", "Cancelling…"}};
    return labels.value(key);
}
qint64 OverlayDesign::exampleDuration(bool recording, qint64 elapsed) const {
    return recording ? qMax(60, values["timerDelaySeconds"].toInt(15)) * 1000LL + elapsed : 60000;
}
OverlayIndicators OverlayDesign::indicators(bool recording, bool hasLabel, qint64 durationMs) const {
    const bool timer = recording ? values["timer"].toBool() && durationMs >= values["timerDelaySeconds"].toInt(15) * 1000LL
                                 : values["loadingTimer"].toBool();
    const bool meter = values[recording ? "meter" : "loadingMeter"].toBool(true);
    const bool marker = values[recording ? "recordingDot" : "loadingSpinner"].toBool() ||
                        (!meter && !timer && !hasLabel);
    return {timer, meter, marker};
}

namespace {
QPainterPath outline(const QRectF& box, const QString& shape, double amplitude) {
    QPainterPath path;
    const auto l = box.left(), t = box.top(), r = box.right(), b = box.bottom();
    const auto mid = box.center();
    const auto h = box.height() / 2, s = qMin(14., h * .52);
    const auto x = mid.x(), y = mid.y();
    if (shape == "lance" || shape == "slant" || shape == "pennant" || shape == "bowtie") {
        if (shape == "lance")
            path.addPolygon(QPolygonF{{l,y},{l+s*1.5,t},{r-s*1.5,t},{r,y},{r-s*1.5,b},{l+s*1.5,b}});
        else if (shape == "slant")
            path.addPolygon(QPolygonF{{l+s,t},{r,t},{r-s,b},{l,b}});
        else if (shape == "pennant")
            path.addPolygon(QPolygonF{{l,t},{r-s,t},{r,y},{r-s,b},{l,b},{l+s,y}});
        else
            path.addPolygon(QPolygonF{{l,t},{x,t+h*.21},{r,t},{r-s*.54,y},{r,b},{x,b-h*.21},{l,b},{l+s*.54,y}});
        path.closeSubpath();
    } else if (shape == "arch" || shape == "shield") {
        path.moveTo(l, b-6);
        path.lineTo(l, t+s);
        if (shape == "arch") {
            path.cubicTo(l,t-h*.16,r,t-h*.16,r,t+s);
            path.lineTo(r,b-6);
            path.quadTo(r,b,r-6,b);
            path.lineTo(l+6,b);
            path.quadTo(l,b,l,b-6);
        } else {
            path.quadTo(l,t,l+s,t);
            path.lineTo(r-s,t);
            path.quadTo(r,t,r,t+s);
            path.lineTo(r,b-s);
            path.quadTo(r,b-6,r-s,b-6);
            path.lineTo(x+12,b-6);
            path.lineTo(x,b);
            path.lineTo(x-12,b-6);
            path.lineTo(l+s,b-6);
        }
        path.closeSubpath();
    } else if (shape == "cloud" || shape == "scallop") {
        const bool cloud = shape == "cloud";
        const int count = cloud ? 5 : 13;
        const double depth = h * (cloud ? .24 : .14);
        const double dx = (box.width()-2*s)/count;
        path.moveTo(l+s,t+depth);
        for (int i=0; i<count; ++i)
            path.quadTo(l+s+(i+.5)*dx,t-depth*(cloud && i%2 ? .35 : 1.),l+s+(i+1)*dx,t+depth);
        path.cubicTo(r+s*.3,t+depth,r+s*.3,b-depth,r-s,b-depth);
        for (int i=0; i<count; ++i)
            path.quadTo(r-s-(i+.5)*dx,b+depth*(cloud && i%2 ? .35 : 1.),r-s-(i+1)*dx,b-depth);
        path.cubicTo(l-s*.3,b-depth,l-s*.3,t+depth,l+s,t+depth);
        path.closeSubpath();
    } else if (shape == "tab") {
        path.moveTo(l,t+10);
        path.quadTo(l,t,l+10,t);
        path.lineTo(x-28,t);
        path.cubicTo(x-18,t,x-21,t+6,x-11,t+6);
        path.lineTo(r-10,t+6);
        path.quadTo(r,t+6,r,t+16);
        path.lineTo(r,b-10);
        path.quadTo(r,b,r-10,b);
        path.lineTo(l+10,b);
        path.quadTo(l,b,l,b-10);
        path.closeSubpath();
    } else if (shape == "leaf") {
        const auto bend = qMin(box.width()*.29, 2.5*h);
        path.moveTo(l,b);
        path.quadTo(l,t,l+bend,t);
        path.lineTo(r,t);
        path.quadTo(r,b,r-bend,b);
        path.closeSubpath();
    } else if (shape == "bevel") {
        path.addPolygon(QPolygonF{{l + s, t},
                                  {r - s, t},
                                  {r, t + s},
                                  {r, b - s},
                                  {r - s, b},
                                  {l + s, b},
                                  {l, b - s},
                                  {l, t + s}});
        path.closeSubpath();
    } else if (shape == "asymmetric") {
        path.moveTo(l + h, t);
        path.lineTo(r - 6, t);
        path.quadTo(r, t, r, t + 6);
        path.lineTo(r, b - h);
        path.quadTo(r, b, r - h, b);
        path.lineTo(l + 6, b);
        path.quadTo(l, b, l, b - 6);
        path.lineTo(l, t + h);
        path.quadTo(l, t, l + h, t);
    } else if (shape == "ticket") {
        path.addRoundedRect(box, 9, 9);
        QPainterPath holes;
        holes.addEllipse(QPointF(l, mid.y()), 6., 6.);
        holes.addEllipse(QPointF(r, mid.y()), 6., 6.);
        return path.subtracted(holes);
    } else if (shape == "contour") {
        const auto a = (1 - qBound(0., amplitude, 1.)) * h * .28;
        const auto w = box.width() * .26;
        path.moveTo(l, mid.y());
        path.cubicTo(l, t - a, l + w, t + a, mid.x(), t + a);
        path.cubicTo(r - w, t + a, r, t - a, r, mid.y());
        path.cubicTo(r, b + a, r - w, b - a, mid.x(), b - a);
        path.cubicTo(l + w, b - a, l, b + a, l, mid.y());
    } else if (shape == "squircle") {
        const auto rad = qMin(h, 28.);
        path.moveTo(l + rad, t);
        path.lineTo(r - rad, t);
        path.cubicTo(r, t, r, t, r, t + rad);
        path.lineTo(r, b - rad);
        path.cubicTo(r, b, r, b, r - rad, b);
        path.lineTo(l + rad, b);
        path.cubicTo(l, b, l, b, l, b - rad);
        path.lineTo(l, t + rad);
        path.cubicTo(l, t, l, t, l + rad, t);
    } else {
        const double radius = shape == "square" ? 4. : shape == "rounded" ? 14. : h;
        path.addRoundedRect(box, radius, radius);
    }
    return path;
}
void transcript(QPainter& p, const OverlayDesign& design, const OverlayScene& scene) {
    p.save();
    const auto caption = design.caption(scene.words);
    const auto pill = caption.pill;
    p.setPen(Qt::NoPen);
    p.setOpacity(design.values["overlayOpacity"].toInt(100) / 100.);
    p.setBrush(gradient(design.background, pill, true));
    p.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
    p.setOpacity(design.values["borderOpacity"].toInt(20) / 100.);
    if (design.values["borderWidth"].toInt(1)) {
        p.setPen(QPen(gradient(design.border, pill), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
    }
    p.setOpacity(1);
    p.setFont(captionFont());
    const auto viewport = pill.adjusted(captionInset, 0, -captionInset, 0);
    p.setClipRect(viewport, Qt::IntersectClip);
    // Distance from the newest words. Start on the trailing edge in either
    // writing direction, with a single unwrapped line under the viewport.
    const auto back = qBound(0., scene.scrollBack, caption.overflow);
    const auto skip = scene.words.isRightToLeft() ? back : caption.overflow - back;
    // Fade the clipped edge to signal that more words are available.
    const auto stops = design.foreground.split(',');
    QLinearGradient ink(viewport.topLeft(), viewport.topRight());
    const auto fade = qMin(.1, 12. / viewport.width());
    ink.setColorAt(fade, QColor(stops.first()));
    ink.setColorAt(1 - fade, QColor(stops.last()));
    if (stops.size() == 3)
        ink.setColorAt(.5, QColor(stops[1]));
    if (skip > 0)
        ink.setColorAt(0, Qt::transparent);
    if (skip < caption.overflow)
        ink.setColorAt(1, Qt::transparent);
    p.setPen(QPen(ink, 1));
    p.drawText(viewport.adjusted(-skip, 0, caption.overflow - skip, 0),
               Qt::AlignVCenter | Qt::AlignLeft | Qt::AlignAbsolute | Qt::TextSingleLine, scene.words);
    p.restore();
}
void drawContents(QPainter& p, const OverlayDesign& design, const OverlayScene& scene, IndicatorCache& indicatorCache) {
    const auto& v = design.values;
    const auto rect = design.body();
    const auto mid = rect.center();
    const auto playing = scene.stage == "Recording";
    const auto elapsed = design.reduced ? 0 : scene.ms * v["overlaySpeed"].toInt(100) / 100;
    const auto textPen = QPen(gradient(design.foreground, rect), 1.);
    auto font = QGuiApplication::font();
    font.setPixelSize(14);
    font.setWeight(QFont::DemiBold);
    p.setFont(font);
    p.setPen(textPen);
    p.setBrush(Qt::NoBrush);
    const bool hasImage = scene.imageAction || scene.attached;
    if (hasImage) {
        p.save();
        if (scene.controls && scene.imageAction) {
            p.translate(design.controls().topLeft() + QPointF(205, 30));
            p.setBrush(QColor(scene.hover == 8 ? "#65333d" : "#45242a"));
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(), 17, 17);
        } else {
            // The passive badge follows the right edge of a wide overlay.
            p.translate(rect.right() - 17, mid.y());
            p.scale(.62, .62);
        }
        static const auto remove = iconImage("image-off", QColor("#ff8386"), 54);
        static const auto saved = iconImage("image", QColor("#55df98"), 54);
        static const auto pending = iconImage("image", QColor("#b1bac4"), 54);
        p.drawImage(QRectF(-11, -11, 22, 22), scene.controls && scene.imageAction ? remove
                                              : scene.attached                    ? saved
                                                                                  : pending);
        p.restore();
    }
    if (scene.controls) {
        p.translate(design.controls().topLeft());
        if (v["hoverControls"].toBool(true) && scene.stage != "Selecting")
            drawControls(p, playing || scene.stage == "Starting", scene.hover, scene.pressed, scene.enter, scene.imageAction, scene.enterAvailable);
        else
            p.drawText(QRectF(16, 5, 164, 50), Qt::AlignCenter, "Skip screenshot");
        return;
    }
    auto label = design.label(scene.stage, scene.detail);
    if (scene.stage == "Selecting" || scene.stage == "Starting") {
        if (scene.stage == "Starting") {
            p.setPen(QPen(gradient(design.foreground, rect), 1.8, Qt::SolidLine, Qt::RoundCap));
            const auto offset = label.isEmpty() ? 0. : p.fontMetrics().horizontalAdvance(label) * .5 + 6;
            p.drawArc(QRectF(mid.x() - offset - 7, mid.y() - 7, 14, 14),
                      -int(elapsed % 1000 * 5760 / 1000), 16 * 255);
            p.drawText(rect.translated(label.isEmpty() ? 0 : 11, 0), Qt::AlignCenter, label);
            return;
        }
        p.drawText(rect, Qt::AlignCenter, label);
        return;
    }
    const auto [timer, meter, marker] = design.indicators(playing, !label.isEmpty(), scene.duration);
    const auto sec = scene.duration / 1000;
    const auto time = timer ? QString("%1:%2").arg(sec / 60).arg(sec % 60, 2, 10, QLatin1Char('0'))
                            : QString{};
    const int timeWidth = timer ? qMax(44, p.fontMetrics().horizontalAdvance(time) + 2) : 0;
    const bool standalone = marker && !meter && !timer && label.isEmpty();
    const double markerWidth = !marker ? 0. : standalone ? (playing ? 10. : 14.) : (playing ? 25. : 29.);
    const double badgeWidth = hasImage ? 12. : 0.;
    const auto space = rect.width() - 46. - badgeWidth - markerWidth;
    // Keep the selected animation visible even with the badge, marker,
    // duration and status all enabled. Stack the two labels only if needed.
    const int reserve = meter ? 38 : 0;
    const bool stack = timer && !label.isEmpty() &&
                       p.fontMetrics().horizontalAdvance(label) + 12 + timeWidth + reserve > space;
    const int timeSpace = timer && !stack ? timeWidth + 10 : 0;
    if (!label.isEmpty())
        label = p.fontMetrics().elidedText(label, Qt::ElideRight, int(space) - timeSpace - reserve - 2);
    const int textWidth = label.isEmpty() ? 0 : p.fontMetrics().horizontalAdvance(label) + 2;
    const int infoWidth =
        stack ? qMax(textWidth, timeWidth) : textWidth + timeWidth + (timer && textWidth ? 10 : 0);
    const double room = space - infoWidth - (infoWidth ? 10 : 0);
    const double visualWidth = meter && room >= 22 ? room : 0.;
    double x =
        mid.x() -
        (badgeWidth + visualWidth + infoWidth + (infoWidth && visualWidth ? 10 : 0) + markerWidth) * .5;
    if (marker) {
        if (playing) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor("#ff656d"));
            p.drawEllipse(QPointF(x + 5, mid.y()), 4.5, 4.5);
        } else {
            const QRectF spinner(x, mid.y() - 7, 14, 14);
            p.setPen(QPen(gradient(design.loadingColor, spinner), 2., Qt::SolidLine, Qt::RoundCap));
            p.drawArc(spinner, -int(elapsed % 1000 * 5760 / 1000), 16 * 255);
        }
        x += markerWidth;
    }
    if (visualWidth > 0) {
        p.save();
        p.translate(x, mid.y());
        // The waveform fills the chosen height, without stretching the status or buttons.
        p.scale(1., rect.height() / 50.);
        const auto style = playing ? v["style"].toString("studio") : v["loadingStyle"].toString("studio");
        IndicatorFrame simulated;
        const IndicatorFrame* audio = playing ? &scene.audio : nullptr;
        if (!playing && v["loadingReactive"].toBool()) {
            simulated = loopingLevels(elapsed, v["visualSmoothness"].toInt(35));
            audio = &simulated;
        }
        drawIndicator(p, style, {0, -12.5, visualWidth, 25}, elapsed, audio,
                      playing ? design.recordingColor : design.loadingColor,
                      v["visualSensitivity"].toInt(100), playing && v["recordingLoop"].toBool(), &indicatorCache);
        p.restore();
        x += visualWidth + 10;
    }
    p.setPen(textPen);
    if (stack) {
        p.drawText(QRectF(x, mid.y() - 19, infoWidth, 21), Qt::AlignCenter, label);
        font.setPixelSize(12);
        font.setWeight(QFont::Medium);
        p.setFont(font);
        p.setOpacity(.86 * p.opacity());
        p.drawText(QRectF(x, mid.y(), infoWidth, 18), Qt::AlignCenter, time);
        return;
    }
    if (textWidth) {
        p.drawText(QRectF(x, rect.y(), textWidth, rect.height()), Qt::AlignCenter, label);
        x += textWidth + 10;
    }
    if (timer)
        p.drawText(QRectF(x, rect.y(), timeWidth, rect.height()), Qt::AlignCenter, time);
}
void drawBackdrop(QPainter& p, const OverlayDesign& design, const OverlayScene& scene) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (!scene.words.isEmpty())
        transcript(p, design, scene);
    p.translate(design.offset(!scene.words.isEmpty()));
    const auto rect = design.body();
    const auto& prefs = design.values;
    const auto amount = scene.stage == "Recording" ? scene.audio.amplitude : .75;
    p.setPen(Qt::NoPen);
    const auto opacity = prefs["overlayOpacity"].toInt(100) / 100.;
    if (opacity > 0 && prefs["overlayShadow"].toBool(true)) {
        p.setOpacity(opacity);
        p.setBrush(QColor(0, 0, 0, 11));
        for (int i = 5; i > 0; --i)
            p.drawPath(outline(rect.adjusted(-i, -i + 2, i, i + 2), design.shape, amount));
    }
    // Anchor the outer edge to device pixels. Keep the selected stroke width
    // (e.g. a 1.5-pixel line) and let antialiasing cover its inner edge.
    auto snapped = rect;
    const auto matrix = p.deviceTransform();
    const auto border = prefs["borderWidth"].toInt(1);
    if (matrix.type() <= QTransform::TxScale && matrix.isInvertible() && design.shape != "contour") {
        const auto half = prefs["borderOpacity"].toInt(20) ? border / 2. : 0.;
        const auto outside = matrix.mapRect(rect.adjusted(-half, -half, half, half));
        snapped = matrix.inverted().mapRect(QRectF(outside.toRect())).adjusted(half, half, -half, -half);
    }
    const auto path = outline(snapped, design.shape, amount);
    p.setOpacity(opacity);
    p.fillPath(path, gradient(design.background, rect, true));
    if (border) {
        p.setOpacity(prefs["borderOpacity"].toInt(20) / 100.);
        p.strokePath(path, QPen(gradient(design.border, rect), border, Qt::SolidLine, Qt::RoundCap,
                                Qt::RoundJoin));
    }
    p.restore();
}
} // namespace

void drawOverlay(QPainter& p, const OverlayDesign& design, const OverlayScene& scene,
                 OverlayBackdrop* backdrop) {
    p.save();
    if (backdrop && design.shape != "contour" && p.device()->devType() == QInternal::Image) {
        const QSize size(p.device()->width(), p.device()->height());
        const qreal dpr = p.device()->devicePixelRatioF();
        auto& pixels = backdrop->pixels;
        if (pixels.size() != size || pixels.devicePixelRatio() != dpr ||
            backdrop->transform != p.worldTransform() || backdrop->words != scene.words ||
            backdrop->scrollBack != scene.scrollBack || backdrop->preferences != design.values) {
            if (pixels.size() != size)
                pixels = QImage(size, QImage::Format_ARGB32_Premultiplied);
            pixels.setDevicePixelRatio(dpr);
            pixels.fill(Qt::transparent);
            backdrop->transform = p.worldTransform();
            backdrop->preferences = design.values;
            backdrop->words = scene.words;
            backdrop->scrollBack = scene.scrollBack;
            QPainter layer(&pixels);
            layer.setWorldTransform(backdrop->transform);
            drawBackdrop(layer, design, scene);
        }
        p.save();
        p.resetTransform();
        p.drawImage(QPoint(), pixels);
        p.restore();
    } else {
        drawBackdrop(p, design, scene);
    }
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.translate(design.offset(!scene.words.isEmpty()));
    IndicatorCache scratch;
    auto& cache = backdrop ? backdrop->indicatorCache : scratch;
    if (scene.controls && scene.opacity < 1) {
        // Only one layer is visible at a time, in either direction.
        auto layer = scene;
        layer.controls = scene.opacity > .5;
        // Some styles set their own opacity. Fade the complete raster so
        // individual bars and dots cannot override the transition.
        QImage pixels(p.device()->width(), p.device()->height(), QImage::Format_ARGB32_Premultiplied);
        pixels.setDevicePixelRatio(p.device()->devicePixelRatioF());
        pixels.fill(Qt::transparent);
        QPainter content(&pixels);
        content.setRenderHints(p.renderHints());
        content.setWorldTransform(p.worldTransform());
        drawContents(content, design, layer, cache);
        content.end();
        p.resetTransform();
        p.setOpacity(qAbs(2 * scene.opacity - 1));
        p.drawImage(QPoint(), pixels);
    } else
        drawContents(p, design, scene, cache);
    p.restore();
}
} // namespace kol
