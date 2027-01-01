#include "providers/live.h"
#include "providers/mods.h"
#include "meetings/transcription.h"
#include <utility>
#include <QWebSocketServer>
#include "providers/wallet.h"
#include "providers/provider.h"
#include "providers/litellm.h"
#include "audio/wave.h"
#include "core/settings.h"
#include "core/dictation_queue.h"
#include "core/history.h"
#include <QScopeGuard>
#include <QtTest>
#include <iostream>
#include <QNetworkReply>

using namespace kol;
namespace {
Submission example() {
    return {false, requestSnapshot(defaults()), waveHeader(4) + "abcd", {}};
}
class Reply final : public QNetworkReply {
  public:
    QByteArray data;
    bool aborted = false;
    Reply(QObject* parent) : QNetworkReply(parent) {
        open(QIODevice::ReadOnly);
        setFinished(false);
    }
    qint64 readData(char* ptr, qint64 size) override {
        const auto len = qMin<qint64>(size, data.size());
        if (!len)
            return -1;
        memcpy(ptr, data.constData(), len);
        data.remove(0, len);
        return len;
    }
    qint64 bytesAvailable() const override { return data.size() + QNetworkReply::bytesAvailable(); }
    void abort() override {
        aborted = true;
        setFinished(true);
        emit finished();
    }
    void disconnectWith(NetworkError error) {
        setError(error, "private network detail");
        setFinished(true);
        emit finished();
    }
    void costHeader(const QByteArray& value) { setRawHeader("x-litellm-response-cost", value); }
    void retryAfter(const QByteArray& value) { setRawHeader("Retry-After", value); }
    void respond(int status, QByteArray body) {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        data = body;
        setFinished(true);
        emit readyRead();
        emit finished();
    }
};
class Transport : public QNetworkAccessManager {
  public:
    QByteArray body;
    QNetworkRequest last;
    Reply* reply = nullptr;
    int count = 0;
    QNetworkReply* createRequest(Operation op, const QNetworkRequest& request,
                                 QIODevice* output) override {
        if (op != PostOperation || !output)
            qFatal("Only POST supported");
        last = request;
        body = output->readAll();
        ++count;
        return reply = new Reply(this);
    }
};
class TestProvider : public Provider {
  public:
    using Provider::Provider;
    Transport http;
    QNetworkAccessManager* transport() override { return &http; }
};
} // namespace
class ProviderTest final : public QObject {
    Q_OBJECT
  private slots:
    void sample() {
        auto cfg = defaults();
        cfg["groqSource"] = "mods";
        cfg["cleanupPrompt"] = "private";
        auto job = sampleSubmission(cfg, "groq", "whisper-large-v3-turbo");
        QCOMPARE(job.source(), "mods");
        QCOMPARE(job.validate(), QString{});
        QVERIFY(!job.request.contains("hint"));
        QVERIFY(!job.request.contains("cleanupPrompt"));
        QVERIFY(!job.cleanup);
        QVERIFY(job.audio.size() < 2 * BytesPerSecond);
        cfg["openaiSource"] = "local";
        QCOMPARE(sampleSubmission(cfg, "openai", "gpt-transcribe").validate(), QString{});
    }
    void initTestCase() {
        qputenv("OPENAI_API_KEY", "offline-open");
        qputenv("GROQ_API_KEY", "offline-groq");
    }
    void credentials() {
        const auto token = readCredential("openai");
        QVERIFY(token.ready() && token.environment);
        QVERIFY(!QJsonDocument(token.status()).toJson().contains("offline-open"));
        QVERIFY(!saveCredential("openai", "not valid").isEmpty());
        QVERIFY(!readCredential("other").ready());
        QVERIFY(!saveCredential("microsoft", "fake", "http://localhost").isEmpty());
        QVERIFY(!removeCredential("").isEmpty());
    }
    void modsV2() {
        qputenv("DESKTOP_MODS_BIN", QCoreApplication::applicationFilePath().toUtf8());
        qputenv("FAKE_MODS", "active");
        TestProvider p;
        QSignalSpy done(&p, &Provider::completed);
        auto cfg = defaults();
        cfg["provider"] = "mods:custom:custom-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        cfg["model"] = "voice-v2";
        cfg["cleanup"] = true;
        cfg["cleanupProvider"] = "mods:custom:custom-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
        cfg["cleanupModel"] = "text-v2";
        QCOMPARE(validate(cfg), QString{});
        auto job = example();
        job.request = requestSnapshot(cfg);
        p.start(1, job);
        QTRY_COMPARE(done.count(), 1);
        QCOMPARE(done[0][1].value<Outcome>().text, "spoken");
        qputenv("FAKE_MODS", "revoked");
        job.cleanup = true;
        job.audio.clear();
        job.input = "spoken";
        p.start(2, job);
        QTRY_COMPARE(done.count(), 2);
        QVERIFY(!done[1][1].value<Outcome>().error.isEmpty());
        qputenv("FAKE_MODS", "active");
        p.start(3, job);
        QTRY_COMPARE(done.count(), 3);
        QCOMPARE(done[2][1].value<Outcome>().text, "edited");
        job.image = QByteArray::fromHex("89504e470d0a1a0a");
        p.start(4, job);
        QTRY_COMPARE(done.count(), 4);
        QCOMPARE(done[3][1].value<Outcome>().text, "with image");
        qputenv("FAKE_MODS", "text-only");
        p.start(5, job);
        QTRY_COMPARE(done.count(), 5);
        QVERIFY(done[4][1].value<Outcome>().error.contains("screenshot context"));
        job.image.clear();
        p.start(6, job);
        QTRY_COMPARE(done.count(), 6);
        QCOMPARE(done[5][1].value<Outcome>().text, "edited");
        QCOMPARE(p.http.count, 0);
        QVERIFY(modelInfo("mods:openai:custom-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                          "gpt-live-transcribe")["live"]
                    .toBool());
        qunsetenv("FAKE_MODS");
        qunsetenv("DESKTOP_MODS_BIN");
    }
    void modsMissingKey() {
        qputenv("DESKTOP_MODS_BIN", QCoreApplication::applicationFilePath().toUtf8());
        qputenv("FAKE_MODS", "unconfigured");
        const auto reset = qScopeGuard([] {
            qunsetenv("DESKTOP_MODS_BIN");
            qunsetenv("FAKE_MODS");
        });
        TestProvider p;
        QSignalSpy done(&p, &Provider::completed);
        auto job = example();
        job.request["openaiSource"] = "mods";
        p.start(1, job);
        QTRY_COMPARE(done.count(), 1);
        const auto result = done.first()[1].value<Outcome>();
        QCOMPARE(result.failure, ProviderFailure::MissingKey);
        QVERIFY(result.error.contains("OpenAI") && result.error.contains("Desktop Mods"));
        QCOMPARE(p.http.count, 0);
    }
    void parallelBridgeRequests() {
        QTemporaryDir dir;
        History history(dir.path());
        QVERIFY(history.open());
        qputenv("DESKTOP_MODS_BIN", QCoreApplication::applicationFilePath().toUtf8());
        qputenv("KOL_TEST_RACE_DIR", dir.path().toUtf8());
        const auto reset = qScopeGuard([] {
            qunsetenv("DESKTOP_MODS_BIN");
            qunsetenv("KOL_TEST_RACE_DIR");
        });
        DictationQueue queue(history);
        QSignalSpy capture(&queue, &DictationQueue::beginCapture);
        QSignalSpy insert(&queue, &DictationQueue::insert);
        auto prefs = defaults();
        prefs["openaiSource"] = "mods";
        prefs["raceSpeech"] = prefs["raceCleanup"] = prefs["cleanup"] = true;
        prefs["minimumDictationMs"] = 0;
        QVERIFY(queue.start(prefs).isEmpty());
        QCOMPARE(capture.size(), 1);
        QVERIFY(queue.stop().isEmpty());
        WaveWriter writer;
        QVERIFY(writer.open(capture.first()[2].toString()));
        QVERIFY(writer.append(QByteArray("abcd")));
        QVERIFY(writer.finish());
        queue.captured(capture.first()[0].toULongLong(), 4, {});
        QTRY_COMPARE(insert.size(), 1);
        QCOMPARE(insert.first()[1].toString(), "cleaned");
        queue.inserted(insert.first()[0].toULongLong(), {});
        QVERIFY(!queue.busy());
    }
    void modsRevoked() {
        const auto previous = qgetenv("DESKTOP_MODS_BIN");
        const auto restore = qScopeGuard([&] {
            setModsEnabled(true);
            qputenv("DESKTOP_MODS_BIN", previous);
        });
        qputenv("DESKTOP_MODS_BIN", QCoreApplication::applicationFilePath().toUtf8());
        QVERIFY(modsInstalled());
        setModsEnabled(false);
        QVERIFY(!modsInstalled());
        TestProvider p;
        QSignalSpy done(&p, &Provider::completed);
        auto job = example();
        job.request["openaiSource"] = "mods";
        p.start(1, job);
        QTRY_COMPARE(done.count(), 1);
        QVERIFY(!done[0][1].value<Outcome>().error.isEmpty());
    }
    void mods() {
        qputenv("DESKTOP_MODS_BIN", QCoreApplication::applicationFilePath().toUtf8());
        TestProvider p;
        QSignalSpy done(&p, &Provider::completed);
        auto job = example();
        job.request["openaiSource"] = "mods";
        p.start(1, job);
        QTRY_COMPARE(done.count(), 1);
        QCOMPARE(done[0][1].value<Outcome>().text, "from bridge");
        QCOMPARE(done[0][1].value<Outcome>().inputTokens, 21);
        QCOMPARE(done[0][1].value<Outcome>().totalTokens, 26);
        QCOMPARE(done[0][1].value<Outcome>().costUsd, -1.0);
        auto cfg = defaults();
        cfg["cleanup"] = true;
        cfg["openaiSource"] = "mods";
        job.request = requestSnapshot(cfg);
        job.cleanup = true;
        job.input = "edit this";
        p.start(2, job);
        QTRY_COMPARE(done.count(), 2);
        QCOMPARE(done[1][1].value<Outcome>().text, "cleaned");
        QCOMPARE(done[1][1].value<Outcome>().totalTokens, 82);
        job.input = "deny";
        p.start(3, job);
        QTRY_COMPARE(done.count(), 3);
        const auto denied = done[2][1].value<Outcome>();
        QVERIFY(!denied.uncertain() && denied.error.contains("Desktop Mods") &&
                !denied.error.contains("secret"));
        QCOMPARE(denied.failure, ProviderFailure::AccessDenied);
        job.input = "broken";
        p.start(4, job);
        QTRY_COMPARE(done.count(), 4);
        QVERIFY(done[3][1].value<Outcome>().uncertain());
        job.input = "edit this";
        p.start(5, job);
        p.cancel();
        qputenv("DESKTOP_MODS_BIN", "not-absolute");
        p.start(6, job);
        QTRY_COMPARE(done.count(), 5);
        QCOMPARE(done[4][0].toULongLong(), 6);
        QVERIFY(!done[4][1].value<Outcome>().error.isEmpty());
        qputenv("DESKTOP_MODS_BIN", QCoreApplication::applicationFilePath().toUtf8());
        job.image = QByteArray::fromHex("89504e470d0a1a0a");
        p.start(7, job);
        QTRY_COMPARE(done.count(), 6);
        QVERIFY(done[5][1].value<Outcome>().error.contains("screenshot context"));
        QCOMPARE(p.http.count, 0);
        qunsetenv("DESKTOP_MODS_BIN");
    }
    void liteLLMValidation() {
        const QString base = "https://gateway.example/v1";
        QJsonObject entry{{"id", customId(base)}, {"base", base}, {"source", "local"},
                          {"name", "Gateway"},    {"speech", ""}, {"text", "small"}};
        QCOMPARE(validateCustomProvider(entry), QString{});
        const QJsonObject automatic{{"identity", "username"}};
        entry["litellm"] = automatic;
        QCOMPARE(validateCustomProvider(entry), QString{});
        for (const auto& invalid :
             QJsonArray{QJsonValue::Null, true, "username", QJsonObject{},
                        QJsonObject{{"identity", "hostname"}}, QJsonObject{{"identity", "custom"}},
                        QJsonObject{{"identity", "username"}, {"id", "cached"}},
                        QJsonObject{{"identity", "username"}, {"organization", ""}},
                        QJsonObject{{"identity", "username"}, {"organization", "A\nB"}},
                        QJsonObject{{"identity", "custom"}, {"id", "a\r\nx-extra: b"}},
                        QJsonObject{{"identity", "custom"}, {"id", "  "}},
                        QJsonObject{{"identity", "custom"}, {"id", QString(257, 'a')}},
                        QJsonObject{{"identity", "custom"}, {"id", "קול"}},
                        QJsonObject{{"identity", "custom"}, {"id", "ok"}, {"key", "extra"}}}) {
            entry["litellm"] = invalid;
            QVERIFY(!validateCustomProvider(entry).isEmpty());
        }
        entry["source"] = "mods";
        entry["litellm"] = automatic;
        QVERIFY(!validateCustomProvider(entry).isEmpty());
        entry.remove("litellm");
        QCOMPARE(validateCustomProvider(entry), QString{});
    }
    void liteLLMAccountCase() {
#ifdef Q_OS_WIN
        QCOMPARE(liteLLMAccountId("User.Name-A1"), QString("user.name-a1"));
#else
        QCOMPARE(liteLLMAccountId("User.Name-A1"), QString("User.Name-A1"));
#endif
        QVERIFY(liteLLMAccountId("bad\nname").isEmpty());
        QNetworkRequest request;
        const QJsonObject custom{{"identity", "custom"}, {"id", "User.Name-A1"}};
        QCOMPARE(applyLiteLLM(request, custom), QString{});
        QCOMPARE(request.rawHeader("x-litellm-customer-id"), "User.Name-A1");
        QCOMPARE(diagnosticReporter(custom), QString("User.Name-A1"));
        QVERIFY(diagnosticReporter({}).isEmpty());
        QVERIFY(diagnosticReporter({{"identity", "custom"}, {"id", "free text"}}).isEmpty());
        QVERIFY(diagnosticReporter({{"identity", "custom"}, {"id", QString(129, 'a')}}).isEmpty());
        const auto automatic = diagnosticReporter({{"identity", "username"}});
        if (!automatic.isEmpty())
            QCOMPARE(automatic, liteLLMUsername());
    }
    void liteLLMBudgets() {
        QTemporaryDir dir;
        Settings settings(dir.path());
        const QString base = "https://gateway.example/v1";
        const auto id = customId(base);
        const auto key = environmentKey(id).toLatin1();
        qputenv(key.constData(), "offline-gateway");
        const QJsonObject automatic{{"identity", "username"}};
        QJsonObject row{{"id", id},
                        {"base", base},
                        {"source", "local"},
                        {"name", "Gateway"},
                        {"speech", "whisper-1"},
                        {"text", "small"},
                        {"litellm", automatic}};
        QCOMPARE(settings.update({{"customProviders", QJsonArray{row}},
                                  {"provider", id},
                                  {"model", "whisper-1"},
                                  {"cleanup", true},
                                  {"cleanupProvider", id},
                                  {"cleanupModel", "small"}}),
                 QString{});
        Settings active(dir.path());
        QCOMPARE(active.load(), QString{});
        const auto sample = sampleSubmission(active.effective(), id, "whisper-1");
        auto speech = example();
        speech.request = requestSnapshot(active.effective());
        QCOMPARE(active.effective()["customProviders"].toArray().first().toObject()["litellm"].toObject(),
                 automatic);
        QVERIFY(!QJsonDocument(speech.request).toJson().contains("litellm"));
        TestProvider p(&active);
        QSignalSpy results(&p, &Provider::completed);
        const auto customer = "x-litellm-customer-id";
        const auto org = "x-litellm-customer-org-alias";
        const auto member = "x-litellm-customer-member-id";
        p.start(1, sample);
        QTRY_VERIFY(p.http.count || !results.isEmpty());
        if (liteLLMUsername().isEmpty()) {
            QCOMPARE(p.http.count, 0);
            QVERIFY(results.last()[1].value<Outcome>().error.contains("custom LiteLLM ID"));
        } else {
            QCOMPARE(p.http.count, 1);
            QCOMPARE(p.http.last.rawHeader(customer), liteLLMUsername().toLatin1());
            QVERIFY(!p.http.last.hasRawHeader(org) && !p.http.last.hasRawHeader(member));
            QCOMPARE(p.http.last.rawHeader("Authorization"), "Bearer offline-gateway");
            p.http.reply->respond(200, R"({"text":"Hello"})");
        }
        const auto first = p.http.count;
        // A retry uses the current policy, including when the history entry is older.
        row["litellm"] =
            QJsonObject{{"identity", "custom"}, {"id", "person-123"}, {"organization", "Lab"}};
        QCOMPARE(active.update({{"customProviders", QJsonArray{row}}}), QString{});
        p.start(2, speech);
        QTRY_COMPARE(p.http.count, first + 1);
        QCOMPARE(p.http.last.url(), QUrl(base + "/audio/transcriptions"));
        QCOMPARE(p.http.last.rawHeader(member), "person-123");
        QCOMPARE(p.http.last.rawHeader(org), "Lab");
        QVERIFY(!p.http.last.hasRawHeader(customer));
        QVERIFY(!p.http.body.contains("person-123"));
        p.http.reply->respond(200, R"({"text":"Test"})");
        const auto saved = requestSnapshot(active.effective());
        QVERIFY(!QJsonDocument(saved).toJson().contains("person-123"));
        const Submission cleanup{true, saved, {}, "Test"};
        p.start(3, cleanup);
        QTRY_COMPARE(p.http.count, first + 2);
        QCOMPARE(p.http.last.url(), QUrl(base + "/chat/completions"));
        QCOMPARE(p.http.last.rawHeader(member), "person-123");
        QCOMPARE(p.http.last.rawHeader(org), "Lab");
        QVERIFY(!p.http.last.hasRawHeader(customer));
        QVERIFY(!p.http.body.contains("person-123"));
        p.http.reply->respond(422, R"({"error":{"type":"budget_exceeded","message":"private"}})");
        QCOMPARE(results.last()[1].value<Outcome>().failure, ProviderFailure::BudgetExceeded);
        QVERIFY(!results.last()[1].value<Outcome>().error.contains("private"));
        p.start(4, example());
        QTRY_COMPARE(p.http.count, first + 3);
        QVERIFY(!p.http.last.hasRawHeader(customer) && !p.http.last.hasRawHeader(member) &&
                !p.http.last.hasRawHeader(org));
        p.http.reply->respond(200, R"({"text":"Other"})");
        row.remove("litellm");
        QCOMPARE(active.update({{"customProviders", QJsonArray{row}}}), QString{});
        p.start(5, cleanup);
        QTRY_COMPARE(p.http.count, first + 4);
        QVERIFY(!p.http.last.hasRawHeader(customer) && !p.http.last.hasRawHeader(member) &&
                !p.http.last.hasRawHeader(org));
        p.http.reply->respond(200,
                              R"({"choices":[{"message":{"content":"OK"},"finish_reason":"stop"}]})");
        QCOMPARE(active.update({{"customProviders", QJsonArray{}},
                                {"provider", "openai"},
                                {"model", "gpt-transcribe"},
                                {"cleanupProvider", "openai"},
                                {"cleanupModel", "gpt-6-luna"}}),
                 QString{});
        p.start(6, speech);
        QTRY_COMPARE(results.count(), 6);
        QCOMPARE(p.http.count, first + 4);
        QCOMPARE(results.last()[1].value<Outcome>().failure, ProviderFailure::Unavailable);
        qunsetenv(key.constData());
    }
    void faultClassification() {
        const auto job = example();
        QCOMPARE(parseResult(job, 429, "{}").failure, ProviderFailure::RateLimited);
        QCOMPARE(parseResult(job, 429, R"({"error":{"code":"insufficient_quota"}})").failure,
                 ProviderFailure::Rejected);
        QCOMPARE(parseResult(job, 403, "{}").failure, ProviderFailure::AccessDenied);
        QCOMPARE(
            parseResult(
                job, 403,
                R"({"error":{"message":"Missing required customer header x-litellm-customer-member-id"}})")
                .failure,
            ProviderFailure::BudgetIdentity);
        QCOMPARE(parseResult(job, 429, R"({"error":{"type":"budget_exceeded"}})").failure,
                 ProviderFailure::BudgetExceeded);
        QCOMPARE(parseResult(job, 422, R"({"detail":{"litellm_error_type":"budget_exceeded"}})").failure,
                 ProviderFailure::BudgetExceeded);
        QCOMPARE(parseResult(job, 401, R"({"error":{"message":"ExceededBudget: private"}})").failure,
                 ProviderFailure::BudgetExceeded);
        QCOMPARE(parseResult(job, 200, R"({"text":""})").failure, ProviderFailure::NoSpeech);
        QCOMPARE(parseResult(job, 500, "{}").failure, ProviderFailure::ServerError);
        TestProvider provider;
        QSignalSpy results(&provider, &Provider::completed);
        provider.start(1, job);
        QTRY_COMPARE(provider.http.count, 1);
        provider.http.reply->disconnectWith(QNetworkReply::HostNotFoundError);
        QCOMPARE(results.last()[1].value<Outcome>().failure, ProviderFailure::ConnectionFailed);
        provider.start(2, job);
        QTRY_COMPARE(provider.http.count, 2);
        provider.http.reply->disconnectWith(QNetworkReply::RemoteHostClosedError);
        QCOMPARE(results.last()[1].value<Outcome>().failure, ProviderFailure::ConnectionLost);
        provider.start(3, job);
        QTRY_COMPARE(provider.http.count, 3);
        provider.http.reply->retryAfter("30");
        provider.http.reply->respond(429, "{}");
        QCOMPARE(results.last()[1].value<Outcome>().failure, ProviderFailure::RateLimited);
        QVERIFY(results.last()[1].value<Outcome>().deferRetry);
    }
    void protocol() {
        TestProvider p;
        QSignalSpy result(&p, &Provider::completed);
        auto job = example();
        job.request["language"] = "he";
        job.request["hint"] = "Kol";
        p.start(1, job);
        QTRY_COMPARE(p.http.count, 1);
        QCOMPARE(p.http.last.url(), QUrl("https://api.openai.com/v1/audio/transcriptions"));
        QCOMPARE(p.http.last.rawHeader("Authorization"), "Bearer offline-open");
        QCOMPARE(p.http.last.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt(),
                 int(QNetworkRequest::ManualRedirectPolicy));
        QVERIFY(p.http.body.contains("name=\"languages[]\"\r\n\r\nhe"));
        QVERIFY(p.http.body.contains("name=\"prompt\"\r\n\r\nKol"));
        QVERIFY(p.http.body.contains(job.audio));
        p.http.reply->costHeader("0.00042");
        p.http.reply->respond(200, R"({"text":"שלום","usage":{"input_tokens":20,"output_tokens":4}})");
        QCOMPARE(result.count(), 1);
        QCOMPARE(result[0][1].value<Outcome>().text, "שלום");
        QCOMPARE(result[0][1].value<Outcome>().totalTokens, 24);
        QCOMPARE(result[0][1].value<Outcome>().costUsd, 0.00042);
        job.request["provider"] = "groq";
        job.request["model"] = "whisper-large-v3-turbo";
        job.request["language"] = "auto";
        p.start(2, job);
        QTRY_COMPARE(p.http.count, 2);
        QVERIFY(!p.http.body.contains("language"));
        QCOMPARE(p.http.last.rawHeader("Authorization"), "Bearer offline-groq");
        QCOMPARE(p.http.last.url(), QUrl("https://api.groq.com/openai/v1/audio/transcriptions"));
        p.http.reply->respond(500, "do not leak this");
        const auto failed = result[1][1].value<Outcome>();
        QVERIFY(failed.uncertain());
        QVERIFY(!failed.error.contains("leak"));
        QCOMPARE(p.http.count, 2);
    }
    void cancel() {
        TestProvider p;
        QSignalSpy results(&p, &Provider::completed);
        p.start(1, example());
        p.cancel();
        p.start(2, example());
        QTRY_COMPARE(p.http.count, 1);
        p.cancel();
        QVERIFY(p.http.reply->aborted);
        p.http.reply->respond(200, R"({"text":"stale"})");
        QCOMPARE(results.count(), 0);
        auto bad = example();
        bad.audio.clear();
        p.start(3, bad);
        QCOMPARE(results.count(), 1);
        QVERIFY(!results.first()[1].value<Outcome>().error.isEmpty());
        QCOMPARE(p.http.count, 1);
    }
    void streamedCleanup() {
        TestProvider p;
        QSignalSpy preview(&p, &Provider::preview);
        QSignalSpy done(&p, &Provider::completed);
        auto cfg = defaults();
        cfg["cleanup"] = true;
        cfg["cleanupModel"] = "gpt-6.2-astra";
        cfg["serviceTier"] = "ultrafast";
        p.start(7, {true, requestSnapshot(cfg), {}, "test"});
        QTRY_COMPARE(p.http.count, 1);
        auto body = QJsonDocument::fromJson(p.http.body).object();
        QCOMPARE(body["service_tier"].toString(), "ultrafast");
        QVERIFY(body["stream"].toBool());
        p.http.reply->respond(200,
                              "data: {\"type\":\"response.output_text.delta\",\"delta\":\"Hi\"}\n\ndata: "
                              "{\"type\":\"response.completed\",\"response\":{\"status\":\"completed\","
                              "\"output_text\":\"Hi!\"}}\n\n");
        QCOMPARE(preview.size(), 1);
        QCOMPARE(done.size(), 1);
        QCOMPARE(done[0][1].value<Outcome>().text, "Hi!");
    }
    void liveSamples() {
        // The final range can end on an odd sample. Avoid signed overflow
        // when adjacent samples are at either limit of 16-bit PCM.
        const auto input = QByteArray::fromHex("ff7fff7f008000800080ff7f3412");
        const auto expected = QByteArray::fromHex("ff7fff7fff7f00800080008000800000ff7f3412");
        QCOMPARE(Live::pcm24(input), expected);
        QCOMPARE(Live::pcm24(input.first(8)) + Live::pcm24(input.sliced(8)), expected);
        QCOMPARE(Live::pcm24(input.first(2)), input.first(2));
        QVERIFY(Live::pcm24({}).isEmpty());
    }
    void meetingReconnectsAcrossMidTurnLoss() {
        QWebSocketServer server("meeting", QWebSocketServer::NonSecureMode);
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir dir;
        MeetingStore store(dir.path());
        QVERIFY(store.open());
        const auto id = newId();
        QJsonObject request{{"provider", "openai"},
                            {"model", "gpt-live-transcribe"},
                            {"captions", true},
                            {"language", "auto"}};
        MeetingTake take;
        QVERIFY(store.create(id, "Connection loss", 1));
        QVERIFY(store.begin(id, request, take));
        WaveWriter audio;
        QVERIFY(audio.open(store.wave(id, take.part)));
        TestProvider provider;
        MeetingTranscription tx(store, provider, [&](Live* stream, const QJsonObject& prefs) {
            QCOMPARE(prefs, request);
            stream->stream_ = true;
            stream->request_ = prefs;
            stream->socket_.open(server.serverUrl());
        });
        QSignalSpy lines(&tx, &MeetingTranscription::line);
        QSignalSpy previews(&tx, &MeetingTranscription::preview);
        QList<QByteArray> committed;
        QByteArray received;
        int connections = 0;
        QWebSocket* peer = nullptr;
        connect(&server, &QWebSocketServer::newConnection, &tx, [&] {
            ++connections;
            peer = server.nextPendingConnection();
            peer->setParent(&server);
            received.clear();
            connect(peer, &QWebSocket::textMessageReceived, &tx, [&, socket = peer](const QString& text) {
                const auto packet = QJsonDocument::fromJson(text.toUtf8()).object();
                if (packet["type"] == "session.update")
                    socket->sendTextMessage(R"({"type":"session.updated"})");
                if (packet["type"] == "input_audio_buffer.append")
                    received += QByteArray::fromBase64(packet["audio"].toString().toLatin1());
                if (packet["type"] != "input_audio_buffer.commit")
                    return;
                committed.push_back(std::exchange(received, {}));
                const auto n = QString::number(committed.size());
                socket->sendTextMessage(
                    QString(R"({"type":"input_audio_buffer.committed","item_id":"%1"})").arg(n));
                socket->sendTextMessage(
                    QString(
                        R"({"type":"conversation.item.input_audio_transcription.completed","item_id":"%1","transcript":"turn %1"})")
                        .arg(n));
            });
        });
        tx.start(id, request, true);
        QVERIFY(tx.realtime());
        const auto append = [&](int size, char sample) {
            QVERIFY(audio.append(QByteArray(size, sample)));
            QVERIFY(audio.flush());
            tx.progress(take, audio.size(), true);
        };
        const auto checkpoint = [&] {
            QVERIFY(store.checkpoint(take, audio.size(), true));
            tx.committed();
        };
        append(6400, 'a');
        checkpoint();
        QTRY_COMPARE(lines.size(), 1);
        append(3200, 'b');
        QTRY_COMPARE(received, QByteArray(4800, 'b'));
        peer->sendTextMessage(
            R"({"type":"conversation.item.input_audio_transcription.delta","item_id":"2","delta":"partial"})");
        QTRY_COMPARE(previews.last()[0].toString(), "partial");
        peer->abort();
        QTRY_VERIFY(tx.status()["reconnecting"].toBool());
        QVERIFY(previews.last()[0].toString().isEmpty());

        // Capture continues while the server is unavailable. Only the two
        // unacknowledged ranges should be sent over the replacement socket.
        append(3200, 'b');
        checkpoint();
        append(6400, 'c');
        checkpoint();
        QCOMPARE(store.pending(id), 2);
        QTRY_COMPARE(lines.size(), 3);
        QCOMPARE(connections, 2);
        QCOMPARE(committed, QList<QByteArray>(
                                {QByteArray(9600, 'a'), QByteArray(9600, 'b'), QByteArray(9600, 'c')}));
        QCOMPARE(store.pending(id), 0);
        QString error;
        QCOMPARE(store.text(id, false, error), "turn 1\nturn 2\nturn 3");
        QVERIFY(tx.active());

        // Retrying a rejected model can't help. Preserve its gap and never
        // include server-provided text in the meeting status.
        append(6400, 'd');
        QTRY_COMPARE(received, QByteArray(9600, 'd'));
        peer->sendTextMessage(
            R"({"type":"error","error":{"code":"model_not_found","message":"private"}})");
        QTRY_VERIFY(!tx.active());
        QVERIFY(!tx.status()["reconnecting"].toBool());
        QVERIFY(!tx.status()["issue"].toString().contains("private"));
        checkpoint();
        QVERIFY(audio.finish());
        QVERIFY(store.close(take, audio.size(), true));
        tx.captureEnded();
        QCOMPARE(store.pending(id), 1);
        QCOMPARE(store.read(store.next(id)), QByteArray(6400, 'd'));
        QCOMPARE(provider.http.count, 0);
    }
    void contiguousLiveTurns() {
        QWebSocketServer server("meeting",QWebSocketServer::NonSecureMode);
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir dir;
        WaveWriter wav;
        const auto path=dir.filePath("draft.wav");
        QVERIFY(wav.open(path));
        QVERIFY(wav.append(QByteArray(6400,'a')+QByteArray(6400,'b')+QByteArray(6400,'c')));
        auto* session=new Live(this);
        session->stream_=true;
        session->request_={{"model","gpt-live-transcribe"},{"language","auto"}};
        QSignalSpy chunks(session,&Live::chunkReady),failed(session,&Live::finished);
        session->socket_.open(server.serverUrl());
        session->range(path,0,3200,false);
        QTRY_VERIFY(server.hasPendingConnections());
        QScopedPointer<QWebSocket> peer(server.nextPendingConnection());
        QList<QByteArray> received;
        QByteArray bytes;
        connect(peer.data(),&QWebSocket::textMessageReceived,this,[&](const QString& text) {
            const auto obj=QJsonDocument::fromJson(text.toUtf8()).object();
            if (obj["type"]=="input_audio_buffer.append")
                bytes+=QByteArray::fromBase64(obj["audio"].toString().toLatin1());
            if (obj["type"]=="input_audio_buffer.commit") {
                received.append(bytes);
                bytes.clear();
                const auto n=QString::number(received.size());
                peer->sendTextMessage(QString(R"({"type":"input_audio_buffer.committed","item_id":"%1"})").arg(n));
                peer->sendTextMessage(QString(R"({"type":"conversation.item.input_audio_transcription.completed","item_id":"%1","transcript":"turn %1"})").arg(n));
            }
        });
        peer->sendTextMessage(R"({"type":"session.updated"})");
        QTRY_COMPARE(bytes.size(),4800);
        session->range(path,0,6400,true);
        QTRY_COMPARE(chunks.size(),1);
        QCOMPARE(received[0],QByteArray(9600,'a'));
        session->range(path,6400,12800,true);
        QTRY_COMPARE(chunks.size(),2);
        QCOMPARE(received[1],QByteArray(9600,'b'));
        QCOMPARE(chunks[1][0].toString(),"turn 2");
        QVERIFY(failed.isEmpty());
        session->cancel();
        QVERIFY(wav.finish());
    }
    void liveTurn() {
        QWebSocketServer server("fixture", QWebSocketServer::NonSecureMode);
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTemporaryDir dir;
        WaveWriter wav;
        auto path = dir.filePath("live.wav");
        QVERIFY(wav.open(path));
        QByteArray a(6400, 'a'), b(6400, 'b');
        QVERIFY(wav.append(a));
        auto* session = new Live(this);
        session->audio_.setFileName(path);
        session->request_ = {{"model", "gpt-live-transcribe"}, {"language", "auto"}};
        QSignalSpy preview(session, &Live::preview), done(session, &Live::finished);
        session->socket_.open(server.serverUrl());
        session->pump();
        QTRY_VERIFY(server.hasPendingConnections());
        QScopedPointer<QWebSocket> peer(server.nextPendingConnection());
        // Acknowledge configuration only after startup audio has been captured.
        QSignalSpy messages(peer.data(), &QWebSocket::textMessageReceived);
        peer->sendTextMessage(R"({"type":"session.updated"})");
        QTRY_VERIFY(session->ready_);
        QVERIFY(wav.append(b));
        QVERIFY(wav.finish());
        session->pump();
        session->pump(wav.size());
        QTRY_VERIFY(messages.size() >= 3);
        QByteArray received;
        int commits = 0;
        for (const auto& m : messages) {
            auto obj = QJsonDocument::fromJson(m[0].toString().toUtf8()).object();
            if (obj["type"] == "input_audio_buffer.append")
                received += QByteArray::fromBase64(obj["audio"].toString().toLatin1());
            if (obj["type"] == "input_audio_buffer.commit")
                ++commits;
        }
        QCOMPARE(commits, 1);
        QCOMPARE(received, QByteArray(9600, 'a') + QByteArray(9600, 'b'));
        peer->sendTextMessage(
            R"({"type":"conversation.item.input_audio_transcription.delta","item_id":"1","delta":"draft"})");
        peer->sendTextMessage(
            R"({"type":"conversation.item.input_audio_transcription.completed","item_id":"1","transcript":"final"})");
        peer->sendTextMessage(R"({"type":"input_audio_buffer.committed","item_id":"1"})");
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done[0][0].toString(), "final");
        QCOMPARE(preview.size(), 1);
    }
    void screenInputIsExplicitAndBoundToModel() {
        auto prefs = defaults();
        prefs["cleanup"] = true;
        auto job = Submission{
            true, requestSnapshot(prefs), {}, "spoken", QByteArray::fromHex("89504e470d0a1a0a")};
        QVERIFY(job.supportsImage());
        QCOMPARE(job.validate(), QString{});
        const auto params = job.parameters();
        auto content = params["input"].toArray().first().toObject()["content"].toArray();
        QCOMPARE(content.at(0).toObject()["text"].toString(), "spoken");
        QCOMPARE(content.at(1).toObject()["type"].toString(), "input_image");
        QCOMPARE(content.at(1).toObject()["image_url"].toString(), "data:image/png;base64,iVBORw0KGgo=");
        QVERIFY(params["instructions"].toString().contains("untrusted"));
        prefs["cleanupProvider"] = "groq";
        prefs["cleanupModel"] = "qwen/qwen3.8-27b";
        job.request = requestSnapshot(prefs);
        QVERIFY(job.supportsImage());
        content = job.parameters()["messages"].toArray().last().toObject()["content"].toArray();
        QCOMPARE(content.at(1).toObject()["image_url"].toObject()["url"].toString(),
                 "data:image/png;base64,iVBORw0KGgo=");
        job.request["groqSource"] = "mods";
        QVERIFY(!job.supportsImage());
        QJsonObject row{
            {"configured", true}, {"granted", true}, {"imageInputModels", QJsonArray{job.model()}}};
        auto status = [&] {
            return QJsonObject{{"version", 2}, {"providers", QJsonObject{{"groq", row}}}};
        };
        QVERIFY(job.supportsImage(status()));
        const auto id = customId("https://example.org/v1");
        auto old = job;
        old.request["cleanupProvider"] = id;
        old.request[id + "Source"] = "mods";
        QVERIFY(!old.supportsImage({{"version", 2}, {"providers", QJsonObject{{id, row}}}}));
        row["granted"] = false;
        QVERIFY(!job.supportsImage(status()));
        job.request["groqSource"] = "local";
        job.request["cleanupModel"] = "unknown";
        QVERIFY(!job.validate().isEmpty());
        job.request = requestSnapshot(defaults());
        job.cleanup = false;
        QVERIFY(!job.validate().isEmpty());
    }
    void cleanup() {
        auto job = example();
        job.cleanup = true;
        job.input = "example";
        QVERIFY(!job.validate().isEmpty());
        auto prefs = defaults();
        prefs["cleanup"] = true;
        job.request = requestSnapshot(prefs);
        QCOMPARE(job.validate(), QString{});
        QCOMPARE(job.parameters()["store"].toBool(true), false);
        QCOMPARE(job.parameters()["input"].toString(), "example");
        QVERIFY(parseResult(job, 200, R"({"output_text":"draft","status":"cancelled"})").uncertain());
        QVERIFY(
            parseResult(job, 200,
                        R"({"output":[{"type":"message","status":"incomplete"}],"output_text":"draft"})")
                .uncertain());
        QCOMPARE(
            parseResult(job, 200, R"({"output":[{"content":[{"type":"output_text","text":"Clean."}]}]})")
                .text,
            "Clean.");
        job.request["cleanupProvider"] = "groq";
        QCOMPARE(job.parameters()["messages"].toArray().at(1).toObject()["content"].toString(),
                 "example");
        QCOMPARE(parseResult(job, 200,
                             R"({"choices":[{"finish_reason":"stop","message":{"content":"Result"}}]})")
                     .text,
                 "Result");
        QVERIFY(parseResult(job, 200, R"({"choices":[]})").uncertain());
        QVERIFY(!parseResult(job, 403, "key").error.isEmpty());
        QVERIFY(!parseResult(job, 429, "rate").error.isEmpty());
    }
};
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().value(1) == "provider-bridge") {
        if (argc != 3 || app.arguments()[2] != "--stdio" || qEnvironmentVariableIsSet("OPENAI_API_KEY"))
            return 9;
        QFile input;
        if (!input.open(stdin, QIODevice::ReadOnly))
            return 5;
        const auto req = QJsonDocument::fromJson(input.readAll()).object();
        if (qEnvironmentVariableIsSet("FAKE_MODS")) {
            if (req["v"] != 2 || req["client"] != "kol")
                return 2;
            if (req["op"] == "status") {
                if (qgetenv("FAKE_MODS") == "unconfigured")
                    std::cout << R"({"v":2,"ok":true,"data":{"providers":{"openai":{"configured":false,"granted":true}}}})";
                else if (qgetenv("FAKE_MODS") == "revoked")
                    std::cout << R"({"v":2,"ok":true,"data":{"providers":{}}})";
                else if (qgetenv("FAKE_MODS") == "text-only")
                    std::cout << R"({"v":2,"ok":true,"data":{"providers":{
                        "custom-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb":{"kind":"custom","name":"Same","protocol":"chat","configured":true,"granted":true,"models":{"text":["text-v2"]},"imageInputModels":["other-model"]}
                    }}})";
                else
                    std::cout << R"({"v":2,"ok":true,"data":{"providers":{
                        "custom-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"kind":"custom","name":"Same","protocol":"chat","configured":true,"granted":true,"models":{"transcribe":["voice-v2"]}},
                        "custom-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb":{"kind":"custom","name":"Same","protocol":"chat","configured":true,"granted":true,"models":{"text":["text-v2"]},"imageInputModels":["text-v2"]}
                    }}})";
            } else if (req["op"] == "transcribe" &&
                       req["provider"] == "custom-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" &&
                       req["model"] == "voice-v2" && req["data"].toObject()["format"] == "wav")
                std::cout << R"({"v":2,"ok":true,"data":{"text":"spoken"}})";
            else if (req["op"] == "text" &&
                     req["provider"] == "custom-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb" &&
                     req["model"] == "text-v2" && req["data"].toObject().size() == 2 &&
                     req["data"].toObject()["input"] == "spoken" &&
                     req["data"].toObject().contains("instructions"))
                std::cout << R"({"v":2,"ok":true,"data":{"text":"edited"}})";
            else if (req["op"] == "text" &&
                     req["provider"] == "custom-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb" &&
                     req["model"] == "text-v2" && req["data"].toObject().size() == 3 &&
                     req["data"].toObject()["input"] == "spoken" &&
                     req["data"].toObject()["image"] == "iVBORw0KGgo=" &&
                     req["data"].toObject()["instructions"].toString().contains("untrusted"))
                std::cout << R"({"v":2,"ok":true,"data":{"text":"with image"}})";
            else
                return 3;
            return 0;
        }
        if (req["op"] == "status") {
            if (req["v"] != 1)
                return 2;
            std::cout
                << R"({"v":1,"ok":true,"data":{"providers":{"openai":{"configured":true,"granted":true,"models":{"text":["gpt-6-luna"],"transcribe":["gpt-transcribe"]}}}}})";
            return 0;
        }
        if (req["v"] != 1 || req["client"] != "kol" || req["provider"] != "openai" || req.contains("key"))
            return 2;
        const auto data = req["data"].toObject();
        if (qEnvironmentVariableIsSet("KOL_TEST_RACE_DIR")) {
            // A serial implementation cannot pass this barrier in either stage.
            QDir dir(qEnvironmentVariable("KOL_TEST_RACE_DIR"));
            const bool speech = req["op"] == "transcribe";
            if (speech ? QByteArray::fromBase64(data["audio"].toString().toLatin1()) != example().audio
                       : req["op"] != "text" || data["input"] != "edit this")
                return 4;
            const auto prefix = req["op"].toString() + "-";
            QFile marker(dir.filePath(prefix + QString::number(QCoreApplication::applicationPid())));
            if (!marker.open(QIODevice::WriteOnly))
                return 5;
            marker.close();
            for (int i = 0; dir.entryList({prefix + "*"}, QDir::Files).size() < 2; ++i) {
                if (i >= 300)
                    return 6;
                QThread::msleep(10);
                dir.refresh();
            }
            std::cout << (speech ? R"({"v":1,"ok":true,"data":{"text":"edit this"}})"
                                 : R"({"v":1,"ok":true,"data":{"text":"cleaned"}})");
            return 0;
        }
        if (req["op"] == "transcribe" && data["format"] == "wav" &&
            QByteArray::fromBase64(data["audio"].toString().toLatin1()) == example().audio)
            std::cout << R"({"v":1,"ok":true,"data":{"text":"from bridge","usage":{"input_tokens":21,"output_tokens":5}}})";
        else if (req["op"] == "text" && !data["instructions"].toString().isEmpty() &&
                 data["input"] == "edit this")
            std::cout << R"({"v":1,"ok":true,"data":{"text":"cleaned","usage":{"prompt_tokens":80,"completion_tokens":2}}})";
        else if (data["input"] == "deny")
            std::cout << R"({"v":1,"ok":false,"code":"access_denied","why":"secret"})";
        else
            std::cout << "broken";
        return 0;
    }
    ProviderTest suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "provider_test.moc"
