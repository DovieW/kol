#include "network_proxy.h"
#include <QHostAddress>
#include <QJsonArray>
#include <QNetworkProxyFactory>
#include <QRegularExpression>
#include <QUrl>

namespace kol {
namespace {
QStringList exceptions(const QString& bypass) {
    static const QRegularExpression split("[,\\s]+");
    return bypass.toLower().split(split, Qt::SkipEmptyParts);
}

bool bypasses(QString host, const QStringList& entries) {
    if (host.endsWith('.'))
        host.chop(1);
    const QHostAddress address(host);
    for (auto entry : entries) {
        if (entry == "*")
            return true;
        if (!address.isNull()) {
            if (entry.contains('/') ? address.isInSubnet(QHostAddress::parseSubnet(entry))
                                    : address == QHostAddress(entry))
                return true;
            continue;
        }
        if (entry.startsWith("*."))
            entry.remove(0, 2);
        else if (entry.startsWith('.'))
            entry.remove(0, 1);
        if (host.compare(entry, Qt::CaseInsensitive) == 0 ||
            host.endsWith("." + entry, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

class ManualProxy final : public QNetworkProxyFactory {
  public:
    explicit ManualProxy(const QJsonObject& config) : bypass_(exceptions(config["bypass"].toString())) {
        const QUrl url(config["url"].toString());
        const bool http = url.scheme() == "http";
        proxy_ = QNetworkProxy(http ? QNetworkProxy::HttpProxy : QNetworkProxy::Socks5Proxy, url.host(),
                               quint16(url.port(http ? 80 : 1080)));
    }
    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override {
        if (query.queryType() == QNetworkProxyQuery::TcpServer ||
            query.queryType() == QNetworkProxyQuery::UdpSocket || bypasses(query.peerHostName(), bypass_))
            return {QNetworkProxy(QNetworkProxy::NoProxy)};
        return {proxy_};
    }

  private:
    QNetworkProxy proxy_;
    const QStringList bypass_;
};
} // namespace

QString validateNetworkProxy(const QJsonObject& config) {
    const auto mode = config["mode"].toString();
    if (config.isEmpty() || (config.size() == 1 && (mode == "direct" || mode == "system")))
        return {};
    const auto url = QUrl(config["url"].toString(), QUrl::StrictMode);
    const auto bypass = config["bypass"].toString();
    if (config.size() != 3 || mode != "manual" || !config["bypass"].isString() || bypass.size() > 4096 ||
        !url.isValid() || (url.scheme() != "http" && url.scheme() != "socks5") || url.host().isEmpty() ||
        url.authority().contains('@') || url.port() == 0 || (url.path() != "" && url.path() != "/") ||
        url.hasQuery() || url.hasFragment())
        return "Use an HTTP or SOCKS5 proxy URL without credentials, path, query or fragment.";
    for (const auto& entry : exceptions(bypass)) {
        if (entry == "*")
            continue;
        if (entry.contains('/')) {
            if (!QHostAddress::parseSubnet(entry).first.isNull())
                continue;
        } else if (!QHostAddress(entry).isNull())
            continue;
        else {
            const auto host = entry.sliced(entry.startsWith("*.") ? 2 : entry.startsWith('.') ? 1 : 0);
            if (!host.contains('*') && !QUrl::toAce(host).isEmpty())
                continue;
        }
        return "Use hostnames, IP addresses or CIDR ranges for proxy exclusions.";
    }
    return {};
}

QString importNetworkProxy(const QJsonObject& source, QJsonObject& config, bool& skippedTrust) {
    skippedTrust = source["danger_accept_invalid_certs"].toBool() ||
                   !source["trusted_ca_certificates"].toArray().isEmpty();
    const auto mode = source["mode"].toString("system");
    if (mode == "manual") {
        const auto manual = source["manual"].toObject();
        if (!manual["username"].toString().isEmpty() || !manual["password"].toString().isEmpty())
            return "Kolboo uses proxy credentials. Configure the system proxy and choose 'system' in "
                   "setup.";
        config = {{"mode", "manual"},
                  {"url", manual["proxy_url"].toString().trimmed()},
                  {"bypass", manual["no_proxy"].toString("localhost,127.0.0.1")}};
    } else if (mode == "no_proxy" || mode == "system")
        config = {{"mode", mode == "no_proxy" ? "direct" : "system"}};
    else
        return "Unknown Kolboo network proxy mode. Choose a proxy explicitly.";
    return validateNetworkProxy(config);
}

void configureNetworkProxy(const QJsonObject& config) {
    // Leave the native Qt default untouched on machines without a proxy setting.
    const auto mode = config["mode"].toString();
    if (mode == "system")
        QNetworkProxyFactory::setUseSystemConfiguration(true);
    else if (mode == "direct")
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    else if (mode == "manual")
        QNetworkProxyFactory::setApplicationProxyFactory(new ManualProxy(config));
}
} // namespace kol
