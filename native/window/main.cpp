#include "core/settings.h"
#include "core/profiles.h"
#include "audio/wave.h"
#include "desktop/overlay.h"
#include "desktop/icons.h"
#include "desktop/workbench.h"
#include "ipc/channel.h"
#include "platform/session.h"
#include <QClipboard>
#ifdef KOL_KDE_TRAY
#include <KWindowSystem>
#include <QWindow>
#include <QPointer>
#endif
#include "window/scroll_filter.h"
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QKeySequence>
#include <QMutex>
#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickWindow>
#include <QTimer>
#include <QQuickImageProvider>
#include <QQuickStyle>
#include <QScreen>
#include <QWindow>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStyleHints>
#include <QUrl>
#include <QtConcurrentRun>
#include <cmath>
#include <iostream>
#include <utility>

namespace {
using namespace kol;
// Sample a bounded number of frames even for a multihour item. Playback uses the file itself.
QVariantList peaks(const QString& path) {
    QFile file(path);
    QVariantList out;
    if (!file.open(QIODevice::ReadOnly))
        return out;
    const auto samples = (file.size() - WaveHeaderSize) / 2;
    const int bars = int(qMin<qint64>(180, samples));
    for (int i = 0; i < bars; ++i) {
        const auto start = samples * i / bars;
        if (!file.seek(WaveHeaderSize + start * 2))
            return {};
        const auto bytes = file.read(qMin<qint64>(samples * (i + 1) / bars - start, 4096) * 2);
        if (bytes.isEmpty())
            return {};
        out.append(waveform(bytes, 1).value(0));
    }
    return out;
}
class GlyphProvider final : public QQuickImageProvider {
  public:
    GlyphProvider() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override {
        const auto image = iconImage(id.section('/',0,0), QColor("#" + id.section('/',1,1)),
                                     qBound(1, requested.width(), 512));
        if (size)
            *size = image.size();
        return image;
    }
};
// The window has one overlay editor. Share a single design and audio envelope
// across its preview and the visible thumbnails. URLs only carry a revision,
// animation time and style. No per-frame serialization or filesystem access.
class IndicatorPreview final : public QQuickImageProvider {
  public:
    IndicatorPreview() : QQuickImageProvider(Image) {}
    QVariantMap configure(const QVariantMap& options, const QVariantList& peaks, bool loading) {
        QMutexLocker lock(&mutex_);
        const auto prefs = QJsonObject::fromVariantMap(options);
        recordingDesign_ = OverlayDesign(prefs);
        loadingDesign_ = prefs["loadingOverrides"].toObject().isEmpty()
                             ? recordingDesign_ : OverlayDesign(loadingValues(prefs));
        const auto& design = loading ? loadingDesign_ : recordingDesign_;
        const auto levels = QJsonArray::fromVariantList(peaks);
        if (levels != levels_) {
            levels_ = levels;
            resetMotion();
        }
        const auto caption = design.caption(captionSample);
        return {{"revision", ++revision_},
                {"caption", caption.pill},
                {"overflow", caption.overflow},
                {"scale", design.scale},
                {"body", design.body()},
                {"controlDwell", controlDwellMs},
                {"controlLeave", controlLeaveMs},
                {"controlFade", controlFadeMs},
                {"normal", design.contentSize(false) * design.scale},
                {"words", design.contentSize(true) * design.scale}};
    }
    void release() {
        QMutexLocker lock(&mutex_);
        backdrop_ = {};
        recordingCache_ = loadingCache_ = {};
        levels_ = {};
        resetMotion();
    }
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override {
        QMutexLocker lock(&mutex_);
        const auto parts = id.split('/');
        const auto ms = parts.value(2).toLongLong();
        const bool recording = parts.value(1) == "record" || parts.value(1) == "Recording" ||
                               parts.value(1) == "Starting";
        const auto& design = recording ? recordingDesign_ : loadingDesign_;
        const auto& prefs = design.values;
        if (parts.first() == "frame") {
            OverlayScene scene;
            scene.stage = parts.value(1);
            scene.ms = ms;
            scene.duration = design.exampleDuration(recording, ms);
            scene.controls = parts.value(4) == "controls";
            scene.opacity = parts.value(5, "1").toDouble();
            if (prefs["preview"].toBool() && scene.stage != "Starting") {
                scene.words = captionSample;
                scene.scrollBack = parts.value(6).toDouble();
            }
            if (scene.stage == "Recording")
                scene.audio = recordingFrame(ms);
            const auto logical = design.contentSize(!scene.words.isEmpty());
            const auto factor = requested.isEmpty() ? design.scale :
                qMin(requested.width() / logical.width(), requested.height() / logical.height());
            QImage image((logical * factor).toSize(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            if (size)
                *size = image.size();
            QPainter p(&image);
            p.scale(factor, factor);
            drawOverlay(p, design, scene, &backdrop_);
            return image;
        }

        const bool reactive = !recording && prefs["loadingReactive"].toBool();
        const auto elapsed = design.reduced ? 0 : ms * prefs["overlaySpeed"].toInt(100) / 100;
        IndicatorFrame frame;
        if (recording)
            frame = recordingFrame(ms);
        else if (reactive)
            frame = loopingLevels(elapsed);
        const auto factor = requested.isEmpty() ? 1. : requested.height() / 32.;
        QImage image(qRound(146 * factor), qRound(32 * factor), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        if (size)
            *size = image.size();
        QPainter p(&image);
        p.scale(factor, factor);
        p.setRenderHint(QPainter::Antialiasing);
        drawIndicator(p, parts.first(), {6, 2, 134, 28}, elapsed, recording || reactive ? &frame : nullptr,
                      recording ? design.recordingColor : design.loadingColor,
                      prefs["visualSensitivity"].toInt(100), recording && prefs["recordingLoop"].toBool(),
                      recording ? &recordingCache_ : &loadingCache_);
        return image;
    }

  private:
    void resetMotion() {
        motion_ = {};
        lastFrame_ = -1;
    }
    IndicatorFrame recordingFrame(qint64 ms) {
        if (ms < lastFrame_)
            resetMotion();
        if (ms != lastFrame_) {
            motion_.advance(simulatedLevels(ms, levels_), lastFrame_ < 0 ? 17 : ms - lastFrame_,
                            recordingDesign_.values["visualSmoothness"].toInt(35));
            lastFrame_ = ms;
        }
        return motion_.frame();
    }
    QMutex mutex_;
    OverlayDesign recordingDesign_, loadingDesign_;
    OverlayBackdrop backdrop_;
    IndicatorCache recordingCache_, loadingCache_;
    QJsonArray levels_;
    IndicatorMotion motion_;
    qint64 lastFrame_ = -1;
    int revision_ = 0;
};
class Bridge final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool systemDark READ systemDark NOTIFY schemeChanged)
  public:
#ifdef KOL_KDE_TRAY
    QPointer<QWindow> window;
#endif
    ScrollFilter scroll;
    LibraryMonitor library;
    IndicatorPreview* preview = nullptr; // Owned by the QML engine.
    Q_INVOKABLE QVariantList sampleLevels(int environment) const {
        return previewLevels(environment).toVariantList();
    }
    Q_INVOKABLE QVariantMap configurePreview(const QVariantMap& options, const QVariantList& levels,
                                            bool loading) {
        return preview->configure(options, levels, loading);
    }
    Q_INVOKABLE void releasePreview() { preview->release(); }
    bool timings = false, waitingFrame = false, waitingInput = false;
    void timing(const QString& stage) {
        if (timings)
            request(0, "window.timing", {{"stage", stage}});
    }
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (waitingInput && (event->type() == QEvent::KeyPress ||
                             event->type() == QEvent::MouseButtonPress ||
                             event->type() == QEvent::TouchBegin)) {
            waitingInput = false;
            timing("input");
        }
        return QObject::eventFilter(obj, event);
    }
    Q_INVOKABLE void presentLibrary(QWindow* window) {
        if (timings) {
            waitingFrame = waitingInput = true;
            if (auto* quick = qobject_cast<QQuickWindow*>(window))
                quick->update(); // Also measure a raise with no scene changes.
        }
#ifdef Q_OS_MACOS
        presentMacLibrary(window);
#else
        if (window->visibility() == QWindow::Minimized)
            window->showNormal();
        window->show();
        window->raise();
        window->requestActivate();
#endif
    }
    Q_INVOKABLE void showMeetingControls(QWindow* window) {
        if (window)
            showFloatingWindow(window);
    }
    Q_INVOKABLE QRect availableArea(QWindow* window) const {
        auto* screen = window ? window->screen() : qApp->primaryScreen();
        return screen ? screen->availableGeometry() : QRect{};
    }
    Q_INVOKABLE QString newId() const { return kol::newId(); }
    Q_INVOKABLE void watchLibrary(bool files, bool shared) { library.observe(files, shared); }
    Bridge() {
        connect(&library, &LibraryMonitor::changed, this, &Bridge::libraryChanged);
        connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, this, &Bridge::schemeChanged);
        socket_.setReadBufferSize(responseLimit + 1);
        connect(&socket_, &QLocalSocket::disconnected, qApp, &QCoreApplication::quit);
        connect(&socket_, &QLocalSocket::readyRead, this, [this] {
            while (socket_.canReadLine()) {
                const auto obj = QJsonDocument::fromJson(socket_.readLine()).object();
                if (obj.isEmpty()) {
                    socket_.abort();
                    return;
                }
#ifdef KOL_KDE_TRAY
                if (obj["event"] == "activate") {
                    const auto token = obj["data"].toString();
                    if (window && !token.isEmpty()) {
                        KWindowSystem::setCurrentXdgActivationToken(token);
                        KWindowSystem::activateWindow(window);
                    }
                    continue;
                }
#endif
                emit message(obj.toVariantMap());
            }
            if (socket_.bytesAvailable() > responseLimit)
                socket_.abort();
        });
    }
    bool systemDark() const { return qApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark; }
    static QJsonObject readTicket() {
        std::string line;
        if (!std::getline(std::cin, line) || line.size() > 4096)
            return {};
        return QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
    }
    bool attach(const QJsonObject& auth) {
        timings = auth["timings"].toBool();
        if (auth["socket"].toString().isEmpty() || auth["ticket"].toString().isEmpty())
            return false;
        socket_.connectToServer(auth["socket"].toString());
        if (!socket_.waitForConnected(2000))
            return false;
        const auto hello = frame({{"action", "window.attach"}, {"ticket", auth["ticket"]}, {"id", 0}});
        if (socket_.write(hello) != hello.size())
            return false;
        // Windows named pipes can still be completing this write. flush() only
        // reports immediate progress. The event loop drains the queue in order.
        timing("attached");
        socket_.flush();
        return socket_.state() == QLocalSocket::ConnectedState;
    }
    Q_INVOKABLE QUrl suggestedFile(const QString& name) const {
        QDir folder(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
        if (!folder.exists() || folder.isRelative())
            folder = QDir::home();
        return QUrl::fromLocalFile(folder.filePath(QFileInfo(name).fileName()));
    }
    Q_INVOKABLE QVariantMap exportTarget(const QUrl& url, const QString& suffix) const {
        if (!url.isLocalFile() || url.fileName().isEmpty())
            return {};
        QString path = url.toLocalFile();
        // The Qt Quick fallback can leave out defaultSuffix in a dotted
        // directory. Confirm replacement for the exact name we will write.
        if (QFileInfo(path).suffix().isEmpty() && !suffix.isEmpty() && !path.endsWith('.'))
            path += "." + suffix;
        const QFileInfo file(path);
        return {{"url", QUrl::fromLocalFile(path)}, {"path", path}, {"exists", file.exists()}};
    }
    Q_INVOKABLE bool fitsEdit(const QString& text) const {
        // Count escaped UTF-8 including control characters. Leave room for
        // the title, identifiers, revision and both request envelopes.
        constexpr auto budget = requestLimit - 8192;
        if (text.size() < budget / 6)
            return true;
        return text.size() <= budget && frame({{"text", text}}).size() <= budget;
    }
    Q_INVOKABLE bool request(int id, const QString& action, const QVariantMap& params) {
        const auto bytes =
            frame({{"action", action}, {"params", QJsonObject::fromVariantMap(params)}, {"id", id}});
        return bytes.size() <= requestLimit && socket_.bytesToWrite() <= requestLimit &&
               socket_.write(bytes) == bytes.size();
    }
    Q_INVOKABLE void copy(const QString& text) { qApp->clipboard()->setText(text); }
    Q_INVOKABLE QString path(const QUrl& value) const { return value.toLocalFile(); }
    Q_INVOKABLE QString pretty(const QVariantMap& value) const {
        return QString::fromUtf8(QJsonDocument::fromVariant(value).toJson());
    }
    Q_INVOKABLE bool saveText(const QUrl& url, const QString& text) {
        if (!url.isLocalFile() || QFileInfo(url.toLocalFile()).isSymLink())
            return false;
        const auto bytes = text.toUtf8();
        QSaveFile file(url.toLocalFile());
        return file.open(QIODevice::WriteOnly)
#ifndef Q_OS_WIN
               && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
#endif
               && file.write(bytes) == bytes.size() && file.commit();
    }
    Q_INVOKABLE void waveformFor(const QUrl& url) {
        if (!url.isLocalFile())
            return;
        auto* task = new QFutureWatcher<QVariantList>(this);
        connect(task, &QFutureWatcherBase::finished, this, [this, url, task] {
            emit waveformReady(url.toString(), task->result());
            task->deleteLater();
        });
        task->setFuture(QtConcurrent::run(peaks, url.toLocalFile()));
    }
    Q_INVOKABLE QString shortcutText(const QString& key) const {
        return QKeySequence::fromString(key, QKeySequence::PortableText)
            .toString(QKeySequence::NativeText);
    }
    Q_INVOKABLE QString shortcut(int key, int modifiers) const {
        if (key >= Qt::Key_Shift && key <= Qt::Key_Alt)
            return {};
        return QKeySequence(QKeyCombination(Qt::KeyboardModifiers(modifiers), Qt::Key(key)))
            .toString(QKeySequence::PortableText);
    }
  signals:
    void libraryChanged(bool filesChanged);
    void message(const QVariantMap& packet);
    void waveformReady(const QString& url, const QVariantList& bars);
    void schemeChanged();

  private:
    QLocalSocket socket_;
};
} // namespace
int main(int argc, char** argv) {
    const bool prepare = argc == 2 && QByteArray(argv[1]) == "--prepare";
    if (!prepare && (argc != 2 || QByteArray(argv[1]) != "--attach"))
        return 2;
    QGuiApplication app(argc, argv);
    app.setApplicationName("Kol");
    app.setDesktopFileName("app.kol.dictation");
    app.setWindowIcon(kol::appIcon());
    QQuickStyle::setStyle("Basic");
    Bridge bridge;
    app.installEventFilter(&bridge.scroll);
    app.installEventFilter(&bridge);
#ifdef Q_OS_MACOS
    kol::prepareMacLibrary();
#endif
    QQmlApplicationEngine engine;
    engine.addImageProvider("glyph", new GlyphProvider);
    bridge.preview = new IndicatorPreview;
    engine.addImageProvider("indicator", bridge.preview);
    engine.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)}});
    const QUrl mainUrl("qrc:/ui/Main.qml");
    const auto open = [&](const QJsonObject& ticket) {
        if (!bridge.attach(ticket))
            return false;
        engine.load(mainUrl);
        if (engine.rootObjects().isEmpty())
            return false;
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        if (!window)
            return false;
#ifdef KOL_KDE_TRAY
        bridge.window = window;
#endif
        QObject::connect(window, &QQuickWindow::frameSwapped, &bridge, [&bridge] {
            if (!std::exchange(bridge.waitingFrame, false))
                return;
            bridge.timing("frame");
            QTimer::singleShot(0, &bridge, [&bridge] { bridge.timing("responsive"); });
        }, Qt::QueuedConnection);
        return true;
    };
    QFutureWatcher<QJsonObject> pending;
    QQmlComponent preload(&engine);
    if (prepare) {
        QObject::connect(&pending, &QFutureWatcherBase::finished, &app, [&] {
            if (!open(pending.result()))
                app.quit();
        });
        pending.setFuture(QtConcurrent::run(&Bridge::readTicket));
        preload.loadUrl(mainUrl);
    } else if (!open(Bridge::readTicket())) {
        return 1;
    }
    return app.exec();
}
#include "main.moc"
