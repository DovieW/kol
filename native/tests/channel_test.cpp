#include "platform/insertion.h"
#include "desktop/runtime.h"
#include "ipc/browser.h"
#include "ipc/channel.h"
#include "providers/failure.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace kol;
class ChannelTest final : public QObject {
    Q_OBJECT
  private slots:
    void interruptedSessions() {
        QTemporaryDir root;
        Events first(root.path()), next(root.path());
        QJsonArray sent;
        next.onError = [&](const QJsonObject& event) { sent.append(event); };
        first.beginSession("fixture");
        next.beginSession("fixture");
        QCOMPARE(sent.last().toObject()["reason"].toString(), "Interrupted");
        next.sessionReady();
        next.beginSession("fixture");
        QCOMPARE(sent.last().toObject()["event"].toString(), "UnexpectedExit");
        next.endSession();
        next.beginSession("fixture");
        next.beginSession("other");
        next.beginSession({});
        QCOMPARE(sent.size(), 2);
    }
    void onlyErrorCodesLeaveTheDevice() {
        QTemporaryDir root;
        Events log(root.path());
        QJsonArray sent;
        log.onError = [&](const QJsonObject& event) { sent.append(event); };
        log.append(Events::Code::Completed);
        log.append(Events::Code::WindowShortcut);
        log.append(Events::Code::WindowForegroundAtFrame, 0);
        QVERIFY(sent.isEmpty());
        QVERIFY(log.diagnostics(true)["events"].toArray().isEmpty());
        for (int i = 0; i < 21; ++i)
            log.append(Events::Code::PasteRefused, int(DesktopInput::Failure::ClipboardUnsupported));
        QCOMPARE(sent.size(), 21);
        const auto last = sent.last().toObject();
        QCOMPARE(last.size(), 5);
        QCOMPARE(last["version"].toString(), QStringLiteral(KOL_VERSION));
        QCOMPARE(last["revision"].toString(), QStringLiteral(KOL_REVISION).left(12));
        QVERIFY(last["timestamp"].toInteger() > 0);
        QCOMPARE(last["reason"].toString(), "ClipboardUnsupported");
        QCOMPARE(last["event"].toString(), "PasteRefused");
        sent.removeFirst();
        QCOMPARE(log.diagnostics(true)["events"].toArray(), sent);
    }
    void originFollowsTheEvent() {
        QTemporaryDir root;
        QFile file(root.filePath("events.log"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        for (auto suffix : {"", " - 4.2.19 abcdef123456", " - content unsafe"})
            file.write("1800000000000 abcdef01 " + QByteArray::number(int(Events::Code::Problem)) + " -1" + suffix + "\n");
        file.close();
        const auto list=Events(root.path()).diagnostics(true)["events"].toArray();
        QCOMPARE(list.size(),3);
        QCOMPARE(list.at(0).toObject()["version"].toString(),"unknown");
        QCOMPARE(list.at(1).toObject()["version"].toString(),"4.2.19");
        QCOMPARE(list.at(1).toObject()["revision"].toString(),"abcdef123456");
        QCOMPARE(list.at(2).toObject()["revision"].toString(),"unknown");
    }
    void deliveryContextSurvivesRetry() {
        QTemporaryDir root;
        Events log(root.path());
        const QString detail = "F4/send/send/focusOff/first/clipboard/field";
        log.append({{Events::Code::PasteRefused, int(DesktopInput::Failure::DestinationChanged)}}, detail);
        log.append(Events::Code::PasteRetry);
        log.append(Events::Code::PasteSent);
        log.append({{Events::Code::Problem, -1}}, "untrusted text");
        auto errors = log.diagnostics(true)["events"].toArray();
        QCOMPARE(errors.size(), 2);
        QCOMPARE(errors.first().toObject()["context"].toString(), detail);
        QVERIFY(!errors.last().toObject().contains("context"));
    }
    void startupDiagnostics() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Events log(root.path());
        using Code = Events::Code;
        log.append(Code::CaptureStart);
        log.append({{Code::FirstWrite, 41}, {Code::InputRate, 48000}, {Code::InputReused, 0}});
        const auto events = log.diagnostics()["events"].toArray();
        QCOMPARE(events.size(), 4);
        QCOMPARE(events[0].toObject()["event"].toString(), "CaptureStart");
        QCOMPARE(events[1].toObject()["metric"].toInt(), 41);
        QCOMPARE(events[2].toObject()["metric"].toInt(), 48000);
        QCOMPARE(events[3].toObject()["event"].toString(), "InputReused");
        QCOMPARE(events[3].toObject()["timestamp"], events[1].toObject()["timestamp"]);
    }
    void distinguishPasteRefusalFromRecovery() {
        QTemporaryDir root;
        Events log(root.path());
        using Code = Events::Code;
        log.append(Code::PasteRefused); // A pre-upgrade event without a reason.
        log.append(Code::PasteRefused, int(DesktopInput::Failure::KolFocused));
        log.append(Code::PasteRetry);
        log.append(Code::PasteRefused, int(DesktopInput::Failure::ClipboardBusy));
        log.append(Code::CopyInstead);
        log.append(Code::Copied);
        const auto events = Events(root.path()).diagnostics()["events"].toArray();
        QCOMPARE(events.size(), 6);
        QCOMPARE(events[0].toObject()["reason"].toString(), "Unknown");
        QCOMPARE(events[1].toObject()["reason"].toString(), "KolFocused");
        QCOMPARE(events[2].toObject()["event"].toString(), "PasteRetry");
        QCOMPARE(events[3].toObject()["reason"].toString(), "ClipboardBusy");
        QCOMPARE(events[4].toObject()["event"].toString(), "CopyInstead");
        QCOMPARE(events[5].toObject()["event"].toString(), "Copied");
    }
    void retryDiagnosticsKeepTheFirstError() {
        QTemporaryDir root;
        Events log(root.path());
        using Code = Events::Code;
        log.append(Code::TranscriptionFailed, int(ProviderFailure::RateLimited));
        log.append(Code::TranscriptionAutoRetry);
        log.append(Code::TranscriptionFailed, int(ProviderFailure::Unconfirmed));
        log.append(Code::TranscriptionManualRetry);
        log.append(Code::Completed);
        const auto events = Events(root.path()).diagnostics()["events"].toArray();
        QCOMPARE(events.size(), 5);
        QCOMPARE(events[0].toObject()["reason"], "RateLimited");
        QCOMPARE(events[1].toObject()["event"], "TranscriptionAutoRetry");
        QCOMPARE(events[2].toObject()["reason"], "Unconfirmed");
        QCOMPARE(events[3].toObject()["event"], "TranscriptionManualRetry");
        QVERIFY(!events[4].toObject().contains("reason"));
    }
    void extensionDownload() {
        QTemporaryDir downloads;
        QVERIFY(downloads.isValid());
        QFile manifest(":/extension/manifest.json");
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        const auto name = "kol-chrome-" + QJsonDocument::fromJson(manifest.readAll()).object()["version"].toString();
        const auto first = exportExtension(downloads.path());
        QCOMPARE(QFileInfo(first).fileName(), name + ".zip");
        QVERIFY(QFileInfo(first).isFile());
        const auto second = exportExtension(downloads.path());
        QCOMPARE(QFileInfo(second).fileName(), name + " (1).zip");
        QProcess unzip;
        unzip.start(KOL_CMAKE, {"-E", "tar", "tf", first});
        QVERIFY(unzip.waitForFinished());
        QCOMPARE(unzip.exitCode(), 0);
        const auto entries =
            QString::fromUtf8(unzip.readAllStandardOutput()).remove('\r').split('\n', Qt::SkipEmptyParts);
        QCOMPARE(entries, QStringList({"manifest.json", "popup.html", "popup.js", "rules.js", "store.js",
                                       "style.css", "theme.js", "worker.js", "kol-16.png", "kol-32.png",
                                       "kol-48.png", "kol-128.png"}));
        QCOMPARE(QDir(downloads.path()).entryList(QDir::Files).size(), 2);
    }
    void browserStatusRequiresLiveConnection() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QFile manifest(":/extension/manifest.json");
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        const auto bundled = QJsonDocument::fromJson(manifest.readAll()).object()["version"].toString().toUtf8();
        QVERIFY(!bundled.isEmpty());
        QFile stale(root.filePath("browser-version"));
        QVERIFY(stale.open(QIODevice::WriteOnly));
        QCOMPARE(stale.write(bundled), bundled.size());
        stale.close();
        QList<QJsonObject> results;
        QObject lifetime;
        auto capture = [&](const QJsonObject& result) { results.append(result); };
        checkBrowser(root.path(), &lifetime, capture);
        QTRY_COMPARE(results.size(), 1);
        QVERIFY(!results.constLast()["connected"].toBool());

        QLocalServer helper;
        QVERIFY(helper.listen(socketPath(root.path()) + ".ack"));
        for (const QByteArray& version : {QByteArray("0.1.0"), bundled}) {
            checkBrowser(root.path(), &lifetime, capture);
            QTRY_VERIFY(helper.hasPendingConnections());
            auto* client = helper.nextPendingConnection();
            client->write(version + '\n');
            client->disconnectFromServer();
            QTRY_COMPARE(results.size(), 2);
            const auto result = results.takeLast();
            QVERIFY(result["connected"].toBool());
            QCOMPARE(result["compatible"].toBool(), version == bundled);
        }
    }
    void disconnectAndShutdown() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QLocalSocket window;
        int closed = 0;
        {
            Server server;
            QVERIFY(server.listen(root.path()));
            connect(&server, &Server::windowClosed, this, [&closed] { ++closed; });
            for (int i = 0; i < 2; ++i) {
                window.connectToServer(socketPath(root.path()));
                QTRY_COMPARE(window.state(), QLocalSocket::ConnectedState);
                const auto attach =
                    frame({{"action", "window.attach"}, {"ticket", server.windowTicket()}});
                QCOMPARE(window.write(attach), attach.size());
                QTRY_VERIFY(window.canReadLine());
                QVERIFY(QJsonDocument::fromJson(window.readLine()).object()["ok"].toBool());
                QVERIFY(server.hasWindow());
                if (!i) {
                    window.disconnectFromServer();
                    QTRY_COMPARE(closed, 1);
                    QVERIFY(!server.hasWindow());
                }
            }
            // Quit with the second window still attached, as happens on Ctrl+Q.
        }
        QTRY_COMPARE(window.state(), QLocalSocket::UnconnectedState);
        QCOMPARE(closed, 1);
    }
};
QTEST_GUILESS_MAIN(ChannelTest)
#include "channel_test.moc"
