#pragma once
#include "platform/screen_grab.h"
#include "providers/provider.h"
#include <QPointer>
#include <QWindow>

namespace kol {
QRect selectedPixels(QRectF selection, QSize viewport, QSize pixels);
QByteArray encodeScreen(QImage image);

// A single selector owns input. Only encoded, cropped images reach the queue;
// no platform handles or screenshot bytes are part of a persisted request.
class ScreenContext final : public QObject {
    Q_OBJECT
  public:
    using Grab = std::function<void(QObject*, QScreen*, const QByteArray&, GrabResult)>;
    explicit ScreenContext(Grab grab = grabScreen);
    ~ScreenContext() override;
    void prepare(const QString& id, const QJsonObject& prefs, const QByteArray& window,
                 std::function<bool()> stillCurrent = {});
    void stopped(const QString& id);
    void retry(const QString& id);
    void cancel(const QString& id);
    bool selecting() const { return selecting_; }
    QString selectionId() const { return selecting_ ? active_ : QString{}; }
    std::function<bool()> inserting;
  signals:
    void captured(QString id, QByteArray bytes, QString error);
    void omitted(QString id);
    void selectingChanged(bool active);
    void hidePill(bool hidden, QScreen* display = nullptr);

  private:
    struct Plan {
        QString mode;
        QPointer<QScreen> display;
        QByteArray window;
        Submission submission;
        std::function<bool()> stillCurrent;
        quint64 generation;
        bool locating = false;
    };
    void startNext();
    void acquire();
    void encode(QImage image);
    void finish(QByteArray bytes = {}, const QString& error = {}, bool omit = false);
    void release();
    QHash<QString, Plan> plans_;
    QStringList pending_;
    QString active_;
    Grab grab_;
    QObject* operation_ = nullptr;
    QPointer<QWindow> picker_;
    quint64 selectionEpoch_ = 0;
    quint64 planGeneration_ = 0;
    bool selecting_ = false;
    bool hidden_ = false;
};
} // namespace kol
