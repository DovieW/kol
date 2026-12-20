#include "desktop/workbench.h"
#include <QJsonArray>
#include <QTemporaryDir>
#include <QtTest>

using namespace kol;
class WorkbenchTest final : public QObject {
    Q_OBJECT
  private slots:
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
        const auto config = results[0]["data"].toObject()["settings"];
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
