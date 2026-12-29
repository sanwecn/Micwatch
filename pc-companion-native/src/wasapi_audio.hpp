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
#include <vector>

#include "dsp.hpp"
#include "protocol.hpp"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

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

class AudioDeviceNotificationClient final : public IMMNotificationClient {
public:
    AudioDeviceNotificationClient(HWND hwnd, UINT msg)
        : hwnd_(hwnd), msg_(msg) {}

    void detachWindow() {
        hwnd_.store(nullptr, std::memory_order_release);
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(refCount_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        LONG refs = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (refs == 0) {
            delete this;
        }
        return static_cast<ULONG>(refs);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (IsEqualIID(riid, __uuidof(IUnknown)) || IsEqualIID(riid, __uuidof(IMMNotificationClient))) {
            *ppvObject = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR /*pwstrDeviceId*/, DWORD /*dwNewState*/) override {
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR /*pwstrDeviceId*/) override {
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR /*pwstrDeviceId*/) override {
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole /*role*/, LPCWSTR /*pwstrDefaultDeviceId*/) override {
        if (flow == eRender) {
            notify();
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR /*pwstrDeviceId*/, const PROPERTYKEY /*key*/) override {
        return S_OK;
    }

private:
    void notify() {
        HWND target = hwnd_.load(std::memory_order_acquire);
        if (target && msg_ != 0) {
            PostMessageW(target, msg_, 0, 0);
        }
    }

    std::atomic<LONG> refCount_{1};
    std::atomic<HWND> hwnd_{nullptr};
    UINT msg_ = 0;
};

class WasapiAudioSystem {
public:
    using LoopbackCallback = std::function<void(const int16_t* pcm16k, size_t samples, float rms)>;

    WasapiAudioSystem() {
        renderWakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        loopbackWakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }
    ~WasapiAudioSystem() {
        stop();
        if (renderWakeEvent_) {
            CloseHandle(renderWakeEvent_);
            renderWakeEvent_ = nullptr;
        }
        if (loopbackWakeEvent_) {
            CloseHandle(loopbackWakeEvent_);
            loopbackWakeEvent_ = nullptr;
        }
    }

    void setNotificationWindow(HWND hwnd, UINT audioDevicesChangedMsg) {
        std::lock_guard<std::mutex> lk(notifyMtx_);
        notifyHwnd_ = hwnd;
        audioDevicesChangedMsg_ = audioDevicesChangedMsg;
        if (!hwnd && activeNotifyClient_) {
            activeNotifyClient_->detachWindow();
        }
    }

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
        if (renderWakeEvent_) ResetEvent(renderWakeEvent_);
        running_.store(true);
        renderThread_ = std::thread(&WasapiAudioSystem::renderLoop, this);
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lk(notifyMtx_);
            if (activeNotifyClient_) {
                activeNotifyClient_->detachWindow();
            }
        }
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
        if (loopbackWakeEvent_) ResetEvent(loopbackWakeEvent_);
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
        if (loopbackWakeEvent_) SetEvent(loopbackWakeEvent_);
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

    void renderLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DWORD taskIdx = 0;
        HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

        // Register IMMNotificationClient on a dedicated MTA IMMDeviceEnumerator
        IMMDeviceEnumerator* notifyEnum = nullptr;
        AudioDeviceNotificationClient* notifyClient = nullptr;
        {
            HWND targetHwnd = nullptr;
            UINT targetMsg = 0;
            {
                std::lock_guard<std::mutex> lk(notifyMtx_);
                targetHwnd = notifyHwnd_;
                targetMsg = audioDevicesChangedMsg_;
            }
            if (running_.load() && targetHwnd && targetMsg != 0) {
                if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                               __uuidof(IMMDeviceEnumerator),
                                               reinterpret_cast<void**>(&notifyEnum))) && notifyEnum) {
                    notifyClient = new AudioDeviceNotificationClient(targetHwnd, targetMsg);
                    if (SUCCEEDED(notifyEnum->RegisterEndpointNotificationCallback(notifyClient))) {
                        std::lock_guard<std::mutex> lk(notifyMtx_);
                        activeNotifyClient_ = notifyClient;
                        if (!running_.load() || !notifyHwnd_) {
                            notifyClient->detachWindow();
                        }
                    } else {
                        notifyClient->Release();
                        notifyClient = nullptr;
                        notifyEnum->Release();
                        notifyEnum = nullptr;
                    }
                }
            }
        }

        HANDLE wakeEvt = renderWakeEvent_;

        DriftResampler resampler;
        float monoBuf[4096];

        while (running_.load()) {
            renderReopen_.store(false);
            std::wstring devId;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                devId = outputDeviceId_;
            }

            IMMDeviceEnumerator* en = nullptr;
            IMMDevice* dev = nullptr;
            IAudioClient* ac = nullptr;
            IAudioRenderClient* rc = nullptr;
            WAVEFORMATEX* wf = nullptr;

            bool ok = false;
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                           __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) && en) {
                HRESULT hrDev = devId.empty()
                    ? en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)
                    : en->GetDevice(devId.c_str(), &dev);
                if (SUCCEEDED(hrDev) && dev) {
                    if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&ac))) && ac) {
                        if (SUCCEEDED(ac->GetMixFormat(&wf)) && wf) {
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
                            if (SUCCEEDED(hrInit) && SUCCEEDED(ac->SetEventHandle(wakeEvt))
                                && SUCCEEDED(ac->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&rc))) && rc) {
                                ok = SUCCEEDED(ac->Start());
                            }
                        }
                    }
                }
            }

            if (ok) {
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
                if (wakeEvt) {
                    WaitForSingleObject(wakeEvt, 500);
                } else {
                    Sleep(500);
                }
            }

            if (wf) CoTaskMemFree(wf);
            if (rc) rc->Release();
            if (ac) ac->Release();
            if (dev) dev->Release();
            if (en) en->Release();
        }

        if (notifyClient) {
            {
                std::lock_guard<std::mutex> lk(notifyMtx_);
                if (activeNotifyClient_ == notifyClient) {
                    activeNotifyClient_ = nullptr;
                }
            }
            notifyClient->detachWindow();
            if (notifyEnum) {
                notifyEnum->UnregisterEndpointNotificationCallback(notifyClient);
            }
            notifyClient->Release();
            notifyClient = nullptr;
        }
        if (notifyEnum) {
            notifyEnum->Release();
            notifyEnum = nullptr;
        }

        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
        CoUninitialize();
    }

    void loopbackLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DWORD taskIdx = 0;
        HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);
        HANDLE captureEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE pollTimer = nullptr;

        AntiAliasDownsampler downsampler;
        float monoIn[4096];
        int16_t pcm16kBuf[1024];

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
            bool useEventDriven = false;
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                           __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) && en) {
                HRESULT hrDev = devId.empty()
                    ? en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)
                    : en->GetDevice(devId.c_str(), &dev);
                if (SUCCEEDED(hrDev) && dev) {
                    if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&ac))) && ac) {
                        if (SUCCEEDED(ac->GetMixFormat(&wf)) && wf) {
                            constexpr REFERENCE_TIME kLoopbackBufDur = 500000; // 50ms shared loopback buffer
                            HRESULT hrInit = E_FAIL;
                            if (captureEvt) {
                                ResetEvent(captureEvt);
                                hrInit = ac->Initialize(
                                    AUDCLNT_SHAREMODE_SHARED,
                                    AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                    kLoopbackBufDur, 0, wf, nullptr);
                                if (SUCCEEDED(hrInit)) {
                                    if (SUCCEEDED(ac->SetEventHandle(captureEvt))) {
                                        useEventDriven = true;
                                    } else {
                                        hrInit = E_FAIL;
                                    }
                                }
                            }
                            if (FAILED(hrInit)) {
                                // Fallback for drivers rejecting loopback event callbacks:
                                // re-activate a fresh IAudioClient and use high-res waitable timer polling.
                                ac->Release();
                                ac = nullptr;
                                if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                            reinterpret_cast<void**>(&ac))) && ac) {
                                    hrInit = ac->Initialize(
                                        AUDCLNT_SHAREMODE_SHARED,
                                        AUDCLNT_STREAMFLAGS_LOOPBACK,
                                        kLoopbackBufDur, 0, wf, nullptr);
                                }
                            }
                            if (SUCCEEDED(hrInit) && ac
                                && SUCCEEDED(ac->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&cc))) && cc) {
                                ok = SUCCEEDED(ac->Start());
                            }
                        }
                    }
                }
            }

            if (ok) {
                if (!useEventDriven && !pollTimer) {
                    pollTimer = CreateWaitableTimerExW(
                        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
                    if (!pollTimer) {
                        pollTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
                    }
                }

                uint32_t srcRate = wf->nSamplesPerSec;
                uint16_t srcCh = wf->nChannels;
                bool useFloat = isFloatFormat(wf);
                downsampler.reset();
                size_t pcmAccum = 0;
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

                        if (useEventDriven) {
                            if (loopbackWakeEvent_) {
                                HANDLE handles[2] = { loopbackWakeEvent_, captureEvt };
                                DWORD waitRes = WaitForMultipleObjects(2, handles, FALSE, 60);
                                if (waitRes == WAIT_OBJECT_0) {
                                    if (!loopbackRunning_.load() || loopbackReopen_.load()) break;
                                } else if (waitRes != WAIT_OBJECT_0 + 1 && waitRes != WAIT_TIMEOUT) {
                                    break;
                                }
                            } else {
                                DWORD waitRes = WaitForSingleObject(captureEvt, 60);
                                if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) break;
                            }
                        } else if (pollTimer) {
                            LARGE_INTEGER dueTime{};
                            dueTime.QuadPart = -50000LL; // 5ms relative wait in 100-ns units
                            if (SetWaitableTimer(pollTimer, &dueTime, 0, nullptr, nullptr, FALSE)) {
                                if (loopbackWakeEvent_) {
                                    HANDLE handles[2] = { loopbackWakeEvent_, pollTimer };
                                    DWORD waitRes = WaitForMultipleObjects(2, handles, FALSE, 60);
                                    if (waitRes == WAIT_OBJECT_0) {
                                        CancelWaitableTimer(pollTimer);
                                        if (!loopbackRunning_.load() || loopbackReopen_.load()) break;
                                    } else if (waitRes != WAIT_OBJECT_0 + 1 && waitRes != WAIT_TIMEOUT) {
                                        CancelWaitableTimer(pollTimer);
                                        break;
                                    }
                                } else {
                                    DWORD waitRes = WaitForSingleObject(pollTimer, 60);
                                    if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) {
                                        CancelWaitableTimer(pollTimer);
                                        break;
                                    }
                                }
                            } else if (loopbackWakeEvent_) {
                                WaitForSingleObject(loopbackWakeEvent_, 5);
                            } else {
                                Sleep(5);
                            }
                        } else if (loopbackWakeEvent_) {
                            WaitForSingleObject(loopbackWakeEvent_, 5);
                        } else {
                            Sleep(5);
                        }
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
                if (loopbackWakeEvent_) {
                    WaitForSingleObject(loopbackWakeEvent_, 400);
                } else {
                    Sleep(400);
                }
            }

            if (wf) CoTaskMemFree(wf);
            if (cc) cc->Release();
            if (ac) ac->Release();
            if (dev) dev->Release();
            if (en) en->Release();
        }

        if (pollTimer) CloseHandle(pollTimer);
        if (captureEvt) CloseHandle(captureEvt);
        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
        CoUninitialize();
    }

    void stopLoopbackLocked() {
        loopbackRunning_.store(false);
        if (loopbackWakeEvent_) SetEvent(loopbackWakeEvent_);
        if (loopbackThread_.joinable()) loopbackThread_.join();
    }

    std::mutex cfgMtx_;
    std::mutex loopbackMtx_;
    std::mutex notifyMtx_;
    HWND notifyHwnd_ = nullptr;
    UINT audioDevicesChangedMsg_ = 0;
    AudioDeviceNotificationClient* activeNotifyClient_ = nullptr;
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
    HANDLE loopbackWakeEvent_ = nullptr;
    std::thread renderThread_;
    std::thread loopbackThread_;
};

} // namespace nomi
