#pragma once
#include <QAudioFormat>
#include <QFileInfo>
#include <QString>
#include <functional>

namespace kol {
// Probe RIFF chunk headers only. Even a large preview should never read the
// audio payload or create a destination file.
struct WaveSource {
    QAudioFormat format;
    int bits = 0;
    qint64 offset = 0, size = 0, pcmBytes = 0;
    bool canonical = false;
    bool valid() const { return pcmBytes > 0; }
};
WaveSource inspectWave(const QFileInfo& input);
bool convertWave(const QString& file, const WaveSource& info, const QString& out,
                 const std::function<bool()>& cancelled = {});
} // namespace kol
