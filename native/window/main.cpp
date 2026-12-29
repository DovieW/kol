#include "mic_comparison.h"
#include "audio/compressed.h"
#include <QSettings>
#include "core/settings.h"
#include "core/profiles.h"
#include "audio/wave.h"
#include "desktop/overlay.h"
#include "window/image_providers.h"
#include "desktop/workbench.h"
#include "ipc/channel.h"
#include "platform/session.h"
#ifdef Q_OS_WIN
#include "platform/windows_dpi.h"
#include <windows.h>
#include <dwmapi.h>
#endif
#include <QClipboard>
#ifdef Q_OS_MACOS
#include <QPermissions>
#endif
#ifdef KOL_KDE_TRAY
#include <KWindowSystem>
#endif
#include "window/scroll_filter.h"
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QKeySequence>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickWindow>
#include <QTimer>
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
    const bool packed = path.endsWith(".opus");
    if (!packed && !file.open(QIODevice::ReadOnly))
        return out;
    const auto samples = (packed ? opusBytes(path) : file.size() - WaveHeaderSize) / 2;
    const int bars = int(qMin<qint64>(180, samples));
    for (int i = 0; i < bars; ++i) {
        const auto start = samples * i / bars;
        if (!packed && !file.seek(WaveHeaderSize + start * 2))
            return {};
        const auto n = qMin<qint64>(samples * (i + 1) / bars - start, 4096) * 2;
        const auto bytes = packed ? opusPcm(path, start * 2, n) : file.read(n);
        if (bytes.isEmpty())
            return {};
        out.append(waveform(bytes, 1).value(0));
    }
    return out;
}
class Bridge final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString playingMic READ playingMic NOTIFY playingMicChanged)
    Q_PROPERTY(bool systemDark READ systemDark NOTIFY schemeChanged)
    Q_PROPERTY(qreal windowScale READ windowScale NOTIFY windowScaleChanged)
  public:
    MicComparison comparison;
    Q_INVOKABLE bool firstMicSetup() const {
        QSettings file(dataRoot()+"/microphones.ini",QSettings::IniFormat);
        return !file.value("setupShown",false).toBool();
    }
    Q_INVOKABLE void micSetupShown() {
        QSettings file(dataRoot()+"/microphones.ini",QSettings::IniFormat);
        file.setValue("setupShown",true);
    }
    Q_INVOKABLE QString compareMics(const QStringList& ids) {
#ifdef Q_OS_MACOS
        QMicrophonePermission permission;
        if (qApp->checkPermission(permission)==Qt::PermissionStatus::Undetermined) {
            qApp->requestPermission(permission,this,[](const QPermission&) {});
            return "Allow microphone access, then start again.";
        }
        if (qApp->checkPermission(permission)!=Qt::PermissionStatus::Granted)
            return "Allow microphone access in System Settings.";
#endif
        comparison.start(ids);
        return {};
    }
    Q_INVOKABLE QVariantMap micProgress() { return comparison.poll(); }
    QString playingMic() const { return comparison.playingMic(); }
    Q_INVOKABLE void listenMic(const QString& id) {
        if (auto* player = comparison.preview(id)) {
            connect(player, &QMediaPlayer::playingChanged, this, &Bridge::playingMicChanged,
                    Qt::UniqueConnection);
            if (player->isPlaying())
                player->pause();
            else
                player->play();
        }
    }
    Q_INVOKABLE void endMicSetup() {
        comparison.clear();
        emit playingMicChanged();
    }
    QPointer<QWindow> window;
    qreal windowScale() const { return window ? window->devicePixelRatio() : 0; }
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
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        // On Windows an in-place scaling change can leave the attached
        // Screen property unchanged even as Qt resizes the image requests.
        if (event->type() == QEvent::DevicePixelRatioChange && obj == window)
            QTimer::singleShot(0, this, &Bridge::windowScaleChanged);
#endif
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
    Q_INVOKABLE bool hasSharedTranscripts() const { return LibraryMonitor::hasSharedTranscripts(); }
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
    void playingMicChanged();
    void schemeChanged();
    void windowScaleChanged();

  private:
    QLocalSocket socket_;
};
} // namespace
int main(int argc, char** argv) {
    const bool prepare = argc == 2 && QByteArray(argv[1]) == "--prepare";
    if (!prepare && (argc != 2 || QByteArray(argv[1]) != "--attach"))
        return 2;
#ifdef Q_OS_WIN
    // The library runs in a separate process. Set its context before Qt
    // measures the screens, even when a launcher requested GDI scaling.
    const kol::PerMonitorScope dpi;
#endif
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
        bridge.window = window;
#ifdef Q_OS_WIN
        // Keep the native frame, system menu, resize handles and snap layouts.
        const auto styleCaption = [window] {
            const auto hwnd = reinterpret_cast<HWND>(window->winId());
            const auto color = window->color();
            const BOOL dark = color.lightness() < 128;
            const COLORREF background = RGB(color.red(), color.green(), color.blue());
            DwmSetWindowAttribute(hwnd, 20 /* immersive dark mode */, &dark, sizeof(dark));
            DwmSetWindowAttribute(hwnd, 35 /* caption color */, &background, sizeof(background));
        };
        QObject::connect(window, &QQuickWindow::colorChanged, window, styleCaption);
        styleCaption();
#endif
        QObject::connect(window, &QWindow::screenChanged, &bridge, &Bridge::windowScaleChanged,
                         Qt::QueuedConnection);
        emit bridge.windowScaleChanged();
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
