#include "computer_audio.h"
#import <CoreMedia/CoreMedia.h>
#include <QPointer>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

// This delegate receives audio samples only, on a serial queue. ScreenCaptureKit
// owns sample memory until the callback returns. Never retain video or audio.
API_AVAILABLE(macos(13.0))
@interface KolAudioOutput : NSObject <SCStreamOutput, SCStreamDelegate> {
    std::shared_ptr<kol::MeetingMix> _mix;
    std::unique_ptr<kol::Normalizer> _normalizer;
    std::atomic_bool _failed;
}
@property(copy) void (^failure)(void);
- (instancetype)initWithMix:(std::shared_ptr<kol::MeetingMix>)mix;
@end

@implementation KolAudioOutput
- (instancetype)initWithMix:(std::shared_ptr<kol::MeetingMix>)mix {
    self = [super init];
    if (self) {
        _mix = std::move(mix);
        _failed = false;
        QAudioFormat format;
        format.setSampleRate(48000);
        format.setChannelCount(1);
        format.setSampleFormat(QAudioFormat::Float);
        _normalizer = std::make_unique<kol::Normalizer>(format);
    }
    return self;
}
- (void)failed {
    if (!_failed.exchange(true))
        dispatch_async(dispatch_get_main_queue(), self.failure);
}
- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
    [self failed];
}
- (void)stream:(SCStream*)stream
    didOutputSampleBuffer:(CMSampleBufferRef)sample
                   ofType:(SCStreamOutputType)type {
    if (type != SCStreamOutputTypeAudio || _failed.load() || _mix->computerMuted() ||
        !CMSampleBufferIsValid(sample) || !CMSampleBufferDataIsReady(sample))
        return;
    const auto format = CMSampleBufferGetFormatDescription(sample);
    const auto* asbd = format ? CMAudioFormatDescriptionGetStreamBasicDescription(format) : nullptr;
    if (!asbd || asbd->mFormatID != kAudioFormatLinearPCM ||
        !(asbd->mFormatFlags & kAudioFormatFlagIsFloat) || asbd->mSampleRate != 48000 ||
        asbd->mBitsPerChannel != 32 || asbd->mChannelsPerFrame != 1) {
        [self failed];
        return;
    }
    AudioBufferList list{};
    CMBlockBufferRef block = nullptr;
    const auto status = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(
        sample, nullptr, &list, sizeof(list), nullptr, nullptr, 0, &block);
    if (status == noErr && list.mNumberBuffers == 1 && list.mBuffers[0].mData) {
        auto& data = list.mBuffers[0];
        _mix->push(_normalizer->convert(
            QByteArrayView(static_cast<const char*>(data.mData), data.mDataByteSize)));
    } else
        [self failed];
    if (block)
        CFRelease(block);
}
@end

namespace kol {
namespace {
class API_AVAILABLE(macos(13.0)) MacMonitor final : public ComputerAudio {
  public:
    explicit MacMonitor(std::shared_ptr<MeetingMix> mix) : ComputerAudio(std::move(mix)) {}
    ~MacMonitor() override {
        if (stream_)
            [stream_ stopCaptureWithCompletionHandler:nil];
    }
    void start() override {
        // Request Screen & System Audio Recording access only when the user
        // explicitly enables it. Receive no video samples from the stream.
        QPointer<MacMonitor> owner(this);
        [SCShareableContent
            getShareableContentExcludingDesktopWindows:YES
                                   onScreenWindowsOnly:YES
                                     completionHandler:^(SCShareableContent* content, NSError*) {
                                       dispatch_async(dispatch_get_main_queue(), ^{
                                         if (owner)
                                             owner->open(content.displays.firstObject);
                                       });
                                     }];
    }

  private:
    void open(SCDisplay* display) {
        if (!display) {
            emit failed("Allow Screen & System Audio Recording in Privacy & Security, then restart Kol.");
            return;
        }
        QPointer<MacMonitor> owner(this);
        auto filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
        auto config = [[SCStreamConfiguration alloc] init];
        config.width = 2;
        config.height = 2;
        config.minimumFrameInterval = CMTimeMake(1, 1);
        config.showsCursor = NO;
        config.capturesAudio = YES;
        config.excludesCurrentProcessAudio = YES;
        config.sampleRate = 48000;
        config.channelCount = 1;
        output_ = [[KolAudioOutput alloc] initWithMix:mix_];
        output_.failure = ^{
          if (owner)
              emit owner->failed("Computer audio stopped. Check Screen & System Audio Recording access.");
        };
        stream_ = [[SCStream alloc] initWithFilter:filter configuration:config delegate:output_];
        auto queue = dispatch_queue_create("app.kol.meeting.audio", DISPATCH_QUEUE_SERIAL);
        NSError* error = nil;
        if (![stream_ addStreamOutput:output_
                                 type:SCStreamOutputTypeAudio
                   sampleHandlerQueue:queue
                                error:&error]) {
            emit failed("macOS couldn’t prepare computer audio.");
            return;
        }
        [stream_ startCaptureWithCompletionHandler:^(NSError* failure) {
          dispatch_async(dispatch_get_main_queue(), ^{
            if (!owner)
                return;
            if (failure)
                emit owner->failed("Check Screen & System Audio Recording access, then restart Kol.");
            else
                emit owner->ready();
          });
        }];
    }
    KolAudioOutput* output_ = nil;
    SCStream* stream_ = nil;
};
class UnavailableMonitor final : public ComputerAudio {
  public:
    explicit UnavailableMonitor(std::shared_ptr<MeetingMix> mix) : ComputerAudio(std::move(mix)) {}
    void start() override { emit failed("Computer audio needs macOS 13 or newer."); }
};
} // namespace
std::unique_ptr<ComputerAudio> ComputerAudio::create(std::shared_ptr<MeetingMix> mix) {
    if (@available(macOS 13.0, *))
        return std::make_unique<MacMonitor>(std::move(mix));
    return std::make_unique<UnavailableMonitor>(std::move(mix));
}
} // namespace kol
