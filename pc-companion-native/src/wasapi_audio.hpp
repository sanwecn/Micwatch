#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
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
        if (renderStandby_.load(std::memory_order_relaxed)) {
            return;
        }
        size_t maxLat = isWirelessMode ? (srcRate / 5) : (srcRate / 12); // ~200ms wireless, ~83ms USB cap
        ring_.push(pushScratch_, samples, std::max<size_t>(1024, maxLat));
    }

    void clearMicBuffer() {
        ring_.clear();
        resetResampler_.store(true);
    }

    float getBufferMs() const { return lastBufferMs_.load(std::memory_order_relaxed); }

    bool isRenderStandby() const { return renderStandby_.load(std::memory_order_relaxed); }

    std::wstring getRenderError() const {
        std::lock_guard<std::mutex> lk(errMtx_);
        return renderError_;
    }

    std::wstring getLoopbackError() const {
        std::lock_guard<std::mutex> lk(errMtx_);
        return loopbackError_;
    }

    void retryAudio() {
        renderReopen_.store(true);
        loopbackReopen_.store(true);
        if (renderWakeEvent_) SetEvent(renderWakeEvent_);
    }

    std::atomic<float> speakerGain{1.0f};

private:
    static bool isFloatFormat(const WAVEFORMATEX* wf) {
        if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
            static constexpr GUID kSubtypeIeeeFloat = {
                0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}
            };
            auto* wfe = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
            return IsEqualGUID(wfe->SubFormat, kSubtypeIeeeFloat) != 0;
        }
        return false;
    }

    static std::wstring formatHrError(const wchar_t* prefix, HRESULT hr) {
        wchar_t buf[160];
        swprintf_s(buf, L"%s (0x%08lX)", prefix, static_cast<unsigned long>(hr));
        return buf;
    }

    void setRenderError(const std::wstring& msg) {
        std::lock_guard<std::mutex> lk(errMtx_);
        renderError_ = msg;
    }

    void setLoopbackError(const std::wstring& msg) {
        std::lock_guard<std::mutex> lk(errMtx_);
        loopbackError_ = msg;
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

            // Explicit safe standby: never fall back to physical default speaker when output device is unconfirmed
            if (devId.empty()) {
                renderStandby_.store(true, std::memory_order_relaxed);
                setRenderError(L"");
                lastBufferMs_.store(0.0f, std::memory_order_relaxed);
                ring_.clear();
                while (running_.load() && !renderReopen_.load()) {
                    WaitForSingleObject(wakeEvt, 250);
                }
                continue;
            }
            renderStandby_.store(false, std::memory_order_relaxed);

            IMMDeviceEnumerator* en = nullptr;
            IMMDevice* dev = nullptr;
            IAudioClient* ac = nullptr;
            IAudioRenderClient* rc = nullptr;
            WAVEFORMATEX* wf = nullptr;

            bool ok = false;
            HRESULT lastHr = E_FAIL;
            lastHr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en));
            if (SUCCEEDED(lastHr) && en) {
                lastHr = en->GetDevice(devId.c_str(), &dev);
                if (SUCCEEDED(lastHr) && dev) {
                    lastHr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&ac));
                    if (SUCCEEDED(lastHr) && ac) {
                        lastHr = ac->GetMixFormat(&wf);
                        if (SUCCEEDED(lastHr) && wf) {
                            REFERENCE_TIME defPeriod = 0, minPeriod = 0;
                            ac->GetDevicePeriod(&defPeriod, &minPeriod);
                            REFERENCE_TIME bufDur = (minPeriod > 0) ? minPeriod : 100000; // ~10ms low-latency shared
                            HRESULT hrInit = ac->Initialize(
                                AUDCLNT_SHAREMODE_SHARED,
                                AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                bufDur, 0, wf, nullptr);
                            if (FAILED(hrInit)) {
                                // Fallback to default period if driver requires exact default
                                hrInit = ac->Initialize(
                                    AUDCLNT_SHAREMODE_SHARED,
                                    AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                    defPeriod, 0, wf, nullptr);
                            }
                            lastHr = hrInit;
                            if (SUCCEEDED(hrInit)) {
                                lastHr = ac->SetEventHandle(wakeEvt);
                                if (SUCCEEDED(lastHr)) {
                                    lastHr = ac->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&rc));
                                    if (SUCCEEDED(lastHr) && rc) {
                                        lastHr = ac->Start();
                                        ok = SUCCEEDED(lastHr);
                                    }
                                }
                            }
                        }
                    }
                }
            }

            if (ok) {
                setRenderError(L"");
                UINT32 bufFrames = 0;
                ac->GetBufferSize(&bufFrames);
                uint32_t dstRate = wf->nSamplesPerSec;
                uint16_t dstCh = wf->nChannels;
                bool useFloat = isFloatFormat(wf);
                resampler.reset();

                while (running_.load() && !renderReopen_.load()) {
                    DWORD waitRes = WaitForSingleObject(wakeEvt, 60);
                    if (!running_.load() || renderReopen_.load()) break;
                    if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) break;

                    if (resetResampler_.exchange(false)) {
                        resampler.reset();
                    }

                    UINT32 padding = 0;
                    if (FAILED(ac->GetCurrentPadding(&padding))) break;
                    UINT32 avail = (bufFrames > padding) ? (bufFrames - padding) : 0;
                    if (avail == 0) continue;
                    if (avail > 4096) avail = 4096;

                    BYTE* pData = nullptr;
                    if (FAILED(rc->GetBuffer(avail, &pData)) || !pData) break;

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

                    if (FAILED(rc->ReleaseBuffer(avail, 0))) break;
                }
                ac->Stop();
            } else {
                setRenderError(formatHrError(L"虚拟麦输出设备初始化失败", lastHr));
                WaitForSingleObject(wakeEvt, 500);
            }

            if (wf) CoTaskMemFree(wf);
            if (rc) rc->Release();
            if (ac) ac->Release();
            if (dev) dev->Release();
            if (en) en->Release();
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

            IMMDeviceEnumerator* en = nullptr;
            IMMDevice* dev = nullptr;
            IAudioClient* ac = nullptr;
            IAudioCaptureClient* cc = nullptr;
            WAVEFORMATEX* wf = nullptr;

            bool ok = false;
            HRESULT lastHr = E_FAIL;
            lastHr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en));
            if (SUCCEEDED(lastHr) && en) {
                lastHr = devId.empty()
                    ? en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)
                    : en->GetDevice(devId.c_str(), &dev);
                if (SUCCEEDED(lastHr) && dev) {
                    lastHr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&ac));
                    if (SUCCEEDED(lastHr) && ac) {
                        lastHr = ac->GetMixFormat(&wf);
                        if (SUCCEEDED(lastHr) && wf) {
                            lastHr = ac->Initialize(
                                AUDCLNT_SHAREMODE_SHARED,
                                AUDCLNT_STREAMFLAGS_LOOPBACK,
                                200000, 0, wf, nullptr); // 20ms loopback buffer
                            if (SUCCEEDED(lastHr)) {
                                lastHr = ac->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&cc));
                                if (SUCCEEDED(lastHr) && cc) {
                                    lastHr = ac->Start();
                                    ok = SUCCEEDED(lastHr);
                                }
                            }
                        }
                    }
                }
            }

            if (ok) {
                setLoopbackError(L"");
                uint32_t srcRate = wf->nSamplesPerSec;
                uint16_t srcCh = wf->nChannels;
                bool useFloat = isFloatFormat(wf);
                downsampler.reset();
                pcmAccum = 0;
                ULONGLONG lastEmitTick = GetTickCount64();

                while (loopbackRunning_.load() && !loopbackReopen_.load()) {
                    UINT32 pktLen = 0;
                    if (FAILED(cc->GetNextPacketSize(&pktLen))) break;
                    if (pktLen == 0) {
                        // Emit silent callback promptly (~140ms) for timely speaking-end & Wi-Fi heartbeat
                        ULONGLONG now = GetTickCount64();
                        if (now - lastEmitTick >= 140 && cb) {
                            lastEmitTick = now;
                            cb(nullptr, 0, 0.0f);
                        }
                        Sleep(8);
                        continue;
                    }

                    BYTE* pData = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED(cc->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr))) break;

                    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !pData) {
                        cc->ReleaseBuffer(numFrames);
                        ULONGLONG now = GetTickCount64();
                        if (now - lastEmitTick >= 140 && cb) {
                            lastEmitTick = now;
                            cb(nullptr, 0, 0.0f);
                        }
                        continue;
                    }

                    UINT32 offset = 0;
                    while (offset < numFrames) {
                        UINT32 chunk = std::min<UINT32>(numFrames - offset, 4096);
                        if (useFloat) {
                            const float* src = reinterpret_cast<const float*>(pData) + offset * srcCh;
                            for (UINT32 f = 0; f < chunk; ++f) {
                                float sum = 0.0f;
                                uint16_t mixCh = std::min<uint16_t>(srcCh, 2);
                                for (uint16_t c = 0; c < mixCh; ++c) sum += src[f * srcCh + c];
                                monoIn[f] = sum / static_cast<float>(mixCh);
                            }
                        } else {
                            const int16_t* src = reinterpret_cast<const int16_t*>(pData) + offset * srcCh;
                            for (UINT32 f = 0; f < chunk; ++f) {
                                float sum = 0.0f;
                                uint16_t mixCh = std::min<uint16_t>(srcCh, 2);
                                for (uint16_t c = 0; c < mixCh; ++c) sum += static_cast<float>(src[f * srcCh + c]) / 32768.0f;
                                monoIn[f] = sum / static_cast<float>(mixCh);
                            }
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
                    cc->ReleaseBuffer(numFrames);
                }
                ac->Stop();
            } else {
                setLoopbackError(formatHrError(L"电脑内录源初始化失败", lastHr));
                for (int i = 0; i < 8 && loopbackRunning_.load() && !loopbackReopen_.load(); ++i) {
                    Sleep(50);
                }
            }

            if (wf) CoTaskMemFree(wf);
            if (cc) cc->Release();
            if (ac) ac->Release();
            if (dev) dev->Release();
            if (en) en->Release();
        }
        CoUninitialize();
    }

    void stopLoopbackLocked() {
        loopbackRunning_.store(false);
        if (loopbackThread_.joinable()) loopbackThread_.join();
        setLoopbackError(L"");
    }

    std::mutex cfgMtx_;
    std::mutex loopbackMtx_;
    mutable std::mutex errMtx_;
    std::wstring outputDeviceId_;
    std::wstring loopbackDeviceId_;
    std::wstring renderError_;
    std::wstring loopbackError_;
    LoopbackCallback loopbackCb_;

    AudioRingBuffer ring_;
    float pushScratch_[2048]{};
    float gateGain_ = 1.0f;

    std::atomic<bool> running_{false};
    std::atomic<bool> renderStandby_{false};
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
