#include "desktop/workbench.h"
#include <QJsonArray>
#include <QTemporaryDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QtTest>

using namespace kol;
class WorkbenchTest final : public QObject {
    Q_OBJECT
  private slots:
    void sharedAvailability() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        qputenv("TRANSCRIBE_STATE_DIR", temp.path().toUtf8());
        QVERIFY(!LibraryMonitor::hasSharedTranscripts());
        QVERIFY(!QFileInfo::exists(temp.filePath("speech")));
        QVERIFY(QDir().mkpath(temp.filePath("speech")));
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "shared-fixture");
            db.setDatabaseName(temp.filePath("speech/library.sqlite"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("CREATE TABLE transcripts(id TEXT PRIMARY KEY)"));
            QVERIFY(!LibraryMonitor::hasSharedTranscripts());
            QVERIFY(query.exec("INSERT INTO transcripts VALUES ('example')"));
            QVERIFY(LibraryMonitor::hasSharedTranscripts());
        }
        QSqlDatabase::removeDatabase("shared-fixture");
    }
    void externalLibraryChanges() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto root = temp.path() + "/transcribe";
        qputenv("TRANSCRIBE_STATE_DIR", root.toUtf8());
        LibraryMonitor monitor;
        QSignalSpy changed(&monitor, &LibraryMonitor::changed);
        monitor.observe(false, true);
        QVERIFY(!QFileInfo::exists(root));
        QVERIFY(QDir().mkpath(root + "/speech"));
        QFile shared(root + "/speech/library.sqlite");
        QVERIFY(shared.open(QFile::WriteOnly));
        QCOMPARE(shared.write("test"), 4);
        shared.close();
        QTRY_COMPARE(changed.size(), 1);
        QVERIFY(!changed.last().first().toBool());
        QFile files(root + "/library.sqlite3");
        QVERIFY(files.open(QFile::WriteOnly));
        QCOMPARE(files.write("disabled"), 8);
        files.close();
        QFile journal(shared.fileName() + "-wal");
        QVERIFY(journal.open(QFile::WriteOnly));
        QTest::qWait(400);
        QCOMPARE(changed.size(), 1); // Ignore unrelated files and an empty WAL.
        QCOMPARE(journal.write("update"), 6);
        QVERIFY(journal.flush());
        QTRY_COMPARE(changed.size(), 2);
        // A checkpoint may reuse the WAL at the same size. A writer can
        // keep this handle open for the lifetime of the other application.
        QVERIFY(journal.seek(0));
        QCOMPARE(journal.write("second"), 6);
        QVERIFY(journal.flush());
        QTRY_COMPARE(changed.size(), 3);
        journal.close();
        QVERIFY(journal.remove());
        QTRY_COMPARE(changed.size(), 4);
        monitor.observe(true, false);
        QVERIFY(files.open(QFile::Append));
        QCOMPARE(files.write("new run"), 7);
        files.close();
        QTRY_COMPARE(changed.size(), 5);
        QVERIFY(changed.last().first().toBool());
        monitor.observe(false, false);
        QVERIFY(files.remove());
        QTest::qWait(350);
        QCOMPARE(changed.size(), 5);
    }
    void readingLibrariesDoesNotTriggerRefresh() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        for (const auto* key :
             {"TRANSCRIBE_STATE_DIR", "TRANSCRIBE_CONFIG_DIR", "XDG_CONFIG_HOME", "XDG_STATE_HOME"})
            qputenv(key, root.path().toUtf8());
        Workbench engine;
        QList<QJsonObject> results;
        auto receive = [&results](const QJsonObject& data) { results << data; };
        engine.request("init", {}, receive);
        engine.request("library", {{"action", "list"}}, receive);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, 5000);
        QVERIFY(QFileInfo::exists(root.path() + "/library.sqlite3"));
        QVERIFY(QFileInfo::exists(root.path() + "/speech/library.sqlite"));
        LibraryMonitor monitor;
        QSignalSpy changed(&monitor, &LibraryMonitor::changed);
        monitor.observe(true, true);
        engine.request("libraryFiles", {{"kind", "file"}}, receive);
        engine.request("library", {{"action", "list"}}, receive);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 4, 5000);
        for (const auto& result : std::as_const(results))
            QVERIFY(result["ok"].toBool());
        QTest::qWait(400);
        QCOMPARE(changed.size(), 0);
    }
    void startsAndStopsRealTerminal() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        for (const auto* key :
             {"TRANSCRIBE_STATE_DIR", "TRANSCRIBE_CONFIG_DIR", "XDG_CONFIG_HOME", "XDG_STATE_HOME"})
            qputenv(key, root.path().toUtf8());
        QFile input(root.path() + "/media.wav");
        QVERIFY(input.open(QIODevice::WriteOnly));
        input.write("metadata-only fixture");
        input.close();
        Workbench engine;
        QSignalSpy errors(&engine, &Workbench::failed);
        QList<QJsonObject> results;
        auto receive = [&results](const QJsonObject& data) { results << data; };
        engine.request("libraryFiles", {{"kind", "file"}}, receive);
        engine.request("library", {{"action", "list"}}, receive);
        QCOMPARE(results.size(), 2);
        for (const auto& result : std::as_const(results)) {
            QVERIFY(result["ok"].toBool());
            QCOMPARE(result["data"], QJsonValue(QJsonArray{}));
        }
        QVERIFY(!QFileInfo::exists(root.path() + "/library.sqlite3"));
        results.clear();
        engine.request("init", {}, receive);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 5000);
        QVERIFY(results[0]["ok"].toBool());
        const auto config = results[0]["data"].toObject().value("settings");
        QVERIFY(config.isObject());
        engine.request("create", {{"settings", config}, {"input", input.fileName()}}, receive);
        engine.detach();
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, 5000);
        QVERIFY(results[1]["ok"].toBool());
        const auto id = results[1]["data"].toArray().first().toObject()["id"].toString();
        QVERIFY(!id.isEmpty());
        // Reattach without waiting for the closing process to die.
        engine.request("detail", {{"id", id}}, receive);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 3, 5000);
        QCOMPARE(results[2]["data"].toObject()["run"].toObject()["status"].toString(), "draft");
        engine.request("start", {{"id", id}}, receive);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 4, 5000);
        QVERIFY(!results[3]["ok"].toBool());
        QVERIFY(results[3]["error"].toString().contains("Confirm"));
        QSignalSpy drained(&engine, &Workbench::drained);
        engine.request("list", {}, receive);
        engine.drain();
        QTRY_COMPARE_WITH_TIMEOUT(drained.count(), 1, 5000);
        QCOMPARE(results.size(), 5);
        QVERIFY(!engine.busy());
        QCOMPARE(errors.count(), 0);
    }
};
QTEST_GUILESS_MAIN(WorkbenchTest)
#include "workbench_test.moc"
