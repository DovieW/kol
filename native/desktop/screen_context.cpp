#include "screen_context.h"
#include "core/settings.h"
#include "providers/mods.h"
#include <QBuffer>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRasterWindow>
#include <QTimer>
#include <QtConcurrentRun>
#ifdef KOL_LAYERS
#include <LayerShellQt/Window>
#endif

namespace kol {
QRect selectedPixels(QRectF selection, QSize viewport, QSize pixels) {
    if (viewport.isEmpty() || pixels.isEmpty())
        return {};
    const auto box = selection.normalized().intersected(QRectF(QPointF(), viewport));
    if (box.width() < 3 || box.height() < 3)
        return {};
    const auto sx = double(pixels.width()) / viewport.width();
    const auto sy = double(pixels.height()) / viewport.height();
    // Round inward. With fractional scaling an outward rounding can include
    // pixels that the user deliberately left outside the selection.
    const int x = qCeil(box.left() * sx), y = qCeil(box.top() * sy);
    return QRect(x, y, qFloor(box.right() * sx) - x, qFloor(box.bottom() * sy) - y)
        .intersected(QRect(QPoint(), pixels));
}
QByteArray encodeScreen(QImage image) {
    if (image.isNull())
        return {};
    image.setDevicePixelRatio(1);
    if (image.width() > 1920 || image.height() > 1920)
        image = image.scaled(1920, 1920, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QImage flat(image.size(), QImage::Format_RGB32);
    if (flat.isNull())
        return {};
    flat.fill(Qt::black);
    QPainter(&flat).drawImage(0, 0, image);
    for (const auto* format : {"PNG", "JPEG"}) {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        if (buffer.open(QIODevice::WriteOnly) && flat.save(&buffer, format, *format == 'P' ? 75 : 85) &&
            bytes.size() <= 4 * 1024 * 1024)
            return bytes;
    }
    return {};
}
namespace {
class AreaPicker final : public QRasterWindow {
    QImage frame_;
    QPointF start_, end_;
    bool dragging_ = false, hovering_ = false, dismissing_ = false;
    std::function<void(QImage)> done_;
    QRectF skip() const { return QRectF(width() / 2. - 178, 22, 356, 40); }
    void complete(QImage image = {}) {
        if (!done_)
            return;
        frame_ = {};
        auto cb = std::exchange(done_, {});
        cb(image);
    }

  public:
    AreaPicker(QScreen* target, QImage frame, std::function<void(QImage)> done)
        : frame_(std::move(frame)), done_(std::move(done)) {
        setObjectName("kolSelectArea");
        setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setScreen(target);
        setGeometry(target->geometry());
        setCursor(Qt::CrossCursor);
#ifdef KOL_LAYERS
        if (QGuiApplication::platformName().startsWith("wayland")) {
            using Layer = LayerShellQt::Window;
            auto* layer = Layer::get(this);
            layer->setScope("kol-select-area");
            layer->setLayer(Layer::LayerTop);
            layer->setExclusiveZone(-1);
            layer->setKeyboardInteractivity(Layer::KeyboardInteractivityExclusive);
            layer->setAnchors(
                {Layer::AnchorLeft, Layer::AnchorRight, Layer::AnchorBottom, Layer::AnchorTop});
            layer->setDesiredSize(target->size());
        }
#endif
    }

  protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const QRectF bounds(QPointF(), size());
        p.drawImage(bounds, frame_, QRectF(frame_.rect()));
        const QRectF box = QRectF(start_, end_).normalized().intersected(bounds);
        p.save();
        if (dragging_)
            p.setClipRegion(QRegion(bounds.toRect()).subtracted(QRegion(box.toRect())));
        p.fillRect(bounds, QColor(0, 5, 10, 147));
        p.restore();
        p.setRenderHint(QPainter::Antialiasing);
        if (dragging_) {
            p.setPen(QPen(QColor("#59d992"), 2));
            p.drawRect(box);
        } else {
            p.setBrush(QColor(hovering_ ? "#283540" : "#161b22"));
            p.setPen(QColor("#526170"));
            p.drawRoundedRect(skip(), 20, 20);
            p.setPen(Qt::white);
            p.drawText(skip(), Qt::AlignCenter,
                       hovering_ ? "Continue without screenshot"
                                 : "Drag to select  ·  Esc to skip screenshot");
        }
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::RightButton)
            return complete();
        if (e->button() != Qt::LeftButton)
            return;
        dismissing_ = skip().contains(e->position());
        if (!dismissing_) {
            dragging_ = true;
            start_ = end_ = e->position();
        }
        update();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (dragging_) {
            end_ = e->position();
            update();
        } else if (hovering_ != skip().contains(e->position())) {
            hovering_ = !hovering_;
            setCursor(hovering_ ? Qt::PointingHandCursor : Qt::CrossCursor);
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton)
            return;
        if (dismissing_ && skip().contains(e->position()))
            return complete();
        dismissing_ = false;
        if (!dragging_)
            return;
        dragging_ = false;
        auto crop = selectedPixels(QRectF(start_, e->position()), size(), frame_.size());
        // QImage::copy(null) returns the entire image!
        if (crop.isEmpty())
            return update();
        complete(frame_.copy(crop));
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape)
            complete();
        else
            QRasterWindow::keyPressEvent(e);
    }
    void closeEvent(QCloseEvent* e) override {
        e->accept();
        complete();
    }
};
} // namespace
ScreenContext::ScreenContext(Grab grab) : grab_(std::move(grab)) {
}
ScreenContext::~ScreenContext() {
    delete picker_.data();
    delete operation_;
}
void ScreenContext::prepare(const QString& id, const QJsonObject& prefs, const QByteArray& window,
                            std::function<bool()> stillCurrent) {
    const QString mode = prefs["screenMode"].toString();
    if (id.isEmpty() || plans_.contains(id) || !prefs["screenEnabled"].toBool() ||
        !prefs["featureCleanup"].toBool() || !prefs["cleanup"].toBool() ||
        !QStringList{"window", "display", "areaDuring", "areaAfter"}.contains(mode))
        return;
    plans_.insert(id, {mode,
                       {},
                       mode == "window" ? window : QByteArray{},
                       {true, requestSnapshot(prefs), {}, {}},
                       std::move(stillCurrent),
                       ++planGeneration_});
    if (mode != "areaAfter")
        retry(id);
}
void ScreenContext::stopped(const QString& id) {
    if (plans_.value(id).mode == "areaAfter")
        retry(id);
}
void ScreenContext::retry(const QString& id) {
    if (!plans_.contains(id) || pending_.contains(id) || active_ == id)
        return;
    pending_.append(id);
    auto& plan = plans_[id];
    if (plan.mode == "window") {
        plan.display = QGuiApplication::primaryScreen();
        return startNext();
    }
    // Pin the output at the trigger (at stop for areaAfter). Provider discovery
    // or another selector can take time, during which the pointer may move.
    plan.locating = true;
    activeDisplay(this, [this, id, generation = plan.generation](QScreen* display) {
        auto it = plans_.find(id);
        if (it == plans_.end() || it->generation != generation)
            return;
        it->display = display;
        it->locating = false;
        startNext();
    });
}
void ScreenContext::cancel(const QString& id) {
    plans_.remove(id);
    if (pending_.removeAll(id))
        startNext();
    if (!active_.isEmpty() && active_ == id)
        release();
}
void ScreenContext::startNext() {
    if (!active_.isEmpty() || pending_.isEmpty() || plans_.value(pending_.first()).locating)
        return;
    active_ = pending_.takeFirst();
    operation_ = new QObject(this);
    const auto plan = plans_.value(active_);
    if (!plan.display)
        return finish({}, "Active display unavailable");
    const auto check = [this, op = QPointer(operation_), plan](const QJsonObject& status) {
        if (!op || operation_ != op)
            return;
        if (!plan.submission.supportsImage(status))
            return finish({}, "Select an image-capable cleanup model");
        if (plan.mode == "window" && plan.window.isEmpty())
            return finish({}, "Active window unavailable");
        if (plan.mode.startsWith("area")) {
            ++selectionEpoch_;
            selecting_ = true;
            emit selectingChanged(true);
        }
        acquire();
    };
    if (plan.submission.source() != "mods")
        return check({});
    auto* probe = new ModsRequest(operation_);
    probe->start({{"op", "status"}}, [check](ModsResult result) { check(result.data); });
}
void ScreenContext::acquire() {
    auto* op = operation_;
    if (selecting_ && inserting && inserting()) {
        QTimer::singleShot(40, op, [this, op] {
            if (op == operation_)
                acquire();
        });
        return;
    }
    if (selecting_) {
        hidden_ = true;
        emit hidePill(true);
    }
    // Let the compositor remove Kol before taking the frozen selection frame.
    QTimer::singleShot(selecting_ ? 70 : 0, op, [this, op] {
        if (operation_ != op)
            return;
        const auto plan = plans_.value(active_);
        if (!plan.display)
            return finish({}, "Display disconnected");
        if (plan.stillCurrent && !plan.stillCurrent())
            return finish({}, {}, true);
        auto* timeout = new QTimer(op);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, op, [this, op] {
            if (operation_ == op)
                finish({}, "Screenshot timed out");
        });
        timeout->start(9000);
        grab_(op, plan.display, plan.window,
              [this, op = QPointer(op), timeout, display = plan.display,
               current = plan.stillCurrent](QImage image, QString error) {
                  if (!op || operation_ != op || !timeout->isActive())
                      return;
                  timeout->stop(); // Selecting the crop is not subject to a capture timeout.
                  if (current && !current())
                      return finish({}, {}, true);
                  if (!error.isEmpty() || image.isNull() || !display)
                      return finish({}, error.isEmpty() ? QString("Screenshot unavailable") : error);
                  if (!selecting_)
                      return encode(std::move(image));
                  picker_ = new AreaPicker(display, std::move(image), [this, op](QImage selected) {
                      if (op != operation_)
                          return;
                      if (selected.isNull())
                          return finish({}, {}, true);
                      picker_->hide();
                      picker_->deleteLater();
                      picker_.clear();
                      encode(std::move(selected));
                  });
                  connect(display, &QObject::destroyed, op, [this, op] {
                      if (operation_ == op)
                          finish({}, "Display disconnected");
                  });
                  picker_->showFullScreen();
                  if (!QGuiApplication::platformName().startsWith("wayland"))
                      picker_->requestActivate();
                  hidden_ = false;
                  emit hidePill(false, display);
              });
    });
}
void ScreenContext::encode(QImage image) {
    auto* op = operation_;
    auto* watcher = new QFutureWatcher<QByteArray>(op);
    connect(watcher, &QFutureWatcher<QByteArray>::finished, op, [this, op, watcher] {
        if (op != operation_)
            return;
        const auto bytes = watcher->result();
        finish(bytes, bytes.isEmpty() ? "Screenshot encoding failed" : QString{});
    });
    watcher->setFuture(QtConcurrent::run(encodeScreen, std::move(image)));
}
void ScreenContext::finish(QByteArray bytes, const QString& error, bool omit) {
    const auto id = active_;
    release();
    if (omit)
        emit omitted(id);
    else
        emit captured(id, bytes, error);
}
void ScreenContext::release() {
    active_.clear();
    std::exchange(operation_, nullptr)->deleteLater();
    if (picker_) {
        picker_->hide();
        picker_->deleteLater();
        picker_.clear();
    }
    if (std::exchange(hidden_, false))
        emit hidePill(false);
    if (std::exchange(selecting_, false)) {
        // Give focus back to the application before lifting the delivery barrier.
        QTimer::singleShot(100, this, [this, epoch = selectionEpoch_] {
            if (selectionEpoch_ == epoch && !selecting_)
                emit selectingChanged(false);
        });
    }
    QTimer::singleShot(0, this, &ScreenContext::startNext);
}
} // namespace kol
