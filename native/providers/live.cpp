#include "live.h"
#include "audio/wave.h"
#include "mods.h"
#include "wallet.h"
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QtConcurrentRun>
#include <QtEndian>
#include <utility>

namespace kol {
Live::Live(QObject* parent) : QObject(parent) {
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, [this] { finish(); });
    socket_.setMaxAllowedIncomingMessageSize(4 * 1024 * 1024);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    connect(&socket_, &QWebSocket::authenticationRequired, this, [this] { accessDenied_ = true; });
#endif
    connect(&socket_, &QWebSocket::disconnected, this, [this] { finish(); });
    connect(&socket_, &QWebSocket::errorOccurred, this, [this] { finish(); });
    connect(&socket_, &QWebSocket::textMessageReceived, this, &Live::eventData);
    connect(&socket_, &QWebSocket::connected, this, [this] {
        emit milestone("liveConnected");
        QJsonObject transcription{{"model", request_["model"]}};
        if (request_["model"] == "gpt-live-transcribe") {
            if (request_["language"] != "auto")
                transcription["languages"] = QJsonArray{request_["language"]};
            if (!request_["hint"].toString().isEmpty())
                transcription["prompt"] = request_["hint"];
        }
        QJsonObject input{{"format", QJsonObject{{"type", "audio/pcm"}, {"rate", 24000}}},
                          {"turn_detection", QJsonValue::Null},
                          {"transcription", transcription}};
        QJsonObject session{{"type", "transcription"}, {"audio", QJsonObject{{"input", input}}}};
        send({{"type", "session.update"}, {"session", session}});
    });
}
void Live::start(QJsonObject request, QString file) {
    request_ = request;
    audio_.setFileName(file);
    timer_.start(20000);
    const auto provider = request["provider"].toString();
    if (provider.startsWith("mods:") || request[provider + "Source"] == "mods") {
        auto* mods = new ModsRequest(this);
        mods->start({{"op", "transcribe"},
                     {"provider", provider},
                     {"model", request["model"]},
                     {"data", QJsonObject{}}},
                    [this](ModsResult r) {
                        if (!r.error.isEmpty())
                            finish({}, r.error, unconfirmed(r.failure));
                        else
                            open(r.data["session"].toString().toUtf8());
                    });
        return;
    }
    auto* watcher = new QFutureWatcher<Credential>(this);
    connect(watcher, &QFutureWatcher<Credential>::finished, this,
            [this, watcher] { open(watcher->result().key); });
    watcher->setFuture(QtConcurrent::run([] { return readCredential("openai"); }));
}
void Live::startStream(QJsonObject request) {
    stream_ = true;
    start(std::move(request), {});
}
void Live::range(const QString& path, qint64 start, qint64 end, bool commit) {
    if (closed_)
        return;
    if (!stream_ || sent_ || total_ >= 0 || path.isEmpty() || start < 0 || end <= start || start % 2 ||
        end % 2 || end - start > 12 * BytesPerSecond ||
        (!audio_.fileName().isEmpty() &&
         (path != audio_.fileName() || start != offset_ || end < available_)))
        return finish({}, "Unable to read this meeting segment.", false);
    if (audio_.fileName().isEmpty()) {
        audio_.setFileName(path);
        offset_ = start;
    }
    available_ = end;
    pump(commit ? end : -1);
}
void Live::open(QByteArray key) {
    if (closed_)
        return;
    if (key.isEmpty() || key.contains('\r') || key.contains('\n'))
        return finish({}, "Check your OpenAI key or Desktop Mods grant.", false);
    QNetworkRequest req(QUrl("wss://api.openai.com/v1/realtime?intent=transcription"));
    req.setRawHeader("Authorization", "Bearer " + key);
    emit milestone("liveOpen");
    socket_.open(req);
}
void Live::cancel() {
    if (closed_)
        return;
    closed_ = true;
    timer_.stop();
    audio_.close();
    socket_.abort();
    deleteLater();
}
void Live::finish(QString text, QString error, bool retryable) {
    if (closed_)
        return;
    cancel();
    if (accessDenied_)
        emit finished({}, "Check your OpenAI key or Desktop Mods grant.", false);
    else
        emit finished(text, error, retryable && !error.isEmpty());
}
void Live::send(QJsonObject event) {
    if (!closed_ && socket_.sendTextMessage(
                        QString::fromUtf8(QJsonDocument(event).toJson(QJsonDocument::Compact))) <= 0)
        finish();
}
// Two mono 16 kHz samples become three at 24 kHz. Consume whole pairs until stop.
QByteArray Live::pcm24(QByteArrayView pcm) {
    const auto pairs = pcm.size() / 4;
    const bool trailing = pcm.size() % 4 >= 2;
    QByteArray out(6 * pairs + (trailing ? 2 : 0), Qt::Uninitialized);
    auto* destination = out.data();
    for (qsizetype i = 0; i < pairs; ++i) {
        const auto* source = pcm.data() + i * 4;
        const auto a = qFromLittleEndian<qint16>(source);
        const auto b = qFromLittleEndian<qint16>(source + 2);
        qToLittleEndian(a, destination);
        qToLittleEndian(qint16((int(a) + b) / 2), destination + 2);
        qToLittleEndian(b, destination + 4);
        destination += 6;
    }
    if (trailing)
        qToLittleEndian(qFromLittleEndian<qint16>(pcm.data() + 4 * pairs), destination);
    return out;
}
void Live::pump(qint64 finalSize) {
    if (closed_ || sent_)
        return;
    if (finalSize >= 0) {
        total_ = finalSize;
        timer_.start(30000);
    }
    if (!ready_ || (stream_ && audio_.fileName().isEmpty()))
        return;
    // The capture worker's append-only WAV is also the connection backlog.
    if (!audio_.isOpen()) {
        if (!audio_.exists() && total_ < 0)
            return;
        if (!audio_.open(QIODevice::ReadOnly | QIODevice::Unbuffered) ||
            !audio_.seek(WaveHeaderSize + offset_))
            return finish({}, "Cannot open the recording for live transcription.", false);
    }
    const auto limit = stream_ ? available_ : audio_.size() - WaveHeaderSize;
    auto remaining = (total_ < 0 ? limit : total_) - (audio_.pos() - WaveHeaderSize);
    if (total_ < 0)
        remaining -= remaining % 4;
    while (remaining > 0 && !closed_) {
        if (socket_.bytesToWrite() > 2 * 1024 * 1024)
            return finish({}, "Live upload fell behind. Recording saved according to history settings.");
        const auto count = qMin<qint64>(remaining, 6400);
        auto data = audio_.read(count);
        if (data.size() != count)
            return finish({}, "Cannot read the recording for live transcription.", false);
        send({{"type", "input_audio_buffer.append"},
              {"audio", QString::fromLatin1(pcm24(data).toBase64())}});
        remaining -= count;
    }
    if (total_ >= 0 && !closed_) {
        // Pad a very short final turn to the minimum buffer duration.
        if (stream_ && total_ - offset_ < BytesPerSecond / 10) {
            const auto padding = pcm24(QByteArray(BytesPerSecond / 10 - (total_ - offset_), 0));
            send({{"type", "input_audio_buffer.append"},
                  {"audio", QString::fromLatin1(padding.toBase64())}});
            if (closed_)
                return;
        }
        sent_ = true;
        audio_.close();
        emit milestone("liveCommit");
        send({{"type", "input_audio_buffer.commit"}});
    }
}
void Live::eventData(const QString& message) {
    if (closed_)
        return;
    auto obj = QJsonDocument::fromJson(message.toUtf8()).object();
    auto type = obj["type"].toString();
    if (type == "error" || type.isEmpty() || type.endsWith(".failed")) {
        // A network interruption or an expired session can be retried. A bad
        // request needs user action. Never forward a provider's raw message.
        const auto error = obj["error"].toObject();
        const auto code = error["code"].toString();
        if (code == "invalid_api_key" || error["type"] == "authentication_error")
            return finish({}, "Check your OpenAI key or Desktop Mods grant.", false);
        if (code == "insufficient_quota")
            return finish({}, "Live transcription quota exhausted. Check the provider account.", false);
        if (code == "model_not_found" || code == "permission_denied" ||
            (error["type"] == "invalid_request_error" && code != "session_expired"))
            return finish({}, "Live transcription rejected. Check the model and its settings.", false);
        return finish();
    }
    if (type == "session.updated" || type == "transcription_session.updated") {
        if (ready_)
            return;
        ready_ = true;
        if (total_ < 0)
            timer_.stop();
        pump();
        return;
    }
    const auto id = obj["item_id"].toString();
    if (type == "input_audio_buffer.committed") {
        emit milestone("liveAck");
        if (!sent_ || id.isEmpty())
            return finish();
        commit_ = id;
    } else if (type.startsWith("conversation.item.input_audio_transcription.")) {
        if (id.isEmpty() || (!item_.isEmpty() && id != item_))
            return finish();
        item_ = id;
        if (type.endsWith(".delta") && !completed_) {
            partial_ = (partial_ + obj["delta"].toString()).right(600);
            emit preview(partial_);
        } else if (type.endsWith(".completed") && !completed_) {
            if (!sent_)
                return finish();
            completed_ = true;
            if (!stream_)
                usage_ = obj["usage"].toObject();
            final_ = obj["transcript"].toString().trimmed();
        }
    } else
        return;
    if (!commit_.isEmpty() && completed_) {
        if (commit_ != item_ || (!stream_ && final_.isEmpty()))
            return finish();
        if (!stream_)
            return finish(final_, {});
        timer_.stop();
        audio_.setFileName({});
        total_ = -1;
        offset_ = available_ = 0;
        sent_ = completed_ = false;
        commit_.clear();
        item_.clear();
        partial_.clear();
        const auto text = std::exchange(final_, {});
        emit chunkReady(text);
    }
}
} // namespace kol
