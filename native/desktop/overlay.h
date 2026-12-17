#pragma once
#include "audio/wave.h"
#include "core/dictation.h"
#include <QElapsedTimer>
#include <QRasterWindow>
#include <QTimer>

namespace kol {
struct WaveEnvelope {
    float level = 0, amplitude = 0;
    void advance(const Levels& sample, qint64 elapsed);
};
class Overlay final : public QRasterWindow {
    Q_OBJECT
  public:
    Overlay();
    void configure(const QJsonObject& preferences);
    void state(Dictation::State status);
    bool problem(const QString& message, const QString& id, bool saved);
    void preview(const QString& text);
    void levels(const Levels& sample);
    void paint(QPainter& painter) const;
  signals:
    void review(QString id);
    void stop();
    void cancel();

  protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;

  private:
    void position();
    void animation();
    void pointer(QPointF point);
    int button(QPointF point) const;
    bool recording() const;
    QString loadingStyle_;
    int radius_ = 25, sensitivity_ = 100;
    Dictation::State status_ = Dictation::State::Idle;
    QString text_;
    QString style_;
    bool timer_ = false, meter_ = true;
    bool hoverControls_ = true, inside_ = false;
    bool statusWords_ = false;
    bool previewEnabled_ = false;
    QString recordingColor_, loadingColor_;
    WaveEnvelope envelope_;
    qint64 lastFrame_ = 0;
    bool reduced_ = false;
    QString placement_ = "bottom";
    qreal scale_ = 1;
    Levels sample_, waveform_;
    QTimer problemTimeout_;
    QString problem_, reviewId_;
    bool saved_ = false;
    QTimer tick_;
    QElapsedTimer clock_;
    int hover_ = 0, pressed_ = 0;
};
void smoothWaveform(Levels& display, const Levels& input, qint64 elapsed);
void drawIndicator(QPainter&, const QString&, QRectF, qint64, const Levels*, const QString& palette,
                   int sensitivity = 100);
void drawControls(QPainter&, bool recording, int hover, int pressed);
QIcon appIcon();
} // namespace kol
