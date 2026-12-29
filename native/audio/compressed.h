#pragma once
#include <QByteArray>
#include <QString>
#include <functional>

class QObject;
namespace kol {
QString opusPath(const QString& wav);
QString savedAudioPath(const QString& wav);
qint64 opusBytes(const QString& path);
QByteArray opusPcm(const QString& path, qint64 offset, qint64 count);
// Only run after the capture writer closes. The resident thread publishes the
// result so a concurrent privacy purge can never resurrect deleted audio.
void compressRecording(QObject* owner, const QString& wav, std::function<void()> changed = {});
}
