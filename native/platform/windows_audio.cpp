#include "computer_audio.h"
#include <QThread>
#include <windows.h>

#include <audioclient.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

namespace kol {
namespace {
using Microsoft::WRL::ComPtr;

QAudioFormat nativeFormat(const WAVEFORMATEX& wave) {
    auto tag = wave.wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE &&
        wave.cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
        const auto& extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE&>(wave);
        if (IsEqualGUID(extended.SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT))
            tag = WAVE_FORMAT_IEEE_FLOAT;
        else if (IsEqualGUID(extended.SubFormat, KSDATAFORMAT_SUBTYPE_PCM))
            tag = WAVE_FORMAT_PCM;
    }
    QAudioFormat format;
    format.setSampleRate(int(wave.nSamplesPerSec));
    format.setChannelCount(wave.nChannels);
    if (tag == WAVE_FORMAT_IEEE_FLOAT && wave.wBitsPerSample == 32)
        format.setSampleFormat(QAudioFormat::Float);
    else if (tag == WAVE_FORMAT_PCM && wave.wBitsPerSample == 16)
        format.setSampleFormat(QAudioFormat::Int16);
    else if (tag == WAVE_FORMAT_PCM && wave.wBitsPerSample == 32)
        format.setSampleFormat(QAudioFormat::Int32);
    if (!format.isValid() || format.bytesPerFrame() != wave.nBlockAlign)
        return {};
    return format;
}

// Keep COM, endpoint handles and normalization on the same worker. With the
// event callback there is no polling loop when the render device is silent.
class RenderMonitor final : public ComputerAudio {
  public:
    explicit RenderMonitor(std::shared_ptr<MeetingMix> mix) : ComputerAudio(std::move(mix)) {}
    ~RenderMonitor() override {
        if (worker_) {
            SetEvent(stop_);
            worker_->wait();
        }
        if (stop_)
            CloseHandle(stop_);
    }
    void start() override {
        stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stop_) {
            emit failed("Windows could not start computer audio.");
            return;
        }
        worker_.reset(QThread::create([this] {
            const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            if (FAILED(hr)) {
                emit failed("Windows could not initialize computer audio.");
                return;
            }
            const auto samples = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            const bool success = samples && run(samples);
            if (samples)
                CloseHandle(samples);
            CoUninitialize();
            if (!success && WaitForSingleObject(stop_, 0) != WAIT_OBJECT_0)
                emit failed("Computer audio stopped. Check the default playback device in Windows Sound "
                            "settings.");
        }));
        worker_->setObjectName("Kol WASAPI");
        worker_->start();
    }

  private:
    bool run(HANDLE samples) {
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    IID_PPV_ARGS(&devices))) ||
            FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
            FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(client.GetAddressOf()))))
            return false;
        WAVEFORMATEX* format = nullptr;
        if (FAILED(client->GetMixFormat(&format)) || !format)
            return false;
        std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> release(format, &CoTaskMemFree);
        const auto input = nativeFormat(*format);
        Normalizer normalize(input);
        if (!normalize.usable() ||
            FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                      AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0,
                                      0, format, nullptr)) ||
            FAILED(client->SetEventHandle(samples)))
            return false;
        ComPtr<IAudioCaptureClient> capture;
        if (FAILED(client->GetService(IID_PPV_ARGS(&capture))) || FAILED(client->Start()))
            return false;
        emit ready();
        const HANDLE wake[] = {stop_, samples};
        for (;;) {
            const DWORD signal = WaitForMultipleObjects(2, wake, FALSE, INFINITE);
            if (signal == WAIT_OBJECT_0) {
                client->Stop();
                return true;
            }
            if (signal != WAIT_OBJECT_0 + 1)
                return false;
            UINT32 frames = 0;
            for (;;) {
                if (FAILED(capture->GetNextPacketSize(&frames)))
                    return false;
                if (!frames)
                    break;
                BYTE* data = nullptr;
                DWORD flags = 0;
                if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr)))
                    return false;
                const auto bytes = qsizetype(frames) * input.bytesPerFrame();
                QByteArray pcm;
                if (!mix_->computerMuted()) {
                    if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
                        pcm = normalize.convert(QByteArray(bytes, 0));
                    else if (data)
                        pcm =
                            normalize.convert(QByteArrayView(reinterpret_cast<const char*>(data), bytes));
                }
                if (FAILED(capture->ReleaseBuffer(frames)))
                    return false;
                mix_->push(pcm);
            }
        }
    }
    HANDLE stop_ = nullptr;
    std::unique_ptr<QThread> worker_;
};
} // namespace
std::unique_ptr<ComputerAudio> ComputerAudio::create(std::shared_ptr<MeetingMix> mix) {
    return std::make_unique<RenderMonitor>(std::move(mix));
}
} // namespace kol
