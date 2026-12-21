#include "core/settings.h"
#include "core/profiles.h"
#include "audio/wave.h"
#include "desktop/overlay.h"
#include "desktop/icons.h"
#include "desktop/workbench.h"
#include "ipc/channel.h"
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
class IndicatorPreview final : public QQuickImageProvider {
  public:
    IndicatorPreview() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize&) override {
        const auto parts = id.split('/');
        const auto ms = parts.value(2).toLongLong();
        if (parts.first() == "frame") {
            const auto bytes = QByteArray::fromBase64(parts.value(3).toLatin1(), QByteArray::Base64UrlEncoding);
            const OverlayDesign design(QJsonDocument::fromJson(bytes).object());
            OverlayScene scene;
            scene.stage = parts.value(1);
            scene.ms = ms;
            scene.duration = 60000 + ms;
            scene.controls = parts.value(4)=="controls";
            if (design.values["preview"].toBool() && scene.stage != "Starting")
                scene.words = "A preview of your dictated words";
            if (scene.stage == "Recording")
                scene.audio = recordingFrame(ms, parts.value(5), design.values["visualSmoothness"].toInt(50));
            const auto factor = 2*design.scale;
            QImage image((design.contentSize(!scene.words.isEmpty()) * factor).toSize(),QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            if (size) *size=image.size();
            QPainter p(&image);
            p.scale(factor,factor);
            drawOverlay(p,design,scene);
            return image;
        }
        const int width = parts.value(4) == "wide" ? 146 : 104;
        QImage image(width * 2, 64, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        if (size) *size = image.size();
        QPainter p(&image);
        p.scale(2, 2);
        p.setRenderHint(QPainter::Antialiasing);
        const bool recording = parts.value(1) != "load";
        if (parts.value(0) == "controls") {
            p.translate(width / 2., 16);
            p.scale(.74, .74);
            p.translate(-121, -30);
            drawControls(p, recording, 0, 0);
        } else {
            IndicatorFrame frame;
            if (parts.value(1) == "record")
                frame = recordingFrame(ms, parts.value(6), parts.value(7, "50").toInt());
            const auto elapsed = parts.value(10)=="still" ? 0 : ms * parts.value(8,"100").toInt()/100;
            const bool reactive = !recording && parts.value(9)=="reactive";
            if (reactive) frame=loopingLevels(elapsed);
            drawIndicator(p, parts.value(0), {6, 2, width - 12., 28}, elapsed,
                          recording || reactive ? &frame : nullptr, parts.value(3).replace('x', '#'),
                          qBound(50, parts.value(5, "100").toInt(), 250), parts.value(9)=="loop");
        }
        return image;
    }

  private:
    // A tick paints the main preview and several thumbnails. Advance a single
    // shared snapshot once, regardless of which image Qt requests first.
    IndicatorFrame recordingFrame(qint64 ms, const QString& levels, int smoothness) {
        QMutexLocker lock(&mutex_);
        const bool recorded = levels.size() == 56;
        if (ms < lastFrame_ || recorded != recorded_) {
            motion_ = {};
            lastFrame_ = -1;
            recorded_ = recorded;
        }
        if (ms == lastFrame_ && smoothness == smoothness_)
            return motion_.frame();

        const auto sample=simulatedLevels(ms, recorded ? QByteArray::fromHex(levels.toLatin1()) : QByteArray{});
        motion_.advance(sample, lastFrame_ < 0 ? 17 : ms - lastFrame_, smoothness);
        lastFrame_ = ms;
        smoothness_ = smoothness;
        return motion_.frame();
    }
    QMutex mutex_;
    IndicatorMotion motion_;
    qint64 lastFrame_ = -1;
    int smoothness_ = 50;
    bool recorded_ = false;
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
    Q_INVOKABLE QString overlayToken(const QVariantMap& options) const {
        OverlayDesign design(QJsonObject::fromVariantMap(options));
        // Never include app rules, device names or prompts in an image source.
        design.values["followSystemMotion"]=false;
        design.values["reduceMotion"]=design.reduced;
        return QString::fromLatin1(QJsonDocument(design.values).toJson(QJsonDocument::Compact)
            .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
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
    bool attach() {
        std::string line;
        if (!std::getline(std::cin, line) || line.size() > 4096)
            return false;
        const auto auth = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
        if (auth["socket"].toString().isEmpty() || auth["ticket"].toString().isEmpty())
            return false;
        socket_.connectToServer(auth["socket"].toString());
        if (!socket_.waitForConnected(2000))
            return false;
        socket_.write(frame({{"action", "window.attach"}, {"ticket", auth["ticket"]}, {"id", 0}}));
        return socket_.flush() || !socket_.bytesToWrite();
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
    if (argc != 2 || QByteArray(argv[1]) != "--attach")
        return 2;
    QGuiApplication app(argc, argv);
    app.setApplicationName("Kol");
    app.setDesktopFileName("app.kol.dictation");
    app.setWindowIcon(kol::appIcon());
    QQuickStyle::setStyle("Basic");
    Bridge bridge;
    app.installEventFilter(&bridge.scroll);
    if (!bridge.attach())
        return 1;
    QQmlApplicationEngine engine;
    engine.addImageProvider("glyph", new GlyphProvider);
    engine.addImageProvider("indicator", new IndicatorPreview);
    engine.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)}});
    engine.load(QUrl("qrc:/ui/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
#ifdef KOL_KDE_TRAY
    bridge.window = qobject_cast<QWindow*>(engine.rootObjects().first());
#endif
    return app.exec();
}
#include "main.moc"
