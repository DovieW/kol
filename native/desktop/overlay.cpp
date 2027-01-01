#include "overlay.h"
#include "core/profiles.h"
#include "icons.h"
#include <QCursor>
#include <QGuiApplication>
#include <QHash>
#include <QIcon>
#include <QImageReader>
#include <QMetaEnum>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QScopedValueRollback>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#include "platform/windows_dpi.h"
#endif
#ifdef KOL_LAYERS
#include <LayerShellQt/Window>
#endif

namespace kol {
namespace {
constexpr int hintHeight = 44, hintDuration = 1300;
constexpr int baseWidth = 242, baseHeight = 62;
constexpr int exitMs = 135, transitionMs = 120;
const QColor ink("#f8f8fc");
constexpr int enterButton = 9;
QPointF controlCenter(int id, bool recording, bool image) {
    if (!recording) return {image ? 101. : 121., 30};
    const int index = id == 2 ? -1 : id == 1 ? 0 : 1;
    return {image ? 101. + 52 * index : 121. + 60 * index, 30};
}
QString stageName(Dictation::State state) {
    return QString::fromLatin1(QMetaEnum::fromType<Dictation::State>().valueToKey(int(state)));
}
QString pasteProblem(const QString& failure) {
    static const QHash<QString, QString> labels{
        {"DestinationChanged", "Check focus"}, {"KolFocused", "Kol has focus"},
        {"ModifiersHeld", "Release keys"}, {"ClipboardBusy", "Clipboard busy"},
        {"ClipboardProtected", "Protected item"}, {"ClipboardTooLarge", "Item too large"},
        {"ClipboardUnsupported", "Clipboard format"}, {"ClipboardRead", "Clipboard read"},
        {"ClipboardWrite", "Clipboard write"}, {"ClipboardChanged", "New clipboard"},
        {"AccessRevoked", "Check access"}, {"InputBlocked", "Paste blocked"}};
    return labels.value(failure, "Check paste");
}
QString providerProblem(const QString& failure, bool cleanup) {
    if (failure == "MissingKey")
        return "API key missing";
    if (failure == "WalletError")
        return "Check wallet";
    if (failure == "BudgetExceeded")
        return "Budget reached";
    if (failure == "BudgetIdentity")
        return "Check LiteLLM ID";
    if (cleanup)
        return "Cleanup failed";
    static const QHash<QString, QString> titles{{"NoSpeech", "No speech"},
                                                {"ConnectionFailed", "Can't connect"},
                                                {"RateLimited", "Rate limited"},
                                                {"AccessDenied", "Access denied"},
                                                {"Rejected", "Request rejected"},
                                                {"Unavailable", "Unavailable"},
                                                {"Unconfirmed", "No confirmation"},
                                                {"Live", "Live interrupted"},
                                                {"PreflightFailed", "Mods unavailable"},
                                                {"BridgeInterrupted", "Mods interrupted"},
                                                {"ConnectionLost", "Connection lost"},
                                                {"ServerError", "Server error"},
                                                {"InvalidResponse", "Invalid reply"}};
    return titles.value(failure, "Transcription failed");
}
#ifdef Q_OS_WIN
void raisePill(HWND pill) {
    SetWindowPos(pill, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
}
#endif
void showPill(QWindow* window) {
    showFloatingWindow(window);
#ifdef Q_OS_WIN
    // Reassert stacking after Qt has mapped the native window. The timer
    // handles other applications covering it later.
    if (window->isVisible() && QGuiApplication::platformName() == "windows")
        raisePill(reinterpret_cast<HWND>(window->winId()));
#endif
}
} // namespace
void blendOverlayFrames(QImage& current, const QImage& previous, qreal progress) {
    if (progress >= 1. || current.format() != QImage::Format_ARGB32_Premultiplied ||
        (!previous.isNull() && (previous.size() != current.size() || previous.format() != current.format())))
        return;
    progress = qMax(0., progress);
    // Interpolate premultiplied components directly. SourceOver would
    // dim an opaque background halfway through the crossfade.
    const int weight = qRound(256 * progress * progress * (3. - 2. * progress));
    const auto mix = [weight](int a, int b) { return (a * (256 - weight) + b * weight + 128) >> 8; };
    const int width = current.width();
    for (int y = 0; y < current.height(); ++y) {
        auto* dst = reinterpret_cast<QRgb*>(current.scanLine(y));
        const auto* src = previous.isNull() ? nullptr : reinterpret_cast<const QRgb*>(previous.constScanLine(y));
        for (int x = 0; x < width; ++x) {
            const QRgb a = src ? src[x] : 0, b = dst[x];
            dst[x] = qRgba(mix(qRed(a), qRed(b)), mix(qGreen(a), qGreen(b)),
                           mix(qBlue(a), qBlue(b)), mix(qAlpha(a), qAlpha(b)));
        }
    }
}
void Overlay::endTransition() {
    transition_.invalidate();
    previousFrame_ = {};
}
static void drawEnterArrow(QPainter& p, QColor color) {
    p.setPen(QPen(color, 2.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(QPolygonF{{8,-7}, {8,2}, {-8,2}});
    p.drawPolyline(QPolygonF{{-2,-4}, {-8,2}, {-2,8}});
}
void drawControls(QPainter& p, bool recording, int hover, int pressed, bool enter, bool imageAction, bool enterAvailable) {
    const auto button = [&](int id, QPointF center, QColor color) {
        p.save();
        p.translate(center);
        p.setPen(Qt::NoPen);
        auto tint = color;
        tint.setAlpha(pressed == id ? 95 : hover == id ? 65 : 34);
        p.setBrush(tint);
        p.drawEllipse(QPointF(), 19, 19);
        if (id == enterButton) {
            drawEnterArrow(p, color);
            p.restore();
            return;
        }
        // Render the SVG for the actual monitor and overlay size, including
        // while hovering. Keep one raster per button on the painting thread.
        const auto matrix = p.deviceTransform();
        const auto side = qBound(1, qRound(22 * matrix.m11()), 512);
        static thread_local QImage cancelIcon, stop;
        QImage& glyph = id == 2 ? cancelIcon : stop;
        if (glyph.width() != side)
            glyph = iconImage(id == 2 ? "x" : "square", color, side);
        const QPointF origin = matrix.map(QPointF()) - QPointF(side / 2., side / 2.);
        const QRect pixels(origin.toPoint(), glyph.size());
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(matrix.inverted().mapRect(QRectF(pixels)), glyph);
        p.restore();
    };
    button(2, controlCenter(2, recording, imageAction), QColor("#ff737b"));
    if (recording)
        button(1, controlCenter(1, true, imageAction), QColor("#55df98"));
    if (enterAvailable) {
        button(enterButton, controlCenter(enterButton, true, imageAction),
               enter ? QColor("#55aaff") : QColor("#a0aab4"));
    }
}
QIcon appIcon() {
    QIcon icon;
    for (int size : {16, 22, 32, 48, 64, 128, 256}) {
        QImageReader reader(":/kol.svg");
        reader.setScaledSize(QSize(size, size));
        icon.addPixmap(QPixmap::fromImage(reader.read()));
    }
    return icon;
}
Overlay::Overlay() {
    setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
             Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint);
    auto format = requestedFormat();
    format.setAlphaBufferSize(8);
    setFormat(format);
    setTitle("Kol dictation");
    resize(baseWidth, baseHeight);
    problemTimeout_.setSingleShot(true);
    connect(&problemTimeout_, &QTimer::timeout, this, [this] { state(Dictation::State::Idle); });
    capacityTimeout_.setSingleShot(true);
    connect(&capacityTimeout_, &QTimer::timeout, this, [this] { update(); });
    enterReset_.setSingleShot(true);
    enterReset_.setTimerType(Qt::PreciseTimer);
    connect(&enterReset_, &QTimer::timeout, this, [this] {
        layoutQueue();
        animation();
    });
    tick_.setTimerType(Qt::PreciseTimer);
    dismiss_.setSingleShot(true);
    connect(&dismiss_, &QTimer::timeout, this, &Overlay::finishExit);
    startupDelay_.setSingleShot(true);
    startupDelay_.setTimerType(Qt::PreciseTimer);
    connect(&startupDelay_, &QTimer::timeout, this, [this] {
        if (status_ == Dictation::State::Starting)
            state(status_);
    });
    // Inactive Cocoa panels and zero-alpha Windows pixels can miss mouse
    // movement. Only sample the cursor while showing interactive controls.
    pointerFallback_.setInterval(16);
    connect(&pointerFallback_, &QTimer::timeout, this, [this] {
        if (!isVisible() || exit_.isValid() || status_ == Dictation::State::Idle) {
            pointerFallback_.stop();
            return;
        }
        pointer(mapFromGlobal(QCursor::pos()));
    });
    connect(&tick_, &QTimer::timeout, this, [this] {
        if (transition_.isValid() && transition_.elapsed() >= transitionMs) {
            endTransition();
            animation();
        }
        update();
    });
    // Windows can apply a suggested rectangle and update the work area
    // after notifying Qt about a DPI change. Reapply the design once those
    // messages have settled, even on a single display or a paused meter.
    displayLayout_.setSingleShot(true);
    connect(&displayLayout_, &QTimer::timeout, this, [this] {
        if (!isVisible() || exit_.isValid())
            return;
        endTransition();
        resize(desiredSize());
        position();
        update();
    });
    const auto observeScreen = [this](QScreen* display) {
        disconnect(workAreaChanged_);
        if (display)
            workAreaChanged_ = connect(display, &QScreen::availableGeometryChanged, this,
                                       [this] { displayLayout_.start(); });
        if (isVisible())
            displayLayout_.start();
    };
    connect(this, &QWindow::screenChanged, this, observeScreen);
    observeScreen(screen());
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() == "windows") {
        // Windows can report WS_EX_TOPMOST even with a normal foreground
        // window above the pill. Check only while visible, including pauses.
        auto* stacking = new QTimer(this);
        stacking->setInterval(500);
        connect(this, &QWindow::visibleChanged, stacking, [stacking](bool visible) {
            if (visible)
                stacking->start();
            else
                stacking->stop();
        });
        connect(stacking, &QTimer::timeout, this, [this] {
            if (!isVisible() || !handle() || suppressed_ || exit_.isValid())
                return;
            const auto pill = reinterpret_cast<HWND>(winId());
            const auto foreground = GetForegroundWindow();
            const auto topmost = [](HWND w) { return GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOPMOST; };
            if (topmost(pill)) {
                if (!foreground || foreground == pill || topmost(foreground))
                    return;
                auto above = GetWindow(pill, GW_HWNDPREV);
                for (int i = 0; above && above != foreground && i < 128; ++i)
                    above = GetWindow(above, GW_HWNDPREV);
                if (above != foreground)
                    return;
            }
            raisePill(pill);
        });
    }
#endif
}
void Overlay::configure(const QJsonObject& preferences) {
    if (exit_.isValid())
        finishExit();
    if (!problem_.isEmpty())
        state(Dictation::State::Idle);
    design_ = OverlayDesign(preferences);
    alternate_ = preferences["loadingOverrides"].toObject().isEmpty()
                     ? design_ : OverlayDesign(loadingValues(preferences));
    loading_ = false;
    activateDesign(status_ != Dictation::State::Idle && !recording());
    if (isVisible()) {
        if (design_.position == "off")
            return state(Dictation::State::Idle);
        animation();
        update();
    }
}
void Overlay::activateDesign(bool loading) {
    if (loading != loading_) {
        std::swap(design_, alternate_);
        loading_ = loading;
    }
    const auto& preferences = design_.values;
    smoothness_ = preferences["visualSmoothness"].toInt(35);
    timer_ = preferences["timer"].toBool();
    hoverControls_ = preferences["hoverControls"].toBool(true);
    if (!hoverControls_ && !imageAction_)
        clearHover();
    meter_ = preferences["meter"].toBool(true);
    // These meters have no time-based movement between syllables. Other
    // styles (and the optional loop mode) keep animating through pauses.
    static const QStringList meters{"studio", "wave", "level", "dots", "echo", "scope",
                                    "prism", "fireflies", "needle"};
    audioDriven_ = !preferences["recordingLoop"].toBool() &&
                   meters.contains(preferences["style"].toString("studio"));
    resting_ = false;
    previewEnabled_ = preferences["preview"].toBool();
    setWords(previewEnabled_ ? text_ : QString{});
    layoutQueue();
    if (isVisible())
        position();
}
bool Overlay::recording() const {
    return status_ == Dictation::State::Recording || status_ == Dictation::State::Starting;
}
void Overlay::animation() {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#ifdef Q_OS_MACOS
    const bool needsTracking = QGuiApplication::platformName() == "cocoa";
#else
    const bool needsTracking = design_.values["overlayOpacity"].toInt(100) == 0 &&
                               QGuiApplication::platformName() == "windows";
#endif
    const bool track = needsTracking && !demo_ && isVisible() && !exit_.isValid() && problem_.isEmpty() &&
                       status_ != Dictation::State::Idle && status_ != Dictation::State::NeedsAttention &&
                       (hoverControls_ || imageAction_);
    if (track != pointerFallback_.isActive()) {
        if (track)
            pointerFallback_.start();
        else
            pointerFallback_.stop();
    }
#endif
    if (exit_.isValid())
        return;
    if (demo_ && isVisible() && status_ == Dictation::State::Recording) {
        if (meter_)
            tick_.start(design_.reduced ? 50 : 17);
        else if (timer_)
            tick_.start(1000);
        else
            tick_.stop();
        return;
    }
    if (!isVisible() || design_.reduced || !problem_.isEmpty() || status_ == Dictation::State::NeedsAttention) {
        tick_.stop();
        return;
    }
    if (transition_.isValid() || enterReset_.isActive()) {
        tick_.start(16);
    } else if (inside_ && status_ != Dictation::State::Cancelling) {
        tick_.stop();
    } else if (status_ == Dictation::State::Selecting || (status_ == Dictation::State::Recording && (!meter_ || resting_))) {
        tick_.stop();
    } else if (loading_) {
        // The recorded duration stays fixed during processing. When the
        // meter is hidden, only an explicit or fallback spinner needs ticks.
        const auto indicators = design_.indicators(false, !design_.label(stageName(status_), detail_).isEmpty());
        if (indicators.meter || indicators.marker)
            tick_.start(17);
        else
            tick_.stop();
    } else {
        tick_.start(17);
    }
}
void Overlay::levels(const Levels& sample) {
    const auto changed = sample_.milliseconds() / 1000 != sample.milliseconds() / 1000;
    sample_ = sample;
    if (audioDriven_ && meter_ && !demo_ && status_ == Dictation::State::Recording) {
        const bool still = motion_.atRest() &&
            std::none_of(sample.bars.cbegin(), sample.bars.cend(), [](float v) { return v > 0; });
        if (still != resting_) {
            resting_ = still;
            // After a long pause, start the next syllable with one frame of
            // attack. Time spent resting must not turn it into a sudden jump.
            if (!still)
                lastFrame_ = qMax<qint64>(0, clock_.elapsed() - 17);
            animation();
            update();
        }
        if (still && !(timer_ && changed))
            return;
    }
    if (isVisible() && recording() && !inside_ && !tick_.isActive() &&
        (meter_ || (timer_ && changed)))
        update();
}
void Overlay::example(QJsonObject preferences, const QString& stage, const QJsonArray& peaks) {
    demo_ = true;
    peaks_ = peaks;
    preferences["hoverControls"] = false;
    if (preferences["overlay"] == "off") preferences["overlay"] = "bottom";
    configure(preferences);
    const auto index=QMetaEnum::fromType<Dictation::State>().keyToValue(stage.toLatin1().constData());
    detail_ = stage;
    state(index<0 ? Dictation::State::Transcribing : Dictation::State(index));
    preview(stage == "Starting" ? QString{} : captionSample);
    setFlag(Qt::WindowTransparentForInput,true);
}
void Overlay::closeExample() {
    if (!demo_) return;
    demo_=false;
    status_=Dictation::State::Idle;
    peaks_={};
    finishExit();
}
void Overlay::position() {
    positionOverlay(this,design_.position,qRound(22*design_.scale),"kol-dictation");
}
#ifdef Q_OS_WIN
QJsonObject Overlay::displayMetrics() const {
    if (!isExposed() || !handle() || QGuiApplication::platformName() != "windows")
        return {};
    const PerMonitorScope dpi;
    const auto hwnd = reinterpret_cast<HWND>(winId());
    const auto context = GetWindowDpiAwarenessContext(hwnd);
    RECT rect{};
    if (!GetClientRect(hwnd, &rect))
        return {};
    return {{"dpi", int(GetDpiForWindow(hwnd))},
            {"perMonitorV2", bool(AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))},
            {"windowDpr", devicePixelRatio()}, {"frameDpr", frame_.devicePixelRatio()},
            {"windowPixels", QJsonArray{int(rect.right - rect.left), int(rect.bottom - rect.top)}},
            {"framePixels", QJsonArray{frame_.width(), frame_.height()}}};
}
#endif
int Overlay::stackHeight() const {
    return stacked_.size() * 22 + (issue_.isEmpty() ? 0 : 46);
}
void Overlay::showEnterReset() {
    if (!recording() || !enterAvailable_ || !isVisible() || design_.values["overlayOpacity"].toInt(100) == 0)
        return;
    enterReset_.start(hintDuration);
    layoutQueue();
    animation();
}
int Overlay::hintOffset() const {
    return enterReset_.isActive() && !design_.position.startsWith("top") ? hintHeight : 0;
}
QPointF Overlay::bodyOffset() const {
    return {(width() / design_.scale - design_.contentSize(!text_.isEmpty()).width()) / 2., double(stackHeight() + hintOffset())};
}
QSize Overlay::desiredSize() const {
    if (!problem_.isEmpty()) {
        const int width = problem_.size() <= 16 ? 172 : 288;
        return {qRound(width * design_.scale), qRound(44 * design_.scale)};
    }
    const auto content=design_.contentSize(!text_.isEmpty());
    const auto w=qMax(content.width(),issue_.isEmpty() ? 0. : 368.);
    const auto h=stackHeight() + (issue_.isEmpty() || activeId_!=blockedId_ ? content.height() : 2.);
    // Expand away from the anchored edge so the waveform and hit targets stay put.
    const bool centered = !design_.position.startsWith("top") && !design_.position.startsWith("bottom");
    const int extra = enterReset_.isActive() ? hintHeight * (centered ? 2 : 1) : 0;
    return {qRound(w * design_.scale), qRound((h + extra) * design_.scale)};
}
void Overlay::layoutQueue() {
    const auto target = desiredSize();
    if (target != size()) {
        resize(target);
        if (isVisible())
            position();
    }
    setFlag(Qt::WindowTransparentForInput, demo_ || (!hoverControls_ && issue_.isEmpty() &&
                                                    !imageAction_ && !caption_.overflow));
    update();
}
void Overlay::queue(const QJsonArray& jobs, Dictation::State current, const QString& selecting) {
    if (jobs.size() < 5)
        capacityTimeout_.stop();
    // A cancelled job still emits a queue update before the device drains.
    // Dismiss the pixels we actually presented, including a wider recovery
    // prompt, before any resize or return to the meter.
    if (current == Dictation::State::Idle)
        return state(Dictation::State::Idle);
    if (current == Dictation::State::Cancelling) {
        const auto& processing = loading_ ? design_ : alternate_;
        const bool dismiss = inside_ || (!issue_.isEmpty() && activeId_ == blockedId_);
        if (!isVisible() || exit_.isValid() || dismiss ||
            (jobs.size() <= 1 && processing.label("Cancelling", {}).isEmpty()))
            return state(Dictation::State::Idle);
    }
    if (exit_.isValid())
        finishExit();
    const auto old = activeId_;
    const auto oldBlocked = blockedId_;
    const auto oldImage = imageId_;
    // A crop can belong to a later clip while delivery waits at the head.
    // Keep live mic controls available, but never skip a different image.
    const bool focusPicker = !selecting.isEmpty() && current != Dictation::State::Starting &&
                             current != Dictation::State::Recording;
    stacked_.clear();
    activeId_.clear();
    blockedId_.clear();
    imageId_.clear();
    imageAction_ = attached_ = lateImage_ = false;
    issue_.clear();
    for (int i = 0; i < jobs.size(); ++i) {
        const auto job = jobs.at(i).toObject();
        const auto id = job["id"].toString();
        const auto state = job["state"].toString();
        const bool active = focusPicker ? id == selecting : job["active"].toBool();
        if (active) {
            activeId_ = id;
            detail_ = job["detail"].toString();
            imageAction_ = !selecting.isEmpty() || (job["wantsImage"].toBool() && state != "Cleaning" &&
                                                    state != "NeedsAttention");
            imageId_ = selecting.isEmpty() ? id : selecting;
            attached_ = selecting.isEmpty() && job["hasImage"].toBool();
        }
        if (i == 0 && state == "NeedsAttention") {
            const auto issue = job["issue"].toString();
            if (!active && (current == Dictation::State::Starting || current == Dictation::State::Recording) &&
                (issue == "Paste" || issue == "Enter"))
                continue;
            issue_ = issue;
            missingKey_ = job["failure"] == "MissingKey";
            providerProblem_ = issue_ == "Paste" ? pasteProblem(job["pasteFailure"].toString())
                                                 : providerProblem(job["failure"].toString(), issue_ == "Cleanup");
            lateImage_ = issue_ == "Screenshot" && job["hasImage"].toBool();
            blockedId_ = id;
        } else if (!active) {
            const QString label = state == "Selecting"        ? "Selecting area"
                                  : state == "Waiting"        ? "Waiting to paste"
                                  : state == "Cleaning"       ? "Cleaning up"
                                  : state == "Inserting"      ? "Pasting"
                                  : state == "NeedsAttention" ? "Needs attention"
                                                              : "Transcribing";
            stacked_.append(QString("%1 · %2").arg(i + 1).arg(label));
        }
    }
    if (oldBlocked != blockedId_ || issue_ != "Enter")
        retryHint_.clear();
    if (issue_ == "Enter" || issue_ == "Paste") {
        waitingCount_ = stacked_.size();
        stacked_.clear();
    } else {
        waitingCount_ = 0;
    }
    if (old != activeId_ || oldBlocked != blockedId_ || oldImage != imageId_) {
        clearHover();
        setWords({});
        if (old != activeId_) {
            sample_ = {};
            motion_ = {};
            resting_ = false;
            clock_.start();
            lastFrame_ = 0;
        }
    }
    const auto next = focusPicker ? Dictation::State::Selecting : current;
    if (loading_ == (next != Dictation::State::Starting && next != Dictation::State::Recording))
        layoutQueue(); // A phase change will lay out the new design in state().
    state(next);
}
bool Overlay::showCapacity() {
    if (!isVisible() || stacked_.isEmpty())
        return false;
    // Borrow a status row so the Retry/Skip buttons never move under the cursor.
    capacityTimeout_.start(2200);
    update();
    return true;
}
void Overlay::paintQueue(QPainter& p) const {
    p.save();
    const auto mid = width() / design_.scale / 2.;
    auto font = QGuiApplication::font();
    font.setPixelSize(12);
    p.setFont(font);
    for (int i = 0; i < stacked_.size(); ++i) {
        const auto w = 186. + 8 * i;
        p.setBrush(QColor("#161b22"));
        p.setPen(QColor("#30363d"));
        p.drawRoundedRect(QRectF(mid - w / 2., 22 * i + 1, w, 34), 15, 15);
        const bool full = i == 0 && capacityTimeout_.isActive();
        p.setPen(QColor(full ? "#ffcc80" : "#b1bac4"));
        p.drawText(QRectF(mid - w / 2., 22 * i + 1, w, 23), Qt::AlignCenter,
                   full ? QStringLiteral("Five dictations pending") : stacked_.at(i));
    }
    if (!issue_.isEmpty()) {
        p.translate(mid - 184, stacked_.size() * 22);
        p.setBrush(QColor("#161b22"));
        p.setPen(QColor("#66512c"));
        p.drawRoundedRect(QRectF(2, 2, 364, 42), 17, 17);
        p.setPen(QColor("#ffcc80"));
        const QString title = issue_ == "Enter" && !retryHint_.isEmpty() ? retryHint_
                              : issue_ == "WeakSignal" ? "Little speech"
                              : issue_ == "Enter"        ? "Enter not sent"
                              : issue_ == "Copy"       ? "Copy failed"
                              : issue_ == "Clipboard"  ? "Next copy ready"
                              : lateImage_             ? "Image ready"
                              : issue_ == "Screenshot" ? "Screenshot"
                                                       : providerProblem_;
        p.drawText(QRectF(14, 4, 116, 38), Qt::AlignVCenter | Qt::TextWordWrap,
                   issue_ == "Paste" && waitingCount_ ? title + QString("\n%1 waiting").arg(waitingCount_) : title);
        const auto action = [&](int button, int left, int width, const QString& label) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(hover_ == button ? "#374653" : "#242c35"));
            p.drawRoundedRect(QRectF(left + 2, 8, width - 4, 30), 11, 11);
            p.setPen(ink);
            p.drawText(QRectF(left, 8, width, 30), Qt::AlignCenter, label);
        };
        action(5, 134, issue_ == "WeakSignal" ? 166 : 68, issue_ == "WeakSignal" ? "Transcribe anyway" : issue_ == "Clipboard" ? "Copy" : lateImage_ ? "Use image" :
               missingKey_ ? "Set up" : "Retry");
        if (issue_ == "Paste" || issue_ == "Screenshot" || issue_ == "Cleanup")
            action(6, 202, 104,
                   issue_ == "Paste"     ? "Copy instead"
                   : issue_ == "Cleanup" ? "Use original"
                                         : "Without image");
        if (issue_ == "Enter" && waitingCount_) {
            p.setPen(QColor("#b1bac4"));
            p.drawText(QRectF(202, 4, 104, 38), Qt::AlignCenter, QString("%1 waiting").arg(waitingCount_));
        }
        action(7, 306, 54, "Skip");
    }
    p.restore();
}
void Overlay::setWords(const QString& text) {
    const auto next = design_.caption(text);
    // Hold the visible passage while the provider appends more live text.
    // Scrolling to the end restores automatic following.
    scrollBack_ = scrollBack_ > 0 ? qBound(0., scrollBack_ + next.overflow - caption_.overflow, next.overflow) : 0.;
    text_ = text;
    caption_ = next;
}
void Overlay::preview(const QString& value) {
    if (exit_.isValid())
        return;
    const auto next = previewEnabled_ && design_.position != "off" && status_ != Dictation::State::Idle
                          ? value.right(600).simplified()
                          : QString{};
    if (text_ == next)
        return;
    const bool hadWords = !text_.isEmpty();
    const bool scrollable = caption_.overflow > 0;
    setWords(next);
    if (hadWords != !text_.isEmpty() || scrollable != (caption_.overflow > 0))
        layoutQueue();
    update();
}
bool Overlay::problem(const QString& message, const QString& id) {
    if (design_.position == "off" || message.isEmpty())
        return false;
    if (exit_.isValid())
        finishExit();
    tick_.stop();
    enterReset_.stop();
    startupDelay_.stop();
    endTransition();
    status_ = Dictation::State::Idle;
    setWords({});
    clearHover();
    problem_ = message.simplified();
    reviewId_ = id;
    setFlag(Qt::WindowTransparentForInput, false);
    resize(desiredSize());
    position();
    showPill(this);
    update();
    problemTimeout_.start(3200);
    return true;
}
void Overlay::finishExit() {
    endTransition();
    dismiss_.stop();
    tick_.stop();
    exit_.invalidate();
    hide();
    setFlag(Qt::WindowTransparentForInput, !hoverControls_);
    frame_ = {};
    backdrop_ = {};
    setWords({});
    activeId_.clear();
    blockedId_.clear();
    imageId_.clear();
    stacked_.clear();
    issue_.clear();
    imageAction_ = attached_ = false;
    clearHover();
    resize(qRound(design_.width * design_.scale), qRound(design_.height * design_.scale));
    detail_.clear();
}
void Overlay::suppress(bool hidden, QScreen* display) {
    suppressed_ = hidden;
    if (hidden) {
        clearHover();
        hide();
        animation();
    } else if (status_ != Dictation::State::Idle) {
        if (display && !isVisible())
            setScreen(display);
        state(status_);
        // Mapping an existing X11 surface restores its previous stacking
        // order underneath the new area picker. Wayland uses LayerOverlay.
        if (isVisible() && QGuiApplication::platformName() == "xcb")
            raise();
    }
}
void Overlay::state(Dictation::State next) {
    if (enterReset_.isActive() && next != Dictation::State::Recording) {
        enterReset_.stop();
        layoutQueue();
    }
    if (next != Dictation::State::Starting || demo_ || design_.position == "off")
        startupDelay_.stop();
    if (exit_.isValid()) {
        if (next == Dictation::State::Idle)
            return;
        finishExit();
    }
    if (next != Dictation::State::Idle) {
        const bool loading = next != Dictation::State::Starting && next != Dictation::State::Recording;
        if (loading != loading_)
            activateDesign(loading);
    }
    using State = Dictation::State;
    const bool canBlend = !demo_ && !design_.reduced && !suppressed_ && !inside_ &&
                          issue_.isEmpty() && stacked_.isEmpty() && text_.isEmpty();
    if (!canBlend || next == State::Idle || next == State::Cancelling ||
        next == State::NeedsAttention || next == State::Selecting)
        endTransition();
    if (next == Dictation::State::Idle || design_.position == "off") {
        const bool fadeOut = isVisible() && !design_.reduced && design_.position != "off" &&
                             problem_.isEmpty() && !frame_.isNull();
        animateExit_ = fadeOut && canBlend && status_ == State::Inserting && !imageAction_;
        status_ = Dictation::State::Idle;
        problemTimeout_.stop();
        problem_.clear();
        reviewId_.clear();
        clearHover();
        if (fadeOut) {
            exit_.start();
            tick_.start(16);
            dismiss_.start(exitMs + 100); // Fallback if the surface stops receiving paint events.
        } else {
            finishExit();
        }
        return;
    }
    if (!problem_.isEmpty()) {
        problemTimeout_.stop();
        setFlag(Qt::WindowTransparentForInput, !hoverControls_);
        problem_.clear();
        reviewId_.clear();
        clearHover();
        layoutQueue();
        if (isVisible()) position();
    }
    const auto old = status_;
    status_ = next;
    if (old != next) {
        resting_ = false;
        pressed_ = hover_ = 0;
        unsetCursor();
    }
    if (old == Dictation::State::Idle) {
        frame_ = {};
        sample_ = {};
        motion_ = {};
        lastFrame_ = 0;
        clock_.start();
    }
    // Defer only the startup surface. First audio must show Recording
    // immediately, even when it arrives during the grace period.
    if (next == Dictation::State::Starting && !demo_ && !isVisible()) {
        if (old != next)
            startupDelay_.start(250);
        if (startupDelay_.isActive())
            return;
    }
    // Keep input and metering live. Blend only the last submitted frame,
    // never a second animation or an old caption from another job.
    if (canBlend && isVisible() && !frame_.isNull() &&
        ((old == State::Starting && next == State::Recording) ||
         (old == State::Recording && (next == State::Stopping || next == State::Transcribing)))) {
        previousFrame_ = frame_;
        transition_.start();
    }
    if (!isVisible() && !suppressed_) {
        if (canBlend && recording()) {
            previousFrame_ = {};
            transition_.start();
        }
        position();
        waitForPointerExit_ = overPill(mapFromGlobal(QCursor::pos()));
        showPill(this);
    }
    animation();
    update();
}
int Overlay::button(QPointF point) const {
    if (exit_.isValid())
        return 0;
    if (!problem_.isEmpty()) {
        if (!QRectF(0, 0, width(), height()).contains(point)) return 0;
        return point.x() >= width() - 40 * design_.scale || reviewId_.isEmpty() ? 4 : 3;
    }
    point /= design_.scale;
    if (!issue_.isEmpty()) {
        auto pt = point - QPointF(width() / design_.scale / 2. - 184, stacked_.size() * 22);
        if (pt.y() >= 7 && pt.y() <= 39) {
            if (pt.x() >= 134 && pt.x() < (issue_ == "WeakSignal" ? 300 : 202))
                return 5;
            if (pt.x() >= 202 && pt.x() < 306 &&
                (issue_ == "Paste" || issue_ == "Screenshot" || issue_ == "Cleanup"))
                return 6;
            if (pt.x() >= 306 && pt.x() < 360)
                return 7;
        }
        if (activeId_ == blockedId_)
            return 0;
    }
    point -= bodyOffset();
    point -= design_.offset(!text_.isEmpty()) + design_.controls().topLeft();
    if (!inside_ || status_ == Dictation::State::Cancelling)
        return 0;
    if (imageAction_ && QLineF(point, QPointF(205, 30)).length() <= 19)
        return 8;
    if (!hoverControls_ || status_ == Dictation::State::Selecting)
        return 0;
    if (enterAvailable_ && QLineF(point, controlCenter(enterButton, true, imageAction_)).length() <= 22)
        return enterButton;
    if (recording() && QLineF(point, controlCenter(1, true, imageAction_)).length() <= 22)
        return 1;
    if (QLineF(point, controlCenter(2, recording(), imageAction_)).length() <= 22)
        return 2;
    return 0;
}
void Overlay::mousePressEvent(QMouseEvent* event) {
    pressed_ = event->button() == Qt::LeftButton ? button(event->position()) : 0;
    update();
}
void Overlay::mouseReleaseEvent(QMouseEvent* event) {
    const auto clicked = std::exchange(pressed_, 0);
    if (clicked && event->button() == Qt::LeftButton && clicked == button(event->position())) {
        if (clicked == enterButton) {
            emit toggleEnter();
        } else if (clicked >= 5) {
            const auto action = clicked == 5 && missingKey_ ? "providers"
                                : clicked == 5          ? "retry"
                                : clicked == 7        ? "skip"
                                : clicked == 8        ? "omit"
                                : issue_ == "Paste"   ? "copy"
                                : issue_ == "Cleanup" ? "raw"
                                                      : "omit";
            emit resolve(clicked == 8 ? imageId_ : blockedId_, action);
        } else if (clicked == 4) {
            state(Dictation::State::Idle);
        } else if (clicked == 3) {
            const auto id = reviewId_;
            state(Dictation::State::Idle);
            emit review(id);
        } else if (clicked == 1)
            emit stop();
        else
            emit cancel();
    }
    update();
}
void Overlay::mouseMoveEvent(QMouseEvent* event) {
    pointer(event->position());
}
void Overlay::wheelEvent(QWheelEvent* event) {
    if (exit_.isValid() || !caption_.overflow ||
        !caption_.pill.contains(event->position() / design_.scale - bodyOffset()))
        return event->ignore();
    const auto pixels = event->pixelDelta();
    const auto delta = pixels.isNull() ? event->angleDelta() : pixels;
    const auto amount = qAbs(delta.x()) > qAbs(delta.y()) ? delta.x() : delta.y();
    const auto distance = pixels.isNull() ? amount * .5 : amount / design_.scale;
    const auto next = qBound(0., scrollBack_ + distance, caption_.overflow);
    if (next != scrollBack_) {
        scrollBack_ = next;
        update();
    }
    event->accept();
}
void Overlay::clearHover() {
    inside_ = false;
    hover_ = pressed_ = 0;
    unsetCursor();
}
bool Overlay::overPill(QPointF point) const {
    return design_.body().contains(point / design_.scale - bodyOffset() - design_.offset(!text_.isEmpty()));
}
void Overlay::pointer(QPointF point) {
    if (exit_.isValid())
        return;
    const bool over = overPill(point);
    if (!over)
        waitForPointerExit_ = false;
    const bool wantsControls = !waitForPointerExit_ && (hoverControls_ || imageAction_) && over &&
                               problem_.isEmpty() && status_ != Dictation::State::Cancelling &&
                               status_ != Dictation::State::Idle && status_ != Dictation::State::NeedsAttention;
    if (inside_ != wantsControls) {
        inside_ = wantsControls;
        pressed_ = 0;
        endTransition();
        animation();
        update();
    }
    const auto hit = button(point);
    if (hover_ != hit) {
        hover_ = hit;
        setCursor(hit ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}
bool Overlay::event(QEvent* event) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if (event->type() == QEvent::DevicePixelRatioChange) {
        const bool result = QRasterWindow::event(event);
        endTransition();
        if (isVisible())
            displayLayout_.start();
        return result;
    }
#endif
    if (event->type() == QEvent::Enter) {
        pointer(static_cast<QEnterEvent*>(event)->position());
    }
    if (event->type() == QEvent::Leave) {
        // Moving between opaque buttons can generate Leave inside the pill.
        if (waitForPointerExit_ || pointerFallback_.isActive())
            pointer(mapFromGlobal(QCursor::pos()));
        else
            pointer({-1, -1});
    }
    return QRasterWindow::event(event);
}
void Overlay::paintEvent(QPaintEvent*) {
    if (demo_ && recording())
        sample_ = simulatedLevels(clock_.elapsed(), peaks_);
    if (recording() && meter_) {
        const auto now = clock_.elapsed();
        motion_.advance(sample_, now - lastFrame_, smoothness_);
        lastFrame_ = now;
    }
    if (status_ == Dictation::State::Idle) {
        const bool finalFrame = exit_.isValid() && exit_.elapsed() >= exitMs;
        // Continue loading motion through the fade instead of freezing the
        // last paste frame. Keep previews and interactive frames unchanged.
        if (animateExit_ && exit_.isValid() && !finalFrame && !frame_.isNull()) {
            QScopedValueRollback stage(status_, Dictation::State::Inserting);
            QPainter buffer(&frame_);
            paint(buffer);
        }
        QPainter painter(this);
        paint(painter);
        if (finalFrame && tick_.isActive()) {
            tick_.stop();
            dismiss_.start(20); // Let the transparent frame reach the compositor.
        }
        return;
    }
    // Keep the last presented pixels, including hover controls and preview.
    // Reuse the backing image for transitions and the exit fade.
    QPainter painter(this);
    // Match the raster backing store, including fractional monitor scaling.
    const qreal ratio = painter.deviceTransform().m11();
    if (frame_.size() != size() * ratio || frame_.devicePixelRatio() != ratio) {
        frame_ = QImage(size() * ratio, QImage::Format_ARGB32_Premultiplied);
        frame_.setDevicePixelRatio(ratio);
    }
    {
        QPainter buffer(&frame_);
        paint(buffer);
    }
    if (transition_.isValid()) {
        if (!previousFrame_.isNull() && (previousFrame_.size() != frame_.size() ||
                                         previousFrame_.devicePixelRatio() != ratio))
            endTransition();
        else
            blendOverlayFrames(frame_, previousFrame_, double(transition_.elapsed()) / transitionMs);
    }
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    // Blit in physical pixels. Never round the image to a logical destination
    // rectangle and scale it back, particularly for odd widths at 125/150%.
    painter.scale(1. / ratio, 1. / ratio);
    painter.drawImage(frame_.rect(), frame_, frame_.rect());
}
void Overlay::paint(QPainter& p) const {
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(QRect(QPoint{}, size()), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    if (status_ == Dictation::State::Idle && problem_.isEmpty()) {
        if (exit_.isValid()) {
            const auto remaining = qMax(0., 1. - double(exit_.elapsed()) / exitMs);
            p.setOpacity(remaining * remaining * (3. - 2. * remaining));
            p.drawImage(QPoint{}, frame_);
        }
        return;
    }
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(design_.scale, design_.scale);
    if (!problem_.isEmpty()) {
        const qreal w = width() / design_.scale;
        p.setPen(QColor("#484f58"));
        p.setBrush(QColor(22, 27, 34, 250));
        p.drawRoundedRect(QRectF(2, 2, w - 4, 40), 14, 14);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#e3b341"));
        p.drawEllipse(QPointF(16, 22), 3, 3);
        auto font = QGuiApplication::font();
        font.setPixelSize(13);
        p.setFont(font);
        p.setPen(ink);
        p.drawText(QRectF(26, 2, w - 66, 40), Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(problem_, Qt::ElideRight, int(w - 66)));
        p.translate(w - 21, 22);
        if (hover_ == 4) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, pressed_ == 4 ? 55 : 28));
            p.drawEllipse(QPointF(), 13, 13);
        }
        p.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap));
        static const auto close = iconImage("x", ink, 48);
        p.drawImage(QRectF(-8, -8, 16, 16), close);
        return;
    }
    if (enterReset_.isActive()) {
        p.save();
        const int left = enterReset_.remainingTime();
        if (!design_.reduced)
            p.setOpacity(std::clamp(std::min((hintDuration - left) / 160., left / 300.), 0., 1.));
        const double y = hintOffset() ? stackHeight() + hintHeight / 2.
                                      : height() / design_.scale - hintHeight / 2.;
        p.translate(width() / design_.scale / 2., y);
        const QColor ink(enterEnabled_ ? "#55aaff" : "#b5bec9");
        p.setPen(QPen(ink, 1.2));
        p.setBrush(QColor("#17212c"));
        p.drawEllipse(QPointF(), 18, 18);
        drawEnterArrow(p, ink);
        if (!enterEnabled_)
            p.drawLine(QPointF(-9, -10), QPointF(9, 10));
        p.restore();
    }
    paintQueue(p);
    if (!issue_.isEmpty() && activeId_ == blockedId_)
        return;
    p.translate(bodyOffset());
    OverlayScene scene;
    scene.stage = stageName(status_);
    scene.detail = detail_;
    scene.words = text_;
    scene.scrollBack = scrollBack_;
    scene.ms = clock_.elapsed();
    scene.duration = demo_ ? design_.exampleDuration(recording(), scene.ms) : sample_.milliseconds();
    scene.audio = motion_.frame();
    scene.controls = inside_ && (hoverControls_ || imageAction_) && status_ != Dictation::State::Cancelling;
    scene.imageAction = imageAction_;
    scene.attached = attached_;
    scene.enter = enterEnabled_;
    scene.enterAvailable = enterAvailable_;
    scene.hover = hover_;
    scene.pressed = pressed_;
    drawOverlay(p, design_, scene, &backdrop_);
}
} // namespace kol
