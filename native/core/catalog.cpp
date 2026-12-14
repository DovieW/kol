#include "settings.h"
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QDateTime>

namespace kol {
namespace {
constexpr int limit = 16 * 1024 * 1024;
QByteArray read(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || !f.size() || f.size() > limit)
        return {};
    return f.read(limit);
}
QJsonArray bundled() {
    static auto data = QJsonDocument::fromJson(read(":/writing.json")).array();
    return data;
}
QString cache() {
    return dataRoot() + "/writing.json";
}
} // namespace
QJsonArray parseCatalog(const QByteArray& bytes) {
    if (bytes.size() > limit)
        return {};
    const auto doc = QJsonDocument::fromJson(bytes);
    auto rows = doc.array();
    const auto models = doc.object()["openai"].toObject()["models"].toObject();
    if (!models.isEmpty()) {
        for (auto it = models.begin(); it != models.end(); ++it) {
            auto m = it.value().toObject();
            if (m["id"] != it.key() || m["status"] == "deprecated")
                continue;
            for (const auto& v : m["reasoning_options"].toArray()) {
                auto o = v.toObject();
                if (o["type"] == "effort")
                    rows.append(QJsonObject{{"id", it.key()}, {"efforts", o["values"]}});
            }
        }
    }
    auto result = bundled();
    int matched = 0;
    for (const auto& row : rows) {
        const auto m = row.toObject();
        const auto id = m["id"].toString();
        static const QRegularExpression family(R"(^gpt-6(?:\.[0-9]{1,2})?-(?:astra|sol|terra|luna)$)");
        if (!family.match(id).hasMatch())
            continue;
        int index = 0;
        while (index < result.size() && result.at(index).toObject()["id"] != id)
            ++index;
        auto entry = index == result.size()
                         ? QJsonObject{{"id", id}, {"label", id}, {"tiers", QJsonArray{"default"}}}
                         : result.at(index).toObject();
        auto efforts = m["efforts"].toArray();
        if (efforts.isEmpty() || efforts.size() > 6)
            return {};
        for (const auto& e : efforts)
            if (!QJsonArray{"none", "low", "medium", "high", "xhigh", "max"}.contains(e))
                return {};
        if (m.contains("tiers")) {
            auto tiers = m["tiers"].toArray();
            if (!tiers.contains("default") || tiers.size() > 4)
                return {};
            for (const auto& t : tiers)
                if (!QJsonArray{"default", "fast", "flex", "ultrafast"}.contains(t) ||
                    (id == "gpt-6.3-astra" && t == "ultrafast"))
                    return {};
            entry["tiers"] = tiers;
        }
        // Never remove an existing option from an in-use preset on refresh.
        const auto previous = entry["efforts"].toArray();
        for (const auto& value : previous)
            if (!efforts.contains(value))
                efforts.append(value);
        entry["efforts"] = efforts;
        if (index == result.size())
            result.append(entry);
        else
            result.replace(index, entry);
        if (++matched > 50)
            return {};
    }
    return matched ? result : QJsonArray{};
}
static QJsonArray& active() {
    static QJsonArray list = diskModels();
    return list;
}
QJsonArray diskModels() {
    auto saved = parseCatalog(read(cache()));
    return saved.isEmpty() ? bundled() : saved;
}
QJsonArray writingModels() {
    return active();
}
QJsonObject writingModel(QString id) {
    for (const auto& m : active())
        if (m.toObject()["id"] == id)
            return m.toObject();
    return {};
}
void refreshCatalog(QObject* owner, const QString& file, bool startup,
                    std::function<void(QString)> done) {
    static bool running = false;
    if (running)
        return done("Catalog update in progress.");
    if (startup && QFileInfo(cache()).lastModified().secsTo(QDateTime::currentDateTime()) < 86400 &&
        QFileInfo::exists(cache()))
        return;
    running = true;
    auto finish = [done](const QByteArray& bytes) {
        running = false;
        auto data = parseCatalog(bytes);
        if (data.isEmpty())
            return done("No valid model data. Kept the existing catalog.");
        for (const auto& prev : active()) {
            int index = 0;
            auto old = prev.toObject();
            while (index < data.size() && data.at(index).toObject()["id"] != old["id"])
                ++index;
            if (index == data.size()) {
                data.append(old);
                continue;
            }
            auto item = data.at(index).toObject();
            for (auto key : {"tiers", "efforts"}) {
                auto values = old[key].toArray();
                for (const auto& v : item[key].toArray())
                    if (!values.contains(v))
                        values.append(v);
                item[key] = values;
            }
            data.replace(index, item);
        }
        if (data.size() > 50)
            return done("Too many rewrite models.");
        QSaveFile out(cache());
        auto json = QJsonDocument(data).toJson();
        if (!out.open(QIODevice::WriteOnly) || out.write(json) != json.size() || !out.commit())
            return done("Could not save the catalog.");
        active() = data;
        done({});
    };
    if (!file.isEmpty())
        return finish(read(file));
    auto net = new QNetworkAccessManager(owner);
    QNetworkRequest req(QUrl("https://models.dev/api.json"));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto reply = net->get(req);
    QTimer::singleShot(15000, reply, &QNetworkReply::abort);
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > limit)
            reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, net, [reply, net, finish] {
        net->deleteLater();
        finish(reply->error() == QNetworkReply::NoError &&
                       reply->attribute(QNetworkRequest::HttpStatusCodeAttribute) == 200
                   ? reply->read(limit + 1)
                   : QByteArray{});
    });
}
} // namespace kol
