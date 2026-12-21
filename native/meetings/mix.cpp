#include "mix.h"
#include <QtEndian>
#include <algorithm>
#include <cmath>

namespace kol {
void MeetingMix::push(QByteArrayView samples) {
    if (samples.isEmpty() || samples.size() % 2 || computerMuted_)
        return;
    QMutexLocker lock(&mutex_);
    if (computerMuted_)
        return;
    if (samples.size() >= capacity) {
        samples = samples.last(capacity);
        samples_.clear();
    } else if (samples_.size() + samples.size() > capacity)
        samples_.remove(0, samples_.size() + samples.size() - capacity);
    samples_.append(samples.data(), samples.size());
}
void MeetingMix::muteComputer(bool value) {
    QMutexLocker lock(&mutex_);
    computerMuted_ = value;
    samples_.clear();
    computerPeak_ = 0;
}
bool MeetingMix::mix(QByteArray& mic) {
    if (mic.isEmpty() || mic.size() % 2)
        return false;
    const bool muted = micMuted_;
    QByteArray computer;
    {
        QMutexLocker lock(&mutex_);
        const auto n = qMin(mic.size(), samples_.size());
        if (n > 0) {
            computer = samples_.first(n);
            samples_.remove(0, n);
        }
    }
    int peak = 0, other = 0;
    auto* out = mic.data();
    for (qsizetype i = 0; i < mic.size(); i += 2) {
        const int a = muted ? 0 : qFromLittleEndian<qint16>(out + i);
        const int b = i < computer.size() ? qFromLittleEndian<qint16>(computer.constData() + i) : 0;
        peak = qMax(peak, std::abs(a));
        other = qMax(other, std::abs(b));
        if (muted || b)
            qToLittleEndian(qint16(std::clamp(a + b, -32768, 32767)), out + i);
    }
    micPeak_ = peak;
    computerPeak_ = other;
    const auto level = qMax(peak, other);
    // Prefer a pause between phrases. Only skip effectively silent spans.
    audible_ |= level >= 16;
    span_ += int(mic.size());
    quiet_ = level < 300 ? quiet_ + int(mic.size()) : 0;
    const auto min = (realtime_ ? 2 : 5) * BytesPerSecond;
    const auto max = (realtime_ ? 6 : 10) * BytesPerSecond;
    return (span_ >= min && quiet_ >= BytesPerSecond * 3 / 10) || span_ >= max;
}
} // namespace kol
