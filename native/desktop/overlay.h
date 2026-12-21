#pragma once
#include "audio/wave.h"
#include "core/dictation.h"
#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QRasterWindow>
#include <QTimer>

namespace kol {
// One audio snapshot feeds every visual, including the side-by-side previews.
struct IndicatorFrame {
    QVector<float> bars;
    float amplitude = 0;
    float peak = 0;
};
class IndicatorMotion {
  public:
    void advance(const Levels& sample, qint64 elapsedMs, int smoothness);
    const IndicatorFrame& frame() const { return display_; }

  private:
    IndicatorFrame envelope_, display_;
    qint64 bytes_ = 0;
};
class Overlay final : public QRasterWindow {
    Q_OBJECT
  public:
    Overlay();
    void configure(const QJsonObject& preferences);
    void state(Dictation::State status);
    void queue(const QJsonArray& jobs, Dictation::State current, const QString& selecting = {});
    void suppress(bool hidden, QScreen* display = nullptr);
    bool showCapacity();
    bool problem(const QString& message, const QString& id);
    void preview(const QString& text);
    void levels(const Levels& sample);
    void paint(QPainter& painter) const;
  signals:
    void review(QString id);
    void stop();
    void cancel();
    void resolve(QString id, QString action);

  protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;

  private:
    void position();
    void layoutQueue();
    void paintQueue(QPainter& p) const;
    QPointF bodyOffset() const;
    int stackHeight() const;
    QStringList stacked_;
    QString activeId_, blockedId_, issue_, imageId_;
    bool imageAction_ = false, attached_ = false, lateImage_ = false;
    bool suppressed_ = false;
    void animation();
    void finishExit();
    void pointer(QPointF point);
    int button(QPointF point) const;
    bool recording() const;
    QString loadingStyle_;
    int radius_ = 25, sensitivity_ = 100, smoothness_ = 50;
    Dictation::State status_ = Dictation::State::Idle;
    QString text_;
    QString style_;
    bool timer_ = false, meter_ = true;
    bool hoverControls_ = true, inside_ = false;
    bool initialEnter_ = false, waitForExit_ = false;
    QElapsedTimer fade_;
    QImage frame_;
    QElapsedTimer exit_;
    QTimer dismiss_;
    bool statusWords_ = false;
    bool previewEnabled_ = false;
    QString recordingColor_, loadingColor_;
    IndicatorMotion motion_;
    qint64 lastFrame_ = 0;
    bool reduced_ = false;
    QString placement_ = "bottom";
    qreal scale_ = 1;
    Levels sample_;
    QTimer problemTimeout_, capacityTimeout_;
    QString problem_, reviewId_;
    QTimer tick_;
    QElapsedTimer clock_;
    int hover_ = 0, pressed_ = 0;
};
void drawIndicator(QPainter&, const QString&, QRectF, qint64, const IndicatorFrame*,
                   const QString& palette, int sensitivity = 100);
void drawControls(QPainter&, bool recording, int hover, int pressed);
QIcon appIcon();
} // namespace kol
