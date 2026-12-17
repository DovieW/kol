#include "audio/wave.h"
#include "desktop/overlay.h"
#include "ipc/channel.h"
#include <QClipboard>
#ifdef KOL_KDE_TRAY
#include <KWindowSystem>
#include <QWindow>
#include <QPointer>
#endif
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QQuickImageProvider>
#include <QPainter>
#include <cmath>
#include <QWheelEvent>
#include <QScopedValueRollback>
#include <QJsonDocument>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QSaveFile>
#include <QStyleHints>
#include <QUrl>
#include <QtConcurrentRun>
#include <iostream>

namespace {
using namespace kol;
// Scale once at the window boundary. Qt still owns inertia, hit testing and nested scrolling.
class ScrollFilter final : public QObject {
    bool forwarding = false;
    bool eventFilter(QObject* target, QEvent* event) override {
        if (forwarding || event->type() != QEvent::Wheel || !qobject_cast<QQuickWindow*>(target))
            return false;
        auto* wheel = static_cast<QWheelEvent*>(event);
        auto pixels = wheel->pixelDelta();
        auto angles = wheel->angleDelta();
        const auto delta = pixels.isNull() ? angles : pixels;
        if (wheel->modifiers() || !delta.y() || qAbs(delta.x()) > qAbs(delta.y()))
            return false;
        const int factor = pixels.isNull() ? 2 : 3;
        pixels.ry() *= factor;
        angles.ry() *= factor;
        QWheelEvent scaled(wheel->position(), wheel->globalPosition(), pixels, angles,
                           wheel->buttons(), wheel->modifiers(), wheel->phase(), wheel->inverted(),
                           wheel->source(), wheel->pointingDevice());
        scaled.setTimestamp(wheel->timestamp());
        QScopedValueRollback guard(forwarding, true);
        QCoreApplication::sendEvent(target, &scaled);
        wheel->setAccepted(scaled.isAccepted());
        return true;
    }
};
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
class IndicatorPreview final : public QQuickImageProvider {
  public:
    IndicatorPreview() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize&) override {
        const auto parts = id.split('/');
        const auto ms = parts.value(2).toInt();
        const int width = parts.value(4) == "wide" ? 146 : 104;
        QImage image(width * 2, 64, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        if (size) *size = image.size();
        QPainter p(&image);
        p.scale(2, 2);
        p.setRenderHint(QPainter::Antialiasing);
        Levels sample;
        const double phase = ms * 6.283185307179586 / 3000.;
        const auto volume = .67 + .23 * std::sin(phase * 2) + .1 * std::cos(phase * 5);
        for (int i = 0; i < 28; ++i) {
            const auto bar = .5 + .3 * std::sin(i * .8 - phase * 2) + .2 * std::sin(i * 1.6 - phase * 4);
            sample.bars.append(float(volume * bar));
        }
        const bool recording = parts.value(1) == "record";
        const auto levels = parts.value(6);
        if (recording && levels.size() == 56) {
            sample.bars.clear();
            for (const unsigned char bar : QByteArray::fromHex(levels.toLatin1()))
                sample.bars.append(bar / 255.f);
        }
        if (recording && (parts.value(0) == "sine" || parts.value(0) == "line")) {
            // Each preview is rendered independently. Derive a smooth amplitude
            // from its rolling window instead of sampling a single peak.
            double energy = 0;
            for (const auto bar : sample.bars)
                energy += bar * bar;
            sample.bars = {float(std::sqrt(energy / sample.bars.size()))};
        }
        if (parts.value(0) == "controls") {
            p.translate(width / 2., 16);
            p.scale(.74, .74);
            p.translate(-121, -30);
            drawControls(p, recording, 0, 0);
        } else {
            drawIndicator(p, parts.value(0), {6, 2, width - 12., 28}, ms,
                          recording ? &sample : nullptr, parts.value(3).replace('x', '#'),
                          qBound(50, parts.value(5, "100").toInt(), 250));
        }
        return image;
    }
};
class Bridge final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool systemDark READ systemDark NOTIFY schemeChanged)
  public:
#ifdef KOL_KDE_TRAY
    QPointer<QWindow> window;
#endif
    Bridge() {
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
    ScrollFilter scroll;
    app.installEventFilter(&scroll);
    app.setApplicationName("Kol");
    app.setDesktopFileName("app.kol.dictation");
    app.setWindowIcon(kol::appIcon());
    QQuickStyle::setStyle("Basic");
    Bridge bridge;
    if (!bridge.attach())
        return 1;
    QQmlApplicationEngine engine;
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
