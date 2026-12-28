#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

#include <atomic>
#include <cmath>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "dsp.hpp"
#include "protocol.hpp"

namespace nomi {

inline bool containsInsensitive(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    auto it = std::search(
        hay.begin(), hay.end(), needle.begin(), needle.end(),
        [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
    return it != hay.end();
}

inline std::wstring getDeviceFriendlyName(IMMDevice* dev) {
    IPropertyStore* props = nullptr;
    std::wstring name = L"Unknown Audio Device";
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
        PROPVARIANT var;
        PropVariantInit(&var);
        if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &var)) && var.vt == VT_LPWSTR && var.pwszVal) {
            name = var.pwszVal;
        }
        PropVariantClear(&var);
        props->Release();
    }
    return name;
}

inline std::wstring getDeviceIdString(IMMDevice* dev) {
    LPWSTR rawId = nullptr;
    std::wstring out;
    if (SUCCEEDED(dev->GetId(&rawId)) && rawId) {
        out = rawId;
        CoTaskMemFree(rawId);
    }
    return out;
}

class WasapiAudioSystem {
public:
    using LoopbackCallback = std::function<void(const int16_t* pcm16k, size_t samples, float rms)>;

    WasapiAudioSystem() = default;
    ~WasapiAudioSystem() { stop(); }

    void enumerateDevices(std::vector<AudioDeviceInfo>& outOutputs,
                          std::vector<AudioDeviceInfo>& outLoopbacks,
                          bool& outVbCableFound) {
        outOutputs.clear();
        outLoopbacks.clear();
        outVbCableFound = false;

        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool didInit = SUCCEEDED(hrCo);

        IMMDeviceEnumerator* enumerator = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) || !enumerator) {
            if (didInit) CoUninitialize();
            return;
        }

        std::wstring defaultRenderId;
        IMMDevice* defDev = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &defDev)) && defDev) {
            defaultRenderId = getDeviceIdString(defDev);
            defDev->Release();
        }

        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
            UINT count = 0;
            col->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(col->Item(i, &dev)) || !dev) continue;

                AudioDeviceInfo info;
                info.id = getDeviceIdString(dev);
                info.name = getDeviceFriendlyName(dev);
                info.isDefault = (info.id == defaultRenderId);

                IAudioClient* ac = nullptr;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&ac))) && ac) {
                    WAVEFORMATEX* wf = nullptr;
                    if (SUCCEEDED(ac->GetMixFormat(&wf)) && wf) {
                        info.sampleRate = wf->nSamplesPerSec;
                        info.channels = wf->nChannels;
                        CoTaskMemFree(wf);
                    }
                    ac->Release();
                }

                bool isVbCable = containsInsensitive(info.name, L"cable input")
                              || containsInsensitive(info.name, L"vb-audio");
                if (containsInsensitive(info.name, L"cable input")) {
                    outVbCableFound = true;
                }

                outOutputs.push_back(info);
                // Never list VB-Cable as a loopback capture source (prevents acoustic self-loop)
                if (!isVbCable) {
                    outLoopbacks.push_back(info);
                }
                dev->Release();
            }
            col->Release();
        }

        enumerator->Release();
        if (didInit) CoUninitialize();
    }

    void start(const std::wstring& outputDeviceId) {
        stop();
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            outputDeviceId_ = outputDeviceId;
        }
        running_.store(true);
        renderThread_ = std::thread(&WasapiAudioSystem::renderLoop, this);
    }

    void stop() {
        stopLoopback();
        running_.store(false);
        if (renderWakeEvent_) SetEvent(renderWakeEvent_);
        if (renderThread_.joinable()) renderThread_.join();
    }

    void setOutputDevice(const std::wstring& deviceId) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            outputDeviceId_ = deviceId;
        }
        renderReopen_.store(true);
        if (renderWakeEvent_) SetEvent(renderWakeEvent_);
    }

    void startLoopback(const std::wstring& loopbackDeviceId, LoopbackCallback cb) {
        std::lock_guard<std::mutex> lbLk(loopbackMtx_);
        stopLoopbackLocked();
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            loopbackDeviceId_ = loopbackDeviceId;
            loopbackCb_ = std::move(cb);
        }
        loopbackRunning_.store(true);
        loopbackThread_ = std::thread(&WasapiAudioSystem::loopbackLoop, this);
    }

    void stopLoopback() {
        std::lock_guard<std::mutex> lbLk(loopbackMtx_);
        stopLoopbackLocked();
    }

    void setLoopbackDevice(const std::wstring& deviceId) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            loopbackDeviceId_ = deviceId;
        }
        loopbackReopen_.store(true);
    }

    // Feed incoming watch mic PCM16 mono into WASAPI output ring buffer (zero allocations)
    void pushWatchMicPcm(const int16_t* pcm, size_t samples, uint32_t srcRate,
                         bool isWirelessMode, float boost, bool noiseGate,
                         float& outMicLevel) {
        if (samples == 0) return;
        if (samples > 2048) samples = 2048;

        srcSampleRate_.store(srcRate, std::memory_order_relaxed);
        targetBufferMs_.store(isWirelessMode ? 45.0f : 14.0f, std::memory_order_relaxed);

        float sumSq = 0.0f;
        const float inv32768 = 1.0f / 32768.0f;
        bool doBoost = std::fabs(boost - 1.0f) > 0.02f;

        for (size_t i = 0; i < samples; ++i) {
            float v = static_cast<float>(pcm[i]) * inv32768;
            if (doBoost) {
                v = fastTanh(v * boost);
            }
            pushScratch_[i] = v;
            sumSq += v * v;
        }
        float rms = std::sqrt(sumSq / static_cast<float>(samples));
        if (noiseGate) {
            float targetG = (rms > 0.015f) ? 1.0f : 0.08f;
            gateGain_ += (targetG - gateGain_) * (targetG > gateGain_ ? 0.55f : 0.10f);
            for (size_t i = 0; i < samples; ++i) pushScratch_[i] *= gateGain_;
            rms *= gateGain_;
        }

        outMicLevel = std::min(1.0f, rms * 3.5f);
        size_t maxLat = isWirelessMode ? (srcRate / 5) : (srcRate / 12); // ~200ms wireless, ~83ms USB cap
        ring_.push(pushScratch_, samples, std::max<size_t>(1024, maxLat));
    }

    void clearMicBuffer() {
        ring_.clear();
        resetResampler_.store(true);
    }

    float getBufferMs() const { return lastBufferMs_.load(std::memory_order_relaxed); }

    std::atomic<float> speakerGain{1.0f};

