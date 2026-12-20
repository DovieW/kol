#pragma once
#include <QImage>
#include <QObject>
#include <QScreen>
#include <functional>

namespace kol {
// Ask only on a deliberate opt-in, never during a recording or retry.
bool requestScreenAccess();
using DisplayResult = std::function<void(QScreen*)>;
void activeDisplay(QObject* owner, DisplayResult done);
// A window capture must never fall back to pixels from the surrounding display.
// The operation is cancelled when its owner is destroyed.
using GrabResult = std::function<void(QImage, QString)>;
void grabScreen(QObject* owner, QScreen* display, const QByteArray& window, GrabResult done);
#ifdef Q_OS_LINUX
void activeKWinDisplay(QObject* owner, DisplayResult done);
void grabKWin(QObject*, QScreen*, const QByteArray&, GrabResult);
QImage decodeKWinFrame(const QVariantMap& info, const QByteArray& data);
#endif
} // namespace kol
