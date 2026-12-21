#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <functional>
namespace kol {
QJsonArray parseCatalog(const QByteArray&);
QJsonArray writingModels();
QJsonArray diskModels();
QJsonObject writingModel(QString);
void refreshCatalog(QObject*, const QString&, bool, std::function<void(QString)>);
QString dataRoot();
bool privateDirectory(const QString& path);
QString newId();
bool validId(const QString& id);
QJsonArray dictationModels();
QJsonObject modelInfo(const QString& provider, const QString& model);
bool validModsModel(const QString& model);
QString modsKind(const QString& provider);
bool openAIOptions(const QString& provider, const QString& model, bool managed);
QString customId(const QString& base);
bool validCustomModel(const QString& model);
bool customModelEnabled(const QJsonObject& entry, const QString& task, const QString& model);
QString validateCustomProvider(const QJsonObject& entry);
QJsonObject defaults();
QString defaultPasteMode();
QString validate(const QJsonObject& preferences);
QString applyOverride(QJsonObject& prefs, bool& enter, const QJsonObject& rule);
QString applySiteOverride(QJsonObject& prefs, bool& enter, QJsonObject rule);
QJsonObject requestSnapshot(const QJsonObject& preferences);
QString replaceTerms(const QString& text, const QJsonArray& rules);
QString spellingHint(const QJsonObject& preferences);

class Settings {
  public:
    explicit Settings(const QString& root);
    QString load();
    QString update(const QJsonObject& patch);
    const QJsonObject& values() const { return values_; }

    const QJsonObject& effective() const { return effective_; }

  private:
    QString path_;
    QJsonObject values_, effective_;
};
} // namespace kol
