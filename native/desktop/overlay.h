#pragma once
#include "overlay_design.h"
#include "core/dictation.h"
#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QRasterWindow>
#include <QTimer>

namespace kol {
// Blend already-rendered pixels without fading the shared background twice.
void blendOverlayFrames(QImage& current, const QImage& previous, qreal progress);
class Overlay final : public QRasterWindow {
    Q_OBJECT
  public:
    Overlay();
    void showEnterReset();
    void configure(const QJsonObject& preferences);
    void setEnter(bool enabled, bool available) {
        enterEnabled_ = enabled;
        enterAvailable_ = available;
        if (isVisible()) update();
    }
    void state(Dictation::State status);
    void queue(const QJsonArray& jobs, Dictation::State current, const QString& selecting = {});
    void suppress(bool hidden, QScreen* display = nullptr);
    bool showCapacity();
    void enterRetryHint(const QString& hint) {
        retryHint_ = hint;
        update();
    }
    bool problem(const QString& message, const QString& id);
    void preview(const QString& text);
    void levels(const Levels& sample);
    void example(QJsonObject preferences, const QString& stage, const QJsonArray& peaks);
    void closeExample();
    void paint(QPainter& painter) const;
    const QImage& lastFrame() const { return frame_; }
#ifdef Q_OS_WIN
    QJsonObject displayMetrics() const;
#endif
  signals:
    void review(QString id);
    void stop();
    void toggleEnter();
    void cancel();
    void resolve(QString id, QString action);

  protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool event(QEvent* event) override;

  private:
    void position();
    QSize desiredSize() const;
    QTimer displayLayout_;
    QMetaObject::Connection workAreaChanged_;
    void layoutQueue();
    void paintQueue(QPainter& p) const;
    QPointF bodyOffset() const;
    int stackHeight() const;
    QStringList stacked_;
    QString retryHint_;
    int waitingCount_ = 0;
    bool missingKey_ = false;
    QString activeId_, blockedId_, issue_, providerProblem_, imageId_;
    bool imageAction_ = false, attached_ = false, lateImage_ = false;
    bool suppressed_ = false;
    void animation();
    void finishExit();
    void pointer(QPointF point);
    void clearHover();
    int button(QPointF point) const;
    bool recording() const;
    void activateDesign(bool loading);
    OverlayDesign design_, alternate_;
    bool loading_ = false;
    bool demo_ = false;
    bool enterEnabled_ = false, enterAvailable_ = false;
    QJsonArray peaks_;
    QString detail_;
    int smoothness_ = 35;
    Dictation::State status_ = Dictation::State::Idle;
    QString text_;
    OverlayCaption caption_;
    qreal scrollBack_ = 0;
    void setWords(const QString& text);
    bool timer_ = false, meter_ = true;
    bool audioDriven_ = false, resting_ = false;
    bool waitForPointerExit_ = false;
    bool overPill(QPointF point) const;
    bool hoverControls_ = true, inside_ = false;
    QTimer enterReset_;
    int hintOffset() const;
    QTimer pointerFallback_, startupDelay_;
    QImage frame_, previousFrame_;
    QElapsedTimer transition_;
    void endTransition();
    mutable OverlayBackdrop backdrop_;
    QElapsedTimer exit_;
    bool animateExit_ = false;
    QTimer dismiss_;
    bool previewEnabled_ = false;
    IndicatorMotion motion_;
    qint64 lastFrame_ = 0;
    Levels sample_;
    QTimer problemTimeout_, capacityTimeout_;
    QString problem_, reviewId_;
    QTimer tick_;
    QElapsedTimer clock_;
    int hover_ = 0, pressed_ = 0;
};
QIcon appIcon();
} // namespace kol
