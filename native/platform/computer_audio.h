#pragma once
#include "meetings/mix.h"
#include <QObject>
#include <memory>

namespace kol {
// Created only after a user starts a meeting with computer audio selected.
// Destroying it ends loopback capture. No desktop pixels are requested.
class ComputerAudio : public QObject {
    Q_OBJECT
  public:
    static std::unique_ptr<ComputerAudio> create(std::shared_ptr<MeetingMix> mix);
    virtual void start() = 0;
  signals:
    void ready();
    void failed(QString message);

  protected:
    explicit ComputerAudio(std::shared_ptr<MeetingMix> mix) : mix_(std::move(mix)) {}
    std::shared_ptr<MeetingMix> mix_;
};
} // namespace kol
