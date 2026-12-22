#pragma once
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>
#include <functional>

namespace kol {
class DesktopInput : public QObject {
    Q_OBJECT
  public:
    virtual void mark() = 0;
    virtual QString application() const { return {}; }
    virtual QStringList applicationIds() const { return {application()}; }
    virtual QByteArray windowId() const { return {}; }
    virtual std::function<bool()> focusCheck() const {
        return [this] { return sameTarget(); };
    }
    virtual bool sameTarget() const = 0;
    virtual void paste(const QString& text, bool verify) = 0;
    virtual bool pasteFocused(const QString&) { return false; }
    virtual bool enter() = 0;
    virtual void cancel() = 0;
    virtual bool simplePaste(const QString&, bool, bool) { return false; }
    virtual void simpleMode(bool) {}
    virtual void grant() {}
    virtual void enable(bool, bool) {}
    virtual void revoke() {}
    virtual QJsonObject status() const = 0;
  signals:
    void pasted(bool accepted, const QString& warning);
    void changed();
};
std::unique_ptr<DesktopInput> platformInput();
class Insertion final : public QObject {
    Q_OBJECT
  public:
    explicit Insertion(std::unique_ptr<DesktopInput> input = platformInput());
    void mark();
    QString application() const { return input_->application(); }
    QStringList applicationIds() const { return input_->applicationIds(); }
    QByteArray windowId() const { return input_->windowId(); }
    std::function<bool()> focusCheck() const { return input_->focusCheck(); }
    bool busy() const { return token_ != 0; }
    bool retryEnter();
    std::function<bool()> contextValid;
    void mode(const QString& value, bool protectFocus = false) {
        protectFocus_ = protectFocus;
        pasteMode = value;
        input_->simpleMode(value == "simple");
    }
    QString pasteMode;
    void paste(quint64 token, const QString& text, bool send, bool automaticEnter = false);
    void cancel();
    void grant() { input_->grant(); }
    void enable(bool active, bool revoked = false);
    void revoke();
    QJsonObject status() const { return input_->status(); }
  signals:
    void finished(quint64 token, const QString& warning, bool enterOnly = false);
    void changed();

  private:
    std::unique_ptr<DesktopInput> input_;
    quint64 token_ = 0;
    bool send_ = false;
    bool protectFocus_ = false;
    bool checkTarget_ = true;
    bool revoked_ = false;
};
} // namespace kol
