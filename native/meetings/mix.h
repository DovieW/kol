#pragma once
#include "audio/wave.h"
#include <QMutex>
#include <atomic>

namespace kol {
// One clock, one file. The microphone drives the timeline, while the loopback
// producer fills a bounded reservoir in the same 16 kHz mono format.
class MeetingMix final {
  public:
    explicit MeetingMix(bool realtime = false) : realtime_(realtime) {}
    static constexpr int capacity = BytesPerSecond / 3 / 2 * 2;
    void push(QByteArrayView samples);
    void muteMic(bool value) { micMuted_.store(value); }
    void muteComputer(bool value);
    bool micMuted() const { return micMuted_.load(); }
    bool computerMuted() const { return computerMuted_.load(); }
    int micLevel() const { return micPeak_.load(); }
    int computerLevel() const { return computerPeak_.load(); }
    // Called only on the capture thread. A positive result requests a
    // checkpoint at the end of this block. Silence still advances the clock.
    bool mix(QByteArray& mic);
    bool hasSpeech() const { return audible_; }
    void resetSpan() {
        span_ = quiet_ = 0;
        audible_ = false;
    }

  private:
    QMutex mutex_;
    QByteArray samples_;
    std::atomic_bool micMuted_{false}, computerMuted_{false};
    std::atomic_int micPeak_{0}, computerPeak_{0};
    int span_ = 0, quiet_ = 0;
    bool audible_ = false, realtime_ = false;
};
} // namespace kol