private:
    template <typename ServiceT>
    struct WasapiSession {
        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* dev = nullptr;
        IAudioClient* ac = nullptr;
        ServiceT* service = nullptr;
        WAVEFORMATEX* wf = nullptr;

        WasapiSession() = default;
        WasapiSession(const WasapiSession&) = delete;
        WasapiSession& operator=(const WasapiSession&) = delete;
        WasapiSession(WasapiSession&&) = delete;
        WasapiSession& operator=(WasapiSession&&) = delete;

        ~WasapiSession() {
            if (wf) CoTaskMemFree(wf);
            if (service) service->Release();
            if (ac) ac->Release();
            if (dev) dev->Release();
            if (en) en->Release();
        }

        bool openEndpoint(const std::wstring& devId) {
            if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                        __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) || !en) {
                return false;
            }
            HRESULT hrDev = devId.empty()
                ? en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)
                : en->GetDevice(devId.c_str(), &dev);
            if (FAILED(hrDev) || !dev) {
                return false;
            }
            if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                     reinterpret_cast<void**>(&ac))) || !ac) {
                return false;
            }
            if (FAILED(ac->GetMixFormat(&wf)) || !wf) {
                return false;
            }
            return true;
        }
    };

    template <typename SampleT>
    static void downmixToMono(const BYTE* pData, UINT32 offset, UINT32 chunk, uint16_t srcCh, float* monoOut) {
        const SampleT* src = reinterpret_cast<const SampleT*>(pData) + static_cast<size_t>(offset) * srcCh;
        const uint16_t mixCh = std::min<uint16_t>(srcCh, 2);
        for (UINT32 f = 0; f < chunk; ++f) {
            float sum = 0.0f;
            for (uint16_t c = 0; c < mixCh; ++c) {
                if constexpr (std::is_same_v<SampleT, int16_t>) {
                    sum += static_cast<float>(src[f * srcCh + c]) / 32768.0f;
                } else {
                    sum += src[f * srcCh + c];
                }
            }
            monoOut[f] = sum / static_cast<float>(mixCh);
        }
    }

    static bool isFloatFormat(const WAVEFORMATEX* wf) {
        if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
            auto* wfe = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
            return IsEqualGUID(wfe->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
        }
        return false;
    }

    void renderLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DWORD taskIdx = 0;
        HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

        HANDLE wakeEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        renderWakeEvent_ = wakeEvt;

        DriftResampler resampler;
        float monoBuf[4096];

        while (running_.load()) {
            renderReopen_.store(false);
            std::wstring devId;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                devId = outputDeviceId_;
            }

            WasapiSession<IAudioRenderClient> session;
            bool ok = false;
            if (session.openEndpoint(devId)) {
                REFERENCE_TIME defPeriod = 0, minPeriod = 0;
                session.ac->GetDevicePeriod(&defPeriod, &minPeriod);
                REFERENCE_TIME bufDur = (minPeriod > 0) ? minPeriod : 100000; // ~10ms low-latency shared
                HRESULT hrInit = session.ac->Initialize(
                    AUDCLNT_SHAREMODE_SHARED,
                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                    bufDur, 0, session.wf, nullptr);
                if (FAILED(hrInit)) {
                    // Fallback to default period if driver requires exact default
                    hrInit = session.ac->Initialize(
                        AUDCLNT_SHAREMODE_SHARED,
                        AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                        defPeriod, 0, session.wf, nullptr);
                }
                if (SUCCEEDED(hrInit) && SUCCEEDED(session.ac->SetEventHandle(wakeEvt))
                    && SUCCEEDED(session.ac->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&session.service))) && session.service) {
                    ok = SUCCEEDED(session.ac->Start());
                }
            }

            if (ok) {
                UINT32 bufFrames = 0;
                session.ac->GetBufferSize(&bufFrames);
                uint32_t dstRate = session.wf->nSamplesPerSec;
                uint16_t dstCh = session.wf->nChannels;
                bool useFloat = isFloatFormat(session.wf);
                resampler.reset();

                while (running_.load() && !renderReopen_.load()) {
                    DWORD waitRes = WaitForSingleObject(wakeEvt, 60);
                    if (!running_.load() || renderReopen_.load()) break;
                    if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) break;

                    if (resetResampler_.exchange(false)) {
                        resampler.reset();
                    }

                    UINT32 padding = 0;
                    if (FAILED(session.ac->GetCurrentPadding(&padding))) break;
                    UINT32 avail = (bufFrames > padding) ? (bufFrames - padding) : 0;
                    if (avail == 0) continue;
                    if (avail > 4096) avail = 4096;

                    BYTE* pData = nullptr;
                    if (FAILED(session.service->GetBuffer(avail, &pData)) || !pData) break;

                    uint32_t srcRate = srcSampleRate_.load(std::memory_order_relaxed);
                    float tgtMs = targetBufferMs_.load(std::memory_order_relaxed);
                    float curMs = resampler.pull(ring_, monoBuf, avail, srcRate, dstRate, tgtMs);
                    lastBufferMs_.store(curMs, std::memory_order_relaxed);

                    if (useFloat) {
                        float* out = reinterpret_cast<float*>(pData);
                        for (UINT32 f = 0; f < avail; ++f) {
                            float s = monoBuf[f];
                            for (uint16_t c = 0; c < dstCh; ++c) {
                                *out++ = (c < 2) ? s : 0.0f;
                            }
                        }
                    } else {
                        int16_t* out = reinterpret_cast<int16_t*>(pData);
                        for (UINT32 f = 0; f < avail; ++f) {
                            int16_t s = static_cast<int16_t>(std::clamp(monoBuf[f], -1.0f, 1.0f) * 32767.0f);
                            for (uint16_t c = 0; c < dstCh; ++c) {
                                *out++ = (c < 2) ? s : 0;
                            }
                        }
                    }

                    if (FAILED(session.service->ReleaseBuffer(avail, 0))) break;
                }
                session.ac->Stop();
            } else {
                Sleep(500);
            }
        }

        renderWakeEvent_ = nullptr;
        CloseHandle(wakeEvt);
        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
        CoUninitialize();
    }

    void loopbackLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        AntiAliasDownsampler downsampler;
        float monoIn[4096];
        int16_t pcm16kBuf[1024];
        size_t pcmAccum = 0;

        while (loopbackRunning_.load()) {
            loopbackReopen_.store(false);
            std::wstring devId;
            LoopbackCallback cb;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                devId = loopbackDeviceId_;
                cb = loopbackCb_;
            }

            WasapiSession<IAudioCaptureClient> session;
            bool ok = false;
            if (session.openEndpoint(devId)) {
                HRESULT hrInit = session.ac->Initialize(
                    AUDCLNT_SHAREMODE_SHARED,
                    AUDCLNT_STREAMFLAGS_LOOPBACK,
                    200000, 0, session.wf, nullptr); // 20ms loopback buffer
                if (SUCCEEDED(hrInit)
                    && SUCCEEDED(session.ac->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&session.service))) && session.service) {
                    ok = SUCCEEDED(session.ac->Start());
                }
            }

            if (ok) {
                uint32_t srcRate = session.wf->nSamplesPerSec;
                uint16_t srcCh = session.wf->nChannels;
                bool useFloat = isFloatFormat(session.wf);
                downsampler.reset();
                pcmAccum = 0;
                ULONGLONG lastEmitTick = GetTickCount64();
                auto maybeEmitSilence = [&]() {
                    ULONGLONG now = GetTickCount64();
                    if (now - lastEmitTick >= 140 && cb) {
                        lastEmitTick = now;
                        cb(nullptr, 0, 0.0f);
                    }
                };

                while (loopbackRunning_.load() && !loopbackReopen_.load()) {
                    UINT32 pktLen = 0;
                    if (FAILED(session.service->GetNextPacketSize(&pktLen))) break;
                    if (pktLen == 0) {
                        // Emit silent callback promptly (~140ms) for timely speaking-end & Wi-Fi heartbeat
                        maybeEmitSilence();
                        Sleep(8);
                        continue;
                    }

                    BYTE* pData = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED(session.service->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr))) break;

                    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !pData) {
                        session.service->ReleaseBuffer(numFrames);
                        maybeEmitSilence();
                        continue;
                    }

                    UINT32 offset = 0;
                    while (offset < numFrames) {
                        UINT32 chunk = std::min<UINT32>(numFrames - offset, 4096);
                        if (useFloat) {
                            downmixToMono<float>(pData, offset, chunk, srcCh, monoIn);
                        } else {
                            downmixToMono<int16_t>(pData, offset, chunk, srcCh, monoIn);
                        }

                        size_t produced = downsampler.process(
                            monoIn, chunk, srcRate,
                            pcm16kBuf + pcmAccum, 1024 - pcmAccum, 16000,
                            speakerGain.load(std::memory_order_relaxed));
                        pcmAccum += produced;

                        // Emit exact 20ms (320-sample) 16kHz frames
                        while (pcmAccum >= 320) {
                            float sumSq = 0.0f;
                            for (size_t k = 0; k < 320; ++k) {
                                float v = static_cast<float>(pcm16kBuf[k]) / 32768.0f;
                                sumSq += v * v;
                            }
                            float rms = std::sqrt(sumSq / 320.0f);
                            if (cb) cb(pcm16kBuf, 320, rms);
                            lastEmitTick = GetTickCount64();

                            pcmAccum -= 320;
                            if (pcmAccum > 0) {
                                std::memmove(pcm16kBuf, pcm16kBuf + 320, pcmAccum * sizeof(int16_t));
                            }
                        }
                        offset += chunk;
                    }
                    session.service->ReleaseBuffer(numFrames);
                }
                session.ac->Stop();
            } else {
                Sleep(400);
            }
        }
        CoUninitialize();
    }

    void stopLoopbackLocked() {
        loopbackRunning_.store(false);
        if (loopbackThread_.joinable()) loopbackThread_.join();
    }

    std::mutex cfgMtx_;
    std::mutex loopbackMtx_;
    std::wstring outputDeviceId_;
    std::wstring loopbackDeviceId_;
    LoopbackCallback loopbackCb_;

    AudioRingBuffer ring_;
    float pushScratch_[2048]{};
    float gateGain_ = 1.0f;

    std::atomic<bool> running_{false};
    std::atomic<bool> renderReopen_{false};
    std::atomic<bool> resetResampler_{false};
    std::atomic<bool> loopbackRunning_{false};
    std::atomic<bool> loopbackReopen_{false};
    std::atomic<uint32_t> srcSampleRate_{48000};
    std::atomic<float> targetBufferMs_{14.0f};
    std::atomic<float> lastBufferMs_{0.0f};

    HANDLE renderWakeEvent_ = nullptr;
    std::thread renderThread_;
    std::thread loopbackThread_;
};

} // namespace nomi
