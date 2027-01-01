#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <avrt.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "config.hpp"
#include "diagnostics.hpp"
#include "dsp.hpp"
#include "idle_wait_policy.hpp"
#include "monitor_logic.hpp"
#include "room_eq.hpp"
#include "protocol.hpp"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace nomi {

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
    AudioDeviceNotificationClient(HWND hwnd, UINT msg, HANDLE monitorWakeEvent = nullptr)
        : hwnd_(hwnd), msg_(msg), monitorWakeEvent_(monitorWakeEvent) {}

    void detachWindow() { hwnd_.store(nullptr, std::memory_order_release); }
    void detachMonitorWakeEvent() { monitorWakeEvent_.store(nullptr, std::memory_order_release); }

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

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole /*role*/,
                                                     LPCWSTR /*pwstrDefaultDeviceId*/) override {
        if (flow == eRender || flow == eCapture) {
            notify(flow == eRender);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR /*pwstrDeviceId*/, const PROPERTYKEY /*key*/) override {
        return S_OK;
    }

private:
    void notify(bool wakeMonitor = true) {
        HWND target = hwnd_.load(std::memory_order_acquire);
        if (target && msg_ != 0) {
            PostMessageW(target, msg_, 0, 0);
        }
        if (wakeMonitor) {
            HANDLE monEvt = monitorWakeEvent_.load(std::memory_order_acquire);
            if (monEvt) {
                SetEvent(monEvt);
            }
        }
    }

    std::atomic<LONG> refCount_{1};
    std::atomic<HWND> hwnd_{nullptr};
    UINT msg_ = 0;
    std::atomic<HANDLE> monitorWakeEvent_{nullptr};
};

class WasapiAudioSystem {
public:
    using LoopbackCallback = std::function<void(const int16_t* pcm16k, size_t samples, float rms)>;

    WasapiAudioSystem()
        : renderWakeEvent_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
          loopbackWakeEvent_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
          monitorWakeEvent_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}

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
        if (monitorWakeEvent_) {
            CloseHandle(monitorWakeEvent_);
            monitorWakeEvent_ = nullptr;
        }
    }

    void setNotificationWindow(HWND hwnd, UINT audioDevicesChangedMsg) {
        std::lock_guard<std::mutex> lk(notifyMtx_);
        notifyHwnd_.store(hwnd, std::memory_order_release);
        audioDevicesChangedMsg_ = audioDevicesChangedMsg;
        if (!hwnd && activeNotifyClient_) {
            activeNotifyClient_->detachWindow();
        }
    }

    void setDiagnostics(DiagRingBuffer* diag) { diag_.store(diag, std::memory_order_release); }

    struct VbCableRepairResult {
        int endpointsInspected = 0;
        int endpointsRepaired = 0;
        HRESULT lastError = S_OK;
    };

    static void probeEndpointVolume(IMMDevice* dev, bool& outMuteKnown, bool& outMuted, bool& outVolumeKnown,
                                    float& outVolumeScalar) {
        outMuteKnown = false;
        outMuted = false;
        outVolumeKnown = false;
        outVolumeScalar = 1.0f;
        if (!dev) return;

        IAudioEndpointVolume* epVol = nullptr;
        if (SUCCEEDED(
                dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&epVol))) &&
            epVol) {
            BOOL muted = FALSE;
            float scalar = 1.0f;
            if (SUCCEEDED(epVol->GetMute(&muted))) {
                outMuteKnown = true;
                outMuted = (muted != FALSE);
            }
            if (SUCCEEDED(epVol->GetMasterVolumeLevelScalar(&scalar))) {
                outVolumeKnown = true;
                outVolumeScalar = std::clamp(scalar, 0.0f, 1.0f);
            }
            epVol->Release();
        }
    }

    void enumerateDevices(std::vector<AudioDeviceInfo>& outOutputs, std::vector<AudioDeviceInfo>& outLoopbacks,
                          bool& outVbCableFound, VbCableHealth* outHealth = nullptr) {
        outOutputs.clear();
        outLoopbacks.clear();
        outVbCableFound = false;
        VbCableHealth health;
        health.probed = true;

        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool didInit = SUCCEEDED(hrCo);

        IMMDeviceEnumerator* enumerator = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                    reinterpret_cast<void**>(&enumerator))) ||
            !enumerator) {
            if (didInit) CoUninitialize();
            health.status = classifyVbCableHealth(health);
            if (outHealth) *outHealth = health;
            return;
        }

        std::wstring defaultRenderId;
        IMMDevice* defDev = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &defDev)) && defDev) {
            defaultRenderId = getDeviceIdString(defDev);
            defDev->Release();
        }

        std::wstring defaultCaptureConsoleId;
        IMMDevice* defCapConsole = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &defCapConsole)) && defCapConsole) {
            defaultCaptureConsoleId = getDeviceIdString(defCapConsole);
            defCapConsole->Release();
        }

        std::wstring defaultCaptureCommId;
        IMMDevice* defCapComm = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eCommunications, &defCapComm)) && defCapComm) {
            defaultCaptureCommId = getDeviceIdString(defCapComm);
            defCapComm->Release();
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

                bool isVbCable =
                    containsInsensitive(info.name, L"cable input") || containsInsensitive(info.name, L"vb-audio");
                if (containsInsensitive(info.name, L"cable input")) {
                    outVbCableFound = true;
                    if (!health.inputActive) {
                        health.inputFound = true;
                        health.inputActive = true;
                        probeEndpointVolume(dev, health.inputMuteKnown, health.inputMuted, health.inputVolumeKnown,
                                            health.inputVolumeScalar);
                    }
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

        if (!health.inputActive) {
            IMMDeviceCollection* disabledRenderCol = nullptr;
            if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_DISABLED, &disabledRenderCol)) &&
                disabledRenderCol) {
                UINT count = 0;
                disabledRenderCol->GetCount(&count);
                for (UINT i = 0; i < count; ++i) {
                    IMMDevice* dev = nullptr;
                    if (FAILED(disabledRenderCol->Item(i, &dev)) || !dev) continue;
                    std::wstring name = getDeviceFriendlyName(dev);
                    dev->Release();
                    if (containsInsensitive(name, L"cable input")) {
                        health.inputFound = true;
                        health.inputActive = false;
                        break;
                    }
                }
                disabledRenderCol->Release();
            }
        }

        IMMDeviceCollection* capCol = nullptr;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE | DEVICE_STATE_DISABLED, &capCol)) &&
            capCol) {
            UINT count = 0;
            capCol->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(capCol->Item(i, &dev)) || !dev) continue;

                std::wstring name = getDeviceFriendlyName(dev);
                if (containsInsensitive(name, L"cable output")) {
                    DWORD devState = 0;
                    bool isActive = SUCCEEDED(dev->GetState(&devState)) && (devState == DEVICE_STATE_ACTIVE);
                    if (!health.outputFound || (!health.outputActive && isActive)) {
                        std::wstring id = getDeviceIdString(dev);
                        health.outputFound = true;
                        health.outputActive = isActive;
                        health.outputIsDefaultConsole =
                            isActive && !defaultCaptureConsoleId.empty() && (id == defaultCaptureConsoleId);
                        health.outputIsDefaultComm =
                            isActive && !defaultCaptureCommId.empty() && (id == defaultCaptureCommId);
                        if (isActive) {
                            probeEndpointVolume(dev, health.outputMuteKnown, health.outputMuted,
                                                health.outputVolumeKnown, health.outputVolumeScalar);
                        } else {
                            health.outputMuteKnown = false;
                            health.outputMuted = false;
                            health.outputVolumeKnown = false;
                            health.outputVolumeScalar = 1.0f;
                        }
                    }
                }
                dev->Release();
            }
            capCol->Release();
        }

        enumerator->Release();
        if (didInit) CoUninitialize();

        health.status = classifyVbCableHealth(health);
        if (outHealth) *outHealth = health;
    }

    // Explicit user-triggered repair: unmutes VB-Cable endpoints and restores near-zero volume to 100%.
    // Never called automatically in the background and isolated from the real-time WASAPI render thread.
    VbCableRepairResult repairVbCableEndpoints() {
        VbCableRepairResult result;

        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool didInit = SUCCEEDED(hrCo);

        IMMDeviceEnumerator* enumerator = nullptr;
        HRESULT hrEnum = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                          __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
        if (FAILED(hrEnum) || !enumerator) {
            result.lastError = FAILED(hrEnum) ? hrEnum : E_FAIL;
            if (didInit) CoUninitialize();
            return result;
        }

        auto repairFlow = [&](EDataFlow flow, const wchar_t* needle) {
            IMMDeviceCollection* col = nullptr;
            HRESULT hrCol = enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col);
            if (FAILED(hrCol) || !col) {
                if (FAILED(hrCol)) result.lastError = hrCol;
                return;
            }
            UINT count = 0;
            col->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(col->Item(i, &dev)) || !dev) continue;
                std::wstring name = getDeviceFriendlyName(dev);
                if (containsInsensitive(name, needle)) {
                    ++result.endpointsInspected;
                    IAudioEndpointVolume* epVol = nullptr;
                    HRESULT hrAct = dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                                  reinterpret_cast<void**>(&epVol));
                    if (SUCCEEDED(hrAct) && epVol) {
                        bool modified = false;
                        BOOL muted = FALSE;
                        if (SUCCEEDED(epVol->GetMute(&muted)) && muted != FALSE) {
                            HRESULT hrMute = epVol->SetMute(FALSE, nullptr);
                            if (SUCCEEDED(hrMute)) {
                                modified = true;
                            } else {
                                result.lastError = hrMute;
                            }
                        }
                        float scalar = 1.0f;
                        if (SUCCEEDED(epVol->GetMasterVolumeLevelScalar(&scalar)) &&
                            scalar < kVbCableLowVolumeThreshold) {
                            HRESULT hrVol = epVol->SetMasterVolumeLevelScalar(1.0f, nullptr);
                            if (SUCCEEDED(hrVol)) {
                                modified = true;
                            } else {
                                result.lastError = hrVol;
                            }
                        }
                        if (modified) {
                            ++result.endpointsRepaired;
                        }
                        epVol->Release();
                    } else if (FAILED(hrAct)) {
                        result.lastError = hrAct;
                    }
                }
                dev->Release();
            }
            col->Release();
        };

        repairFlow(eRender, L"cable input");
        repairFlow(eCapture, L"cable output");

        enumerator->Release();
        if (didInit) CoUninitialize();
        return result;
    }

    void start(const std::wstring& outputDeviceId) {
        stop();
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            outputDeviceId_ = outputDeviceId;
        }
        outputPaused_.store(outputDeviceId.empty(), std::memory_order_relaxed);
        renderActive_.store(false, std::memory_order_release);
        if (renderWakeEvent_) ResetEvent(renderWakeEvent_);
        running_.store(true);
        renderThread_ = std::thread(&WasapiAudioSystem::renderLoop, this);
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lk(notifyMtx_);
            if (activeNotifyClient_) {
                activeNotifyClient_->detachWindow();
                activeNotifyClient_->detachMonitorWakeEvent();
            }
        }
        stopMonitor();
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
        outputPaused_.store(deviceId.empty(), std::memory_order_relaxed);
        renderReopen_.store(true);
        if (renderWakeEvent_) SetEvent(renderWakeEvent_);
        monitorReopen_.store(true, std::memory_order_release);
        if (monitorWakeEvent_) SetEvent(monitorWakeEvent_);
    }

    void startMonitor() {
        std::lock_guard<std::mutex> monLk(monitorMtx_);
        stopMonitorLocked();
        bool initialSuppressed = false;
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            // Use the latest endpoint, even if it changed while startup was queued.
            initialSuppressed = shouldSuppressMonitorEndpoint(outputDeviceId_, monitorDeviceId_);
        }
        monitorRing_.clear();
        resetMonitorResampler_.store(true, std::memory_order_release);
        monitorActive_.store(false, std::memory_order_release);
        monitorSuppressed_.store(initialSuppressed, std::memory_order_release);
        monitorReopen_.store(false, std::memory_order_relaxed);
        if (monitorWakeEvent_) ResetEvent(monitorWakeEvent_);
        monitorRunning_.store(true, std::memory_order_release);
        monitorThread_ = std::thread(&WasapiAudioSystem::monitorLoop, this);
    }

    void stopMonitor() {
        std::lock_guard<std::mutex> monLk(monitorMtx_);
        stopMonitorLocked();
    }

    void setMonitorDevice(const std::wstring& deviceId) {
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            monitorDeviceId_ = deviceId;
        }
        monitorReopen_.store(true, std::memory_order_release);
        if (monitorWakeEvent_) SetEvent(monitorWakeEvent_);
    }

    bool isMonitorRunning() const { return monitorRunning_.load(std::memory_order_acquire); }

    bool isMonitorSuppressed() const { return monitorSuppressed_.load(std::memory_order_acquire); }

    bool isMonitorPlaying() const { return monitorPlaying_.load(std::memory_order_acquire); }

    bool isLoopbackReady() const { return loopbackReady_.load(std::memory_order_acquire); }

    void startLoopback(const std::wstring& loopbackDeviceId, LoopbackCallback cb) {
        std::lock_guard<std::mutex> lbLk(loopbackMtx_);
        stopLoopbackLocked();
        {
            std::lock_guard<std::mutex> lk(cfgMtx_);
            loopbackDeviceId_ = loopbackDeviceId;
            loopbackCb_ = std::move(cb);
        }
        if (loopbackWakeEvent_) ResetEvent(loopbackWakeEvent_);
        loopbackReady_.store(false, std::memory_order_release);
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

    void setBufferPreset(BufferPreset preset) {
        bufferPreset_.store(preset, std::memory_order_relaxed);
        bool wireless = lastWirelessMode_.load(std::memory_order_relaxed);
        size_t pktSamples = lastPacketSamples_.load(std::memory_order_relaxed);
        uint32_t pktRate = lastPacketSrcRate_.load(std::memory_order_relaxed);
        targetBufferMs_.store(effectiveTargetBufferMs(preset, wireless, pktSamples, pktRate),
                              std::memory_order_relaxed);
    }

    BufferPreset getBufferPreset() const { return bufferPreset_.load(std::memory_order_relaxed); }

    void setTelemetrySuppressed(bool suppressed) { telemetrySuppressed_.store(suppressed, std::memory_order_relaxed); }

    void setRoomEqConfig(bool enabled, const std::array<float, RoomEqBank::kNumBands>& gainsDb) {
        std::lock_guard<std::mutex> pushLock(pushMtx_);
        roomEq_.setEnabled(enabled);
        roomEq_.setGainsDb(gainsDb);
    }

    void setRoomCalibrationCallback(std::function<void(const RoomCalibrationResult&)> cb) {
        std::lock_guard<std::mutex> lk(labCbMtx_);
        roomCalCb_ = std::move(cb);
    }

    void startRoomSweepCalibration() {
        std::lock_guard<std::mutex> pushLock(pushMtx_);
        sweepCalibrator_.start(srcSampleRate_.load(std::memory_order_acquire));
        sweepActive_.store(sweepCalibrator_.isActive(), std::memory_order_release);
    }

    bool isRoomSweepCalibrationActive() const noexcept { return sweepActive_.load(std::memory_order_acquire); }

    bool cancelRoomSweepCalibration(RoomCalibrationFailure reason = RoomCalibrationFailure::Canceled,
                                    bool invokeCallback = true) {
        bool wasActive = false;
        {
            std::lock_guard<std::mutex> pushLock(pushMtx_);
            wasActive = sweepCalibrator_.cancel();
            sweepActive_.store(false, std::memory_order_release);
        }
        if (wasActive && invokeCallback) {
            RoomCalibrationResult res{};
            res.completed = true;
            res.ok = false;
            res.failure = reason;
            invokeRoomCalibrationCallback(res);
        }
        return wasActive;
    }

    bool pollRoomSweepTimeout() {
        if (!sweepActive_.load(std::memory_order_acquire)) {
            return false;
        }
        RoomCalibrationResult res{};
        {
            std::lock_guard<std::mutex> pushLock(pushMtx_);
            res = sweepCalibrator_.checkTimeout();
            sweepActive_.store(sweepCalibrator_.isActive(), std::memory_order_release);
        }
        if (res.completed) {
            invokeRoomCalibrationCallback(res);
            return true;
        }
        return false;
    }

    DropoutStats dropoutTotals() const { return {ring_.overflowDrops(), resampler_.underruns()}; }

    void resetDropoutStats() {
        std::lock_guard<std::mutex> lk(telemetryMtx_);
        dropoutTracker_.reset(ring_.overflowDrops(), resampler_.underruns());
    }

    DropoutStats sampleDropoutStats(uint64_t nowMs) {
        std::lock_guard<std::mutex> lk(telemetryMtx_);
        return dropoutTracker_.update(nowMs, ring_.overflowDrops(), resampler_.underruns());
    }

    // Feed incoming watch mic PCM16 mono into WASAPI output & optional monitor ring buffers (zero allocations)
    void pushWatchMicPcm(const int16_t* pcm, size_t samples, uint32_t srcRate, bool isWirelessMode, float boost,
                         NoiseSuppressionMode noiseMode, float& outMicLevel, MicMeterSample* outMeter = nullptr,
                         float rnnoiseStrength = 1.0f, float gateThreshold = 0.015f, bool wifiMicOnly = false) {
        if (samples == 0) {
            if (outMeter) *outMeter = MicMeterSample{};
            return;
        }
        if (samples > 2048) samples = 2048;

        // Serialize producer-side access to denoiser_, scratch buffers, and SPSC ring writes
        // (e.g. during Auto-mode USB preemption of Wi-Fi where two loops may briefly overlap).
        RoomCalibrationResult calRes{};
        {
            std::lock_guard<std::mutex> pushLock(pushMtx_);

            denoiser_.setWifiMicOnly(wifiMicOnly && srcRate == RnnoiseDenoiser::kWirelessRate);
            if (resetDenoiser_.exchange(false, std::memory_order_acq_rel)) {
                denoiser_.reset();
                gateGain_ = 1.0f;
            }

            bool sweepActive = sweepCalibrator_.isActive();
            if (sweepActive) {
                calRes = sweepCalibrator_.feedPcm16(pcm, samples, srcRate);
                sweepActive = sweepCalibrator_.isActive();
                sweepActive_.store(sweepActive, std::memory_order_release);
                if (calRes.completed && calRes.ok) {
                    roomEq_.setGainsDb(calRes.gainsDb);
                    roomEq_.setEnabled(true);
                }
            } else {
                sweepActive_.store(false, std::memory_order_release);
            }

            const uint32_t expectedRate = effectiveMicRingSampleRate(srcRate, noiseMode, &denoiser_);
            srcSampleRate_.store(expectedRate, std::memory_order_release);
            if (expectedRate != lastEffectiveRate_) {
                ring_.clear();
                resetResampler_.store(true, std::memory_order_release);
                monitorRing_.clear();
                resetMonitorResampler_.store(true, std::memory_order_release);
                denoiser_.reset();
                roomEq_.resetState();
                lastEffectiveRate_ = expectedRate;
            }

            BufferPreset preset = bufferPreset_.load(std::memory_order_relaxed);
            lastWirelessMode_.store(isWirelessMode, std::memory_order_relaxed);
            size_t deliverySamples = samples;
            const auto now = std::chrono::steady_clock::now().time_since_epoch();
            const auto nowUs = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
            if (isWirelessMode || preset != BufferPreset::Balanced) {
                usbCadence_.reset();
            } else {
                deliverySamples = usbCadence_.observe(samples, srcRate, nowUs);
            }
            lastPacketSamples_.store(samples, std::memory_order_relaxed);
            lastPacketSrcRate_.store(srcRate, std::memory_order_relaxed);
            float targetMs =
                effectiveTargetBufferMs(preset, isWirelessMode, deliverySamples, srcRate, deliverySamples > samples);
            const bool wifiDesktop = wifiMicOnly && preset == BufferPreset::Balanced &&
                                     srcRate == RnnoiseDenoiser::kWirelessRate && samples == 320;
            const bool pairedUsb = deliverySamples > samples;
            if (pairedUsb) batchedUsbSession_ = true;
            if (wifiDesktop || pairedUsb) {
                targetMs = packetReserve_.observe(targetMs, nowUs);
            } else {
                packetReserve_.reset();
            }
            targetMs = desktopRenderTargetMs(targetMs, pairedUsb, wifiDesktop);
            targetBufferMs_.store(targetMs, std::memory_order_relaxed);

            // Mute VB-Cable output during the 0.6s calibration sweep so sweep tones never leak into voice calls
            bool pushToPrimary = !sweepActive && !outputPaused_.load(std::memory_order_relaxed);
            bool teeToMonitor = !sweepActive && monitorRunning_.load(std::memory_order_acquire) &&
                                !monitorSuppressed_.load(std::memory_order_acquire);
            uint32_t effectiveRate = expectedRate;
            processAndTeeWatchMicPcm(pcm, samples, srcRate, isWirelessMode, boost, noiseMode, gateGain_, pushScratch_,
                                     ring_, monitorRing_, teeToMonitor, outMicLevel, preset, pushToPrimary, &denoiser_,
                                     &effectiveRate, &roomEq_, outMeter, rnnoiseStrength, gateThreshold,
                                     batchedUsbSession_);
            if (effectiveRate != expectedRate) {
                srcSampleRate_.store(effectiveRate, std::memory_order_release);
                resetResampler_.store(true, std::memory_order_release);
                resetMonitorResampler_.store(true, std::memory_order_release);
                lastEffectiveRate_ = effectiveRate;
            }
            if (pushToPrimary && ring_.available() > 0) {
                // Full fence pairs with renderLoop's park teardown fence so a concurrent push never misses a wake.
                std::atomic_thread_fence(std::memory_order_seq_cst);
                if (!renderActive_.exchange(true, std::memory_order_acq_rel)) {
                    if (renderWakeEvent_) SetEvent(renderWakeEvent_);
                }
            }
            if (teeToMonitor && monitorRing_.available() > 0) {
                // Full fence pairs with monitorLoop's park teardown fence so a concurrent push never misses a wake.
                std::atomic_thread_fence(std::memory_order_seq_cst);
                if (!monitorActive_.exchange(true, std::memory_order_acq_rel)) {
                    if (monitorWakeEvent_) SetEvent(monitorWakeEvent_);
                }
            }
        }

        if (calRes.completed) {
            invokeRoomCalibrationCallback(calRes);
        }
    }

    void resetNoiseSuppressor() { resetDenoiser_.store(true, std::memory_order_release); }

    void clearMicBuffer() {
        std::lock_guard<std::mutex> pushLock(pushMtx_);
        usbCadence_.reset();
        packetReserve_.reset();
        batchedUsbSession_ = false;
        ring_.clear();
        resetResampler_.store(true, std::memory_order_release);
        monitorRing_.clear();
        resetMonitorResampler_.store(true, std::memory_order_release);
        denoiser_.reset();
        gateGain_ = 1.0f;
        resetDenoiser_.store(false, std::memory_order_release);
    }

    float getBufferMs() const { return lastBufferMs_.load(std::memory_order_relaxed); }
    bool isOutputPaused() const { return outputPaused_.load(std::memory_order_relaxed); }

    std::atomic<float> speakerGain{1.0f};
    std::atomic<float> monitorGain{1.0f};

private:
    static bool isFloatFormat(const WAVEFORMATEX* wf) {
        if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
            static constexpr GUID kSubtypeIeeeFloat = {
                0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
            auto* wfe = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
            return IsEqualGUID(wfe->SubFormat, kSubtypeIeeeFloat) != 0;
        }
        return false;
    }

    void recordDiag(DiagSeverity sev, const std::wstring& subsystem, const std::wstring& code,
                    const std::wstring& message, uint64_t minIntervalMs = 0ULL) {
        if (DiagRingBuffer* d = diag_.load(std::memory_order_acquire)) {
            d->record(sev, subsystem, code, message, minIntervalMs);
        }
    }

    void clearDiagError(const std::wstring& subsystem) {
        if (DiagRingBuffer* d = diag_.load(std::memory_order_acquire)) {
            d->clearActiveErrorForSubsystem(subsystem);
        }
    }

    struct WasapiEndpoint {
        IMMDeviceEnumerator* enumerator = nullptr;
        IMMDevice* device = nullptr;
        IAudioClient* audioClient = nullptr;
        WAVEFORMATEX* mixFormat = nullptr;
    };

    static bool openRenderEndpoint(const std::wstring& devId, bool allowDefaultFallback, WasapiEndpoint& out,
                                   HRESULT& outHr, const wchar_t*& outFailStep) {
        outFailStep = L"CoCreateInstance";
        outHr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                 reinterpret_cast<void**>(&out.enumerator));
        if (FAILED(outHr) || !out.enumerator) {
            return false;
        }
        if (devId.empty()) {
            if (!allowDefaultFallback) {
                outFailStep = L"GetDevice";
                outHr = E_INVALIDARG;
                return false;
            }
            outFailStep = L"GetDefaultAudioEndpoint";
            outHr = out.enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &out.device);
        } else {
            outFailStep = L"GetDevice";
            outHr = out.enumerator->GetDevice(devId.c_str(), &out.device);
        }
        if (FAILED(outHr) || !out.device) {
            return false;
        }
        outFailStep = L"Activate";
        outHr = out.device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                     reinterpret_cast<void**>(&out.audioClient));
        if (FAILED(outHr) || !out.audioClient) {
            return false;
        }
        outFailStep = L"GetMixFormat";
        outHr = out.audioClient->GetMixFormat(&out.mixFormat);
        if (FAILED(outHr) || !out.mixFormat) {
            return false;
        }
        return true;
    }

    template <typename ServiceClient> static void releaseEndpoint(WasapiEndpoint& ep, ServiceClient*& serviceClient) {
        if (ep.mixFormat) {
            CoTaskMemFree(ep.mixFormat);
            ep.mixFormat = nullptr;
        }
        if (serviceClient) {
            serviceClient->Release();
            serviceClient = nullptr;
        }
        if (ep.audioClient) {
            ep.audioClient->Release();
            ep.audioClient = nullptr;
        }
        if (ep.device) {
            ep.device->Release();
            ep.device = nullptr;
        }
        if (ep.enumerator) {
            ep.enumerator->Release();
            ep.enumerator = nullptr;
        }
    }

    static bool initEventRenderClient(const WasapiEndpoint& ep, HANDLE eventHandle, bool resetEventBeforeInit,
                                      IAudioRenderClient*& outRenderClient, HRESULT& outHr,
                                      const wchar_t*& outFailStep) {
        if (!ep.audioClient || !ep.mixFormat) {
            outFailStep = L"Initialize";
            outHr = E_POINTER;
            return false;
        }
        if (!eventHandle) {
            outFailStep = L"SetEventHandle";
            outHr = E_HANDLE;
            return false;
        }
        if (resetEventBeforeInit) {
            ResetEvent(eventHandle);
        }
        REFERENCE_TIME defPeriod = 0;
        REFERENCE_TIME minPeriod = 0;
        ep.audioClient->GetDevicePeriod(&defPeriod, &minPeriod);
        REFERENCE_TIME bufDur = (minPeriod > 0) ? minPeriod : 100000; // ~10ms low-latency shared
        outFailStep = L"Initialize";
        outHr = ep.audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, bufDur, 0,
                                           ep.mixFormat, nullptr);
        if (FAILED(outHr)) {
            // Fallback to default period if driver requires exact default
            outHr = ep.audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, defPeriod,
                                               0, ep.mixFormat, nullptr);
        }
        if (FAILED(outHr)) {
            return false;
        }
        outFailStep = L"SetEventHandle";
        outHr = ep.audioClient->SetEventHandle(eventHandle);
        if (FAILED(outHr)) {
            return false;
        }
        outFailStep = L"GetService";
        outHr = ep.audioClient->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&outRenderClient));
        if (FAILED(outHr) || !outRenderClient) {
            if (SUCCEEDED(outHr)) {
                outHr = E_POINTER;
            }
            return false;
        }
        outFailStep = L"Start";
        outHr = ep.audioClient->Start();
        return SUCCEEDED(outHr);
    }

    void renderLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);

        // Register IMMNotificationClient on a dedicated MTA IMMDeviceEnumerator
        notifyRegistered_.store(false, std::memory_order_release);
        IMMDeviceEnumerator* notifyEnum = nullptr;
        AudioDeviceNotificationClient* notifyClient = nullptr;
        {
            HWND targetHwnd = nullptr;
            UINT targetMsg = 0;
            {
                std::lock_guard<std::mutex> lk(notifyMtx_);
                targetHwnd = notifyHwnd_.load(std::memory_order_acquire);
                targetMsg = audioDevicesChangedMsg_;
            }
            if (running_.load() && ((targetHwnd && targetMsg != 0) || monitorWakeEvent_)) {
                if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                               __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&notifyEnum))) &&
                    notifyEnum) {
                    notifyClient = new AudioDeviceNotificationClient(targetHwnd, targetMsg, monitorWakeEvent_);
                    if (SUCCEEDED(notifyEnum->RegisterEndpointNotificationCallback(notifyClient))) {
                        std::lock_guard<std::mutex> lk(notifyMtx_);
                        activeNotifyClient_ = notifyClient;
                        notifyRegistered_.store(true, std::memory_order_release);
                        if (!running_.load()) {
                            notifyClient->detachWindow();
                            notifyClient->detachMonitorWakeEvent();
                        } else if (!notifyHwnd_.load(std::memory_order_acquire)) {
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
        float monoBuf[4096];
        bool hadRenderError = false;

        while (running_.load()) {
            renderReopen_.store(false);
            std::wstring devId;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                devId = outputDeviceId_;
            }

            if (devId.empty()) {
                outputPaused_.store(true, std::memory_order_relaxed);
                lastBufferMs_.store(0.0f, std::memory_order_relaxed);
                renderActive_.store(false, std::memory_order_release);
                clearDiagError(L"WASAPI_RENDER");
                ring_.clear();
                while (running_.load() && !renderReopen_.load()) {
                    const auto idleDecision = evaluateRenderIdleAction(false, false, false, false, 0ULL, 0ULL);
                    const DWORD waitMs =
                        (idleDecision.waitMs == kInfiniteWaitMs) ? INFINITE : static_cast<DWORD>(idleDecision.waitMs);
                    if (wakeEvt) {
                        WaitForSingleObject(wakeEvt, waitMs);
                    } else {
                        Sleep(250);
                    }
                }
                // Clear again right on exit so no stale buffered audio plays on resume
                ring_.clear();
                resetResampler_.store(true, std::memory_order_release);
                continue;
            }
            outputPaused_.store(false, std::memory_order_relaxed);

            if (!renderActive_.load(std::memory_order_acquire)) {
                if (ring_.available() > 0) {
                    renderActive_.store(true, std::memory_order_release);
                } else {
                    lastBufferMs_.store(0.0f, std::memory_order_relaxed);
                    while (running_.load() && !renderReopen_.load() && !renderActive_.load(std::memory_order_acquire)) {
                        if (ring_.available() > 0) {
                            renderActive_.store(true, std::memory_order_release);
                            break;
                        }
                        const auto parkDecision = evaluateRenderIdleAction(true, false, false, false, 0ULL, 0ULL);
                        const DWORD waitMs = (parkDecision.waitMs == kInfiniteWaitMs)
                                                 ? INFINITE
                                                 : static_cast<DWORD>(parkDecision.waitMs);
                        if (wakeEvt) {
                            WaitForSingleObject(wakeEvt, waitMs);
                        } else {
                            Sleep(250);
                        }
                    }
                    continue;
                }
            }

            WasapiEndpoint ep;
            IAudioRenderClient* rc = nullptr;

            bool ok = false;
            HRESULT hr = E_FAIL;
            const wchar_t* failStep = L"CoCreateInstance";
            if (openRenderEndpoint(devId, false, ep, hr, failStep)) {
                ok = initEventRenderClient(ep, wakeEvt, /*resetEventBeforeInit=*/false, rc, hr, failStep);
            }

            if (ok) {
                DWORD taskIdx = 0;
                HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

                if (hadRenderError) {
                    recordDiag(DiagSeverity::Info, L"WASAPI_RENDER", L"WASAPI_RENDER_RECOVERED",
                               L"Render audio stream recovered");
                    hadRenderError = false;
                }
                clearDiagError(L"WASAPI_RENDER");

                UINT32 bufFrames = 0;
                ep.audioClient->GetBufferSize(&bufFrames);
                uint32_t dstRate = ep.mixFormat->nSamplesPerSec;
                uint16_t dstCh = ep.mixFormat->nChannels;
                bool useFloat = isFloatFormat(ep.mixFormat);
                resampler_.reset();

                HRESULT loopErr = S_OK;
                const wchar_t* loopStep = nullptr;
                RenderIdleTracker idleTracker;
                bool parkedDueToIdle = false;

                while (running_.load() && !renderReopen_.load()) {
                    const uint64_t nowBeforeWaitMs = static_cast<uint64_t>(GetTickCount64());
                    const auto preSnap = ring_.readSnapshot();
                    const auto preWaitDecision = idleTracker.evaluateBeforeWait(preSnap.available, preSnap.writePos(),
                                                                                resampler_.isPrimed(), nowBeforeWaitMs);
                    if (preWaitDecision.shouldDiscardStale) {
                        ring_.commitRead(preWaitDecision.discardUpToPos);
                        const auto remSnap = ring_.readSnapshot();
                        if (remSnap.available > 0) {
                            idleTracker.resetAfterFreshAudio(nowBeforeWaitMs, remSnap.available, remSnap.writePos());
                        } else {
                            parkedDueToIdle = true;
                            break;
                        }
                    } else if (preWaitDecision.shouldPark) {
                        parkedDueToIdle = true;
                        break;
                    }

                    const DWORD waitTimeout =
                        (preWaitDecision.waitMs == kInfiniteWaitMs) ? 60u : static_cast<DWORD>(preWaitDecision.waitMs);
                    DWORD waitRes = WaitForSingleObject(wakeEvt, waitTimeout);
                    if (!running_.load() || renderReopen_.load()) break;
                    if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) break;

                    if (resetResampler_.exchange(false, std::memory_order_acq_rel)) {
                        resampler_.reset();
                    }

                    UINT32 padding = 0;
                    HRESULT hrPad = ep.audioClient->GetCurrentPadding(&padding);
                    if (FAILED(hrPad)) {
                        loopErr = hrPad;
                        loopStep = L"GetCurrentPadding";
                        break;
                    }
                    UINT32 avail = (bufFrames > padding) ? (bufFrames - padding) : 0;
                    if (avail == 0) {
                        const uint64_t nowMs = static_cast<uint64_t>(GetTickCount64());
                        const auto zeroSnap = ring_.readSnapshot();
                        idleTracker.onZeroAvailableFrames(zeroSnap.available, zeroSnap.writePos(),
                                                          resampler_.isPrimed(), nowMs);
                        continue;
                    }
                    if (avail > 4096) avail = 4096;

                    BYTE* pData = nullptr;
                    HRESULT hrBuf = rc->GetBuffer(avail, &pData);
                    if (FAILED(hrBuf) || !pData) {
                        loopErr = FAILED(hrBuf) ? hrBuf : E_POINTER;
                        loopStep = L"GetBuffer";
                        break;
                    }

                    uint32_t srcRate = srcSampleRate_.load(std::memory_order_acquire);
                    float tgtMs = targetBufferMs_.load(std::memory_order_relaxed);
                    bool countUnderruns = !telemetrySuppressed_.load(std::memory_order_relaxed);
                    const bool fullPrime =
                        bufferPreset_.load(std::memory_order_relaxed) == BufferPreset::Balanced && tgtMs > 45.0f;
                    bool pullSilent = false;
                    float curMs = resampler_.pull(ring_, monoBuf, avail, srcRate, dstRate, tgtMs, countUnderruns,
                                                  fullPrime, &pullSilent);
                    lastBufferMs_.store(curMs, std::memory_order_relaxed);

                    HRESULT hrRel = S_OK;
                    if (pullSilent) {
                        hrRel = rc->ReleaseBuffer(avail, AUDCLNT_BUFFERFLAGS_SILENT);
                    } else {
                        writeMonoFramesToRenderBuffer(monoBuf, avail, pData, dstCh, useFloat);
                        hrRel = rc->ReleaseBuffer(avail, 0);
                    }
                    if (FAILED(hrRel)) {
                        loopErr = hrRel;
                        loopStep = L"ReleaseBuffer";
                        break;
                    }

                    const uint64_t nowMs = static_cast<uint64_t>(GetTickCount64());
                    const auto postSnap = ring_.readSnapshot();
                    const auto postPullDecision = idleTracker.onPullCompleted(postSnap.available, postSnap.writePos(),
                                                                              resampler_.isPrimed(), pullSilent, nowMs);
                    if (postPullDecision.shouldDiscardStale) {
                        ring_.commitRead(postPullDecision.discardUpToPos);
                        const auto remSnap = ring_.readSnapshot();
                        if (remSnap.available > 0) {
                            idleTracker.resetAfterFreshAudio(nowMs, remSnap.available, remSnap.writePos());
                        } else {
                            parkedDueToIdle = true;
                            break;
                        }
                    } else if (postPullDecision.shouldPark) {
                        parkedDueToIdle = true;
                        break;
                    }
                }
                ep.audioClient->Stop();
                releaseEndpoint(ep, rc);
                if (mmcss) {
                    AvRevertMmThreadCharacteristics(mmcss);
                    mmcss = nullptr;
                }
                if (parkedDueToIdle) {
                    lastBufferMs_.store(0.0f, std::memory_order_relaxed);
                    renderActive_.store(false, std::memory_order_release);
                    std::atomic_thread_fence(std::memory_order_seq_cst);
                    if (ring_.available() > 0) {
                        renderActive_.store(true, std::memory_order_release);
                    }
                }
                if (FAILED(loopErr) && running_.load() && !renderReopen_.load()) {
                    hadRenderError = true;
                    recordDiag(DiagSeverity::Error, L"WASAPI_RENDER", L"WASAPI_RENDER_ERR",
                               std::wstring(loopStep ? loopStep : L"Render") + L" hr=" +
                                   formatHresultHex(static_cast<uint32_t>(loopErr)),
                               DiagRingBuffer::kDefaultRetryCooldownMs);
                }
            } else {
                if (running_.load() && !renderReopen_.load()) {
                    hadRenderError = true;
                    HRESULT hrFail = FAILED(hr) ? hr : E_FAIL;
                    recordDiag(DiagSeverity::Error, L"WASAPI_RENDER", L"WASAPI_OPEN_FAIL",
                               std::wstring(failStep) + L" hr=" + formatHresultHex(static_cast<uint32_t>(hrFail)),
                               DiagRingBuffer::kDefaultRetryCooldownMs);
                }
                if (wakeEvt) {
                    WaitForSingleObject(wakeEvt, 500);
                } else {
                    Sleep(500);
                }
            }

            releaseEndpoint(ep, rc);
        }

        notifyRegistered_.store(false, std::memory_order_release);
        if (notifyClient) {
            {
                std::lock_guard<std::mutex> lk(notifyMtx_);
                if (activeNotifyClient_ == notifyClient) {
                    activeNotifyClient_ = nullptr;
                }
            }
            notifyClient->detachWindow();
            notifyClient->detachMonitorWakeEvent();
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

        CoUninitialize();
    }

    void loopbackLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DWORD taskIdx = 0;
        HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);
        HANDLE captureEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE pollTimer = nullptr;

        AntiAliasDownsampler downsampler;
        static constexpr size_t kPcm16kBufCap = 4096;
        float monoIn[4096];
        int16_t pcm16kBuf[kPcm16kBufCap];
        bool hadLoopbackError = false;

        while (loopbackRunning_.load()) {
            loopbackReopen_.store(false);
            std::wstring devId;
            LoopbackCallback cb;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                devId = loopbackDeviceId_;
                cb = loopbackCb_;
            }

            WasapiEndpoint ep;
            IAudioCaptureClient* cc = nullptr;

            bool ok = false;
            bool useEventDriven = false;
            HRESULT hr = E_FAIL;
            const wchar_t* failStep = L"CoCreateInstance";
            if (openRenderEndpoint(devId, true, ep, hr, failStep)) {
                constexpr REFERENCE_TIME kLoopbackBufDur = 500000; // 50ms shared loopback buffer
                failStep = L"Initialize";
                HRESULT hrInit = E_FAIL;
                if (captureEvt) {
                    ResetEvent(captureEvt);
                    hrInit = ep.audioClient->Initialize(
                        AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                        kLoopbackBufDur, 0, ep.mixFormat, nullptr);
                    if (SUCCEEDED(hrInit)) {
                        failStep = L"SetEventHandle";
                        hrInit = ep.audioClient->SetEventHandle(captureEvt);
                        if (SUCCEEDED(hrInit)) {
                            useEventDriven = true;
                        }
                    }
                }
                if (FAILED(hrInit)) {
                    // Fallback for drivers rejecting loopback event callbacks:
                    // re-activate a fresh IAudioClient and use high-res waitable timer polling.
                    ep.audioClient->Release();
                    ep.audioClient = nullptr;
                    failStep = L"ActivateFallback";
                    hrInit = ep.device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                                 reinterpret_cast<void**>(&ep.audioClient));
                    if (SUCCEEDED(hrInit) && ep.audioClient) {
                        failStep = L"InitializeFallback";
                        hrInit = ep.audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                                            kLoopbackBufDur, 0, ep.mixFormat, nullptr);
                    }
                }
                hr = hrInit;
                if (SUCCEEDED(hr) && ep.audioClient) {
                    failStep = L"GetService";
                    hr = ep.audioClient->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&cc));
                }
                if (SUCCEEDED(hr) && cc) {
                    failStep = L"Start";
                    hr = ep.audioClient->Start();
                    ok = SUCCEEDED(hr);
                }
            }

            if (ok) {
                if (hadLoopbackError) {
                    recordDiag(DiagSeverity::Info, L"WASAPI_LOOPBACK", L"WASAPI_LOOPBACK_RECOVERED",
                               L"Loopback capture stream recovered");
                    hadLoopbackError = false;
                }
                clearDiagError(L"WASAPI_LOOPBACK");

                if (!useEventDriven && !pollTimer) {
                    pollTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                       TIMER_ALL_ACCESS);
                    if (!pollTimer) {
                        pollTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
                    }
                }

                uint32_t srcRate = ep.mixFormat->nSamplesPerSec;
                uint16_t srcCh = ep.mixFormat->nChannels;
                bool useFloat = isFloatFormat(ep.mixFormat);
                downsampler.reset();
                size_t pcmAccum = 0;
                ULONGLONG lastEmitTick = GetTickCount64();

                HRESULT loopErr = S_OK;
                const wchar_t* loopStep = nullptr;
                loopbackReady_.store(true, std::memory_order_release);

                while (loopbackRunning_.load() && !loopbackReopen_.load()) {
                    UINT32 pktLen = 0;
                    HRESULT hrNext = cc->GetNextPacketSize(&pktLen);
                    if (FAILED(hrNext)) {
                        loopErr = hrNext;
                        loopStep = L"GetNextPacketSize";
                        break;
                    }
                    if (pktLen == 0) {
                        ULONGLONG now = GetTickCount64();
                        if (now - lastEmitTick >= 140 && cb) {
                            lastEmitTick = now;
                            cb(nullptr, 0, 0.0f);
                        }

                        if (useEventDriven) {
                            if (loopbackWakeEvent_) {
                                HANDLE handles[2] = {loopbackWakeEvent_, captureEvt};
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
                            dueTime.QuadPart = -50000LL; // 5ms relative wait
                            if (SetWaitableTimer(pollTimer, &dueTime, 0, nullptr, nullptr, FALSE)) {
                                if (loopbackWakeEvent_) {
                                    HANDLE handles[2] = {loopbackWakeEvent_, pollTimer};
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
                    HRESULT hrBuf = cc->GetBuffer(&pData, &numFrames, &flags, nullptr, nullptr);
                    if (FAILED(hrBuf)) {
                        loopErr = hrBuf;
                        loopStep = L"GetBuffer";
                        break;
                    }

                    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !pData) {
                        cc->ReleaseBuffer(numFrames);
                        ULONGLONG now = GetTickCount64();
                        if (now - lastEmitTick >= 140 && cb) {
                            lastEmitTick = now;
                            cb(nullptr, 0, 0.0f);
                        }
                        continue;
                    }

                    const float spkGain = speakerGain.load(std::memory_order_relaxed);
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
                                for (uint16_t c = 0; c < mixCh; ++c)
                                    sum += static_cast<float>(src[f * srcCh + c]) / 32768.0f;
                                monoIn[f] = sum / static_cast<float>(mixCh);
                            }
                        }

                        if (pcmAccum < kPcm16kBufCap) {
                            size_t produced = downsampler.process(monoIn, chunk, srcRate, pcm16kBuf + pcmAccum,
                                                                  kPcm16kBufCap - pcmAccum, 16000, spkGain);
                            pcmAccum += produced;
                        }
                        offset += chunk;
                    }
                    cc->ReleaseBuffer(numFrames);

                    // Emit exact 20ms (320-sample) 16kHz frames after releasing the WASAPI capture buffer
                    while (pcmAccum >= 320) {
                        float sumSq = 0.0f;
                        for (size_t k = 0; k < 320; ++k) {
                            float v = static_cast<float>(pcm16kBuf[k]) / 32768.0f;
                            sumSq += v * v;
                        }
                        if (cb) {
                            float rms = std::sqrt(sumSq / 320.0f);
                            cb(pcm16kBuf, 320, rms);
                        }
                        lastEmitTick = GetTickCount64();

                        pcmAccum -= 320;
                        if (pcmAccum > 0) {
                            std::memmove(pcm16kBuf, pcm16kBuf + 320, pcmAccum * sizeof(int16_t));
                        }
                    }
                }
                loopbackReady_.store(false, std::memory_order_release);
                ep.audioClient->Stop();
                if (FAILED(loopErr) && loopbackRunning_.load() && !loopbackReopen_.load()) {
                    hadLoopbackError = true;
                    recordDiag(DiagSeverity::Error, L"WASAPI_LOOPBACK", L"WASAPI_LOOPBACK_ERR",
                               std::wstring(loopStep ? loopStep : L"Loopback") + L" hr=" +
                                   formatHresultHex(static_cast<uint32_t>(loopErr)),
                               DiagRingBuffer::kDefaultRetryCooldownMs);
                }
            } else {
                loopbackReady_.store(false, std::memory_order_release);
                if (loopbackRunning_.load() && !loopbackReopen_.load()) {
                    hadLoopbackError = true;
                    HRESULT hrFail = FAILED(hr) ? hr : E_FAIL;
                    recordDiag(DiagSeverity::Error, L"WASAPI_LOOPBACK", L"WASAPI_LOOPBACK_OPEN_FAIL",
                               std::wstring(failStep) + L" hr=" + formatHresultHex(static_cast<uint32_t>(hrFail)),
                               DiagRingBuffer::kDefaultRetryCooldownMs);
                }
                if (loopbackWakeEvent_) {
                    WaitForSingleObject(loopbackWakeEvent_, 400);
                } else {
                    Sleep(400);
                }
            }

            releaseEndpoint(ep, cc);
        }

        if (pollTimer) CloseHandle(pollTimer);
        if (captureEvt) CloseHandle(captureEvt);
        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
        CoUninitialize();
    }

    void monitorLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        HANDLE renderEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);

        IMMDeviceEnumerator* monitorEnum = nullptr;
        HRESULT hrEnum = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                          __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&monitorEnum));
        if (FAILED(hrEnum)) {
            monitorEnum = nullptr;
        }

        DriftResampler resampler;
        float monoBuf[4096];
        bool hadMonitorError = false;

        while (monitorRunning_.load(std::memory_order_acquire)) {
            monitorReopen_.store(false, std::memory_order_relaxed);
            std::wstring outId;
            std::wstring monId;
            {
                std::lock_guard<std::mutex> lk(cfgMtx_);
                outId = outputDeviceId_;
                monId = monitorDeviceId_;
            }

            WasapiEndpoint ep;
            IAudioRenderClient* rc = nullptr;

            bool suppressed = false;
            bool ok = false;
            HRESULT hr = FAILED(hrEnum) ? hrEnum : E_FAIL;
            const wchar_t* failStep = L"CoCreateInstance";
            if (monitorEnum) {
                std::wstring defaultRenderId;
                IMMDevice* defDev = nullptr;
                if (SUCCEEDED(monitorEnum->GetDefaultAudioEndpoint(eRender, eConsole, &defDev)) && defDev) {
                    defaultRenderId = getDeviceIdString(defDev);
                    defDev->Release();
                }

                suppressed = shouldSuppressMonitorEndpoint(outId, monId, defaultRenderId);
                if (suppressed) {
                    monitorPlaying_.store(false, std::memory_order_release);
                    monitorSuppressed_.store(true, std::memory_order_release);
                    monitorActive_.store(false, std::memory_order_release);
                    monitorRing_.clear();
                    resetMonitorResampler_.store(true, std::memory_order_release);
                } else {
                    if (monitorSuppressed_.exchange(false, std::memory_order_acq_rel)) {
                        monitorRing_.clear();
                        resetMonitorResampler_.store(true, std::memory_order_release);
                    }
                    if (!monitorActive_.load(std::memory_order_acquire)) {
                        if (monitorRing_.available() > 0) {
                            monitorActive_.store(true, std::memory_order_release);
                        } else {
                            monitorPlaying_.store(false, std::memory_order_release);
                            if (!monitorRunning_.load(std::memory_order_acquire)) break;
                            if (monitorReopen_.load(std::memory_order_acquire)) continue;
                            const auto parkDecision = evaluateRenderIdleAction(true, false, false, false, 0ULL, 0ULL);
                            const DWORD waitMs = (parkDecision.waitMs == kInfiniteWaitMs)
                                                     ? INFINITE
                                                     : static_cast<DWORD>(parkDecision.waitMs);
                            if (monitorWakeEvent_) {
                                WaitForSingleObject(monitorWakeEvent_, waitMs);
                            } else {
                                Sleep(250);
                            }
                            continue;
                        }
                    }
                    if (openRenderEndpoint(monId, true, ep, hr, failStep)) {
                        ok = initEventRenderClient(ep, renderEvt, /*resetEventBeforeInit=*/true, rc, hr, failStep);
                    }
                }
            }

            if (suppressed) {
                monitorPlaying_.store(false, std::memory_order_release);
                hadMonitorError = false;
                clearDiagError(L"WASAPI_MONITOR");
                releaseEndpoint(ep, rc);
                if (!monitorRunning_.load(std::memory_order_acquire)) break;
                if (monitorWakeEvent_) {
                    const DWORD waitMs = notifyRegistered_.load(std::memory_order_acquire) ? INFINITE : 2000u;
                    WaitForSingleObject(monitorWakeEvent_, waitMs);
                } else {
                    Sleep(200);
                }
                continue;
            }

            if (ok) {
                DWORD taskIdx = 0;
                HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);

                monitorPlaying_.store(true, std::memory_order_release);
                if (hadMonitorError) {
                    recordDiag(DiagSeverity::Info, L"WASAPI_MONITOR", L"WASAPI_MONITOR_RECOVERED",
                               L"Monitor playback stream recovered");
                    hadMonitorError = false;
                }
                clearDiagError(L"WASAPI_MONITOR");
                UINT32 bufFrames = 0;
                ep.audioClient->GetBufferSize(&bufFrames);
                uint32_t dstRate = ep.mixFormat->nSamplesPerSec;
                uint16_t dstCh = ep.mixFormat->nChannels;
                bool useFloat = isFloatFormat(ep.mixFormat);
                resampler.reset();

                RenderIdleTracker idleTracker;
                bool parkedDueToIdle = false;

                while (monitorRunning_.load(std::memory_order_acquire) &&
                       !monitorReopen_.load(std::memory_order_acquire)) {
                    const uint64_t nowBeforeWaitMs = static_cast<uint64_t>(GetTickCount64());
                    const auto preSnap = monitorRing_.readSnapshot();
                    const auto preWaitDecision = idleTracker.evaluateBeforeWait(preSnap.available, preSnap.writePos(),
                                                                                resampler.isPrimed(), nowBeforeWaitMs);
                    if (preWaitDecision.shouldDiscardStale) {
                        monitorRing_.commitRead(preWaitDecision.discardUpToPos);
                        const auto remSnap = monitorRing_.readSnapshot();
                        if (remSnap.available > 0) {
                            idleTracker.resetAfterFreshAudio(nowBeforeWaitMs, remSnap.available, remSnap.writePos());
                        } else {
                            parkedDueToIdle = true;
                            break;
                        }
                    } else if (preWaitDecision.shouldPark) {
                        parkedDueToIdle = true;
                        break;
                    }

                    const DWORD waitTimeout =
                        (preWaitDecision.waitMs == kInfiniteWaitMs) ? 60u : static_cast<DWORD>(preWaitDecision.waitMs);
                    if (monitorWakeEvent_) {
                        HANDLE handles[2] = {monitorWakeEvent_, renderEvt};
                        DWORD waitRes = WaitForMultipleObjects(2, handles, FALSE, waitTimeout);
                        if (!monitorRunning_.load(std::memory_order_acquire) ||
                            monitorReopen_.load(std::memory_order_acquire))
                            break;
                        if (waitRes == WAIT_OBJECT_0) continue;
                        if (waitRes != WAIT_OBJECT_0 + 1 && waitRes != WAIT_TIMEOUT) break;
                    } else {
                        DWORD waitRes = WaitForSingleObject(renderEvt, waitTimeout);
                        if (!monitorRunning_.load(std::memory_order_acquire) ||
                            monitorReopen_.load(std::memory_order_acquire))
                            break;
                        if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) break;
                    }

                    if (resetMonitorResampler_.exchange(false, std::memory_order_acq_rel)) {
                        resampler.reset();
                    }

                    UINT32 padding = 0;
                    if (FAILED(ep.audioClient->GetCurrentPadding(&padding))) break;
                    UINT32 avail = (bufFrames > padding) ? (bufFrames - padding) : 0;
                    if (avail == 0) {
                        const uint64_t nowMs = static_cast<uint64_t>(GetTickCount64());
                        const auto zeroSnap = monitorRing_.readSnapshot();
                        idleTracker.onZeroAvailableFrames(zeroSnap.available, zeroSnap.writePos(), resampler.isPrimed(),
                                                          nowMs);
                        continue;
                    }
                    if (avail > 4096) avail = 4096;

                    BYTE* pData = nullptr;
                    if (FAILED(rc->GetBuffer(avail, &pData)) || !pData) break;

                    uint32_t srcRate = srcSampleRate_.load(std::memory_order_acquire);
                    float tgtMs = targetBufferMs_.load(std::memory_order_relaxed);
                    const bool fullPrime =
                        bufferPreset_.load(std::memory_order_relaxed) == BufferPreset::Balanced && tgtMs > 45.0f;
                    bool pullSilent = false;
                    resampler.pull(monitorRing_, monoBuf, avail, srcRate, dstRate, tgtMs, false, fullPrime,
                                   &pullSilent);

                    HRESULT hrRel = S_OK;
                    if (pullSilent) {
                        hrRel = rc->ReleaseBuffer(avail, AUDCLNT_BUFFERFLAGS_SILENT);
                    } else {
                        const float monGain = monitorGain.load(std::memory_order_relaxed);
                        writeMonoFramesToRenderBuffer(monoBuf, avail, pData, dstCh, useFloat, monGain);
                        hrRel = rc->ReleaseBuffer(avail, 0);
                    }
                    if (FAILED(hrRel)) break;

                    const uint64_t nowMs = static_cast<uint64_t>(GetTickCount64());
                    const auto postSnap = monitorRing_.readSnapshot();
                    const auto postPullDecision = idleTracker.onPullCompleted(postSnap.available, postSnap.writePos(),
                                                                              resampler.isPrimed(), pullSilent, nowMs);
                    if (postPullDecision.shouldDiscardStale) {
                        monitorRing_.commitRead(postPullDecision.discardUpToPos);
                        const auto remSnap = monitorRing_.readSnapshot();
                        if (remSnap.available > 0) {
                            idleTracker.resetAfterFreshAudio(nowMs, remSnap.available, remSnap.writePos());
                        } else {
                            parkedDueToIdle = true;
                            break;
                        }
                    } else if (postPullDecision.shouldPark) {
                        parkedDueToIdle = true;
                        break;
                    }
                }
                ep.audioClient->Stop();
                releaseEndpoint(ep, rc);
                monitorPlaying_.store(false, std::memory_order_release);
                if (mmcss) {
                    AvRevertMmThreadCharacteristics(mmcss);
                    mmcss = nullptr;
                }
                if (parkedDueToIdle) {
                    monitorActive_.store(false, std::memory_order_release);
                    std::atomic_thread_fence(std::memory_order_seq_cst);
                    if (monitorRing_.available() > 0) {
                        monitorActive_.store(true, std::memory_order_release);
                    }
                }
            } else {
                monitorPlaying_.store(false, std::memory_order_release);
                if (monitorRunning_.load(std::memory_order_acquire) &&
                    !monitorReopen_.load(std::memory_order_acquire)) {
                    hadMonitorError = true;
                    HRESULT hrFail = FAILED(hr) ? hr : E_FAIL;
                    recordDiag(DiagSeverity::Error, L"WASAPI_MONITOR", L"WASAPI_MONITOR_OPEN_FAIL",
                               std::wstring(failStep) + L" hr=" + formatHresultHex(static_cast<uint32_t>(hrFail)),
                               DiagRingBuffer::kDefaultRetryCooldownMs);
                }
                if (monitorWakeEvent_) {
                    WaitForSingleObject(monitorWakeEvent_, 500);
                } else {
                    Sleep(500);
                }
            }

            releaseEndpoint(ep, rc);
        }

        if (monitorEnum) {
            monitorEnum->Release();
            monitorEnum = nullptr;
        }
        if (renderEvt) CloseHandle(renderEvt);
        CoUninitialize();
    }

    void stopMonitorLocked() {
        monitorRunning_.store(false, std::memory_order_release);
        monitorActive_.store(false, std::memory_order_release);
        monitorPlaying_.store(false, std::memory_order_release);
        monitorSuppressed_.store(false, std::memory_order_release);
        if (monitorWakeEvent_) SetEvent(monitorWakeEvent_);
        if (monitorThread_.joinable()) monitorThread_.join();
        monitorRing_.clear();
        clearDiagError(L"WASAPI_MONITOR");
    }

    void stopLoopbackLocked() {
        loopbackReady_.store(false, std::memory_order_release);
        loopbackRunning_.store(false);
        if (loopbackWakeEvent_) SetEvent(loopbackWakeEvent_);
        if (loopbackThread_.joinable()) loopbackThread_.join();
        clearDiagError(L"WASAPI_LOOPBACK");
    }

    std::atomic<DiagRingBuffer*> diag_{nullptr};
    std::mutex cfgMtx_;
    std::mutex loopbackMtx_;
    std::mutex monitorMtx_;
    std::mutex telemetryMtx_;
    std::mutex notifyMtx_;
    std::mutex pushMtx_;
    UsbPacketCadence usbCadence_;
    PacketJitterReserve packetReserve_;
    bool batchedUsbSession_ = false;
    std::atomic<HWND> notifyHwnd_{nullptr};
    std::atomic<bool> notifyRegistered_{false};
    UINT audioDevicesChangedMsg_ = 0;
    AudioDeviceNotificationClient* activeNotifyClient_ = nullptr;
    std::wstring outputDeviceId_;
    std::wstring loopbackDeviceId_;
    std::wstring monitorDeviceId_;
    LoopbackCallback loopbackCb_;

    AudioRingBuffer ring_;
    AudioRingBuffer monitorRing_;
    DriftResampler resampler_;
    RollingDropoutTracker dropoutTracker_;
    RnnoiseDenoiser denoiser_;
    void invokeRoomCalibrationCallback(const RoomCalibrationResult& res) {
        std::function<void(const RoomCalibrationResult&)> cb;
        {
            std::lock_guard<std::mutex> lk(labCbMtx_);
            cb = roomCalCb_;
        }
        if (cb) cb(res);
    }

    RoomEqBank roomEq_;
    RoomSweepCalibrator sweepCalibrator_;
    std::atomic<bool> sweepActive_{false};
    std::mutex labCbMtx_;
    std::function<void(const RoomCalibrationResult&)> roomCalCb_;
    float pushScratch_[2048]{};
    float gateGain_ = 1.0f;
    uint32_t lastEffectiveRate_ = 48000;
    std::atomic<bool> resetDenoiser_{false};

    std::atomic<bool> running_{false};
    std::atomic<bool> outputPaused_{false};
    std::atomic<bool> renderActive_{false};
    std::atomic<bool> renderReopen_{false};
    std::atomic<bool> resetResampler_{false};
    std::atomic<bool> monitorRunning_{false};
    std::atomic<bool> monitorActive_{false};
    std::atomic<bool> monitorReopen_{false};
    std::atomic<bool> resetMonitorResampler_{false};
    std::atomic<bool> monitorSuppressed_{false};
    std::atomic<bool> monitorPlaying_{false};
    std::atomic<bool> loopbackRunning_{false};
    std::atomic<bool> loopbackReady_{false};
    std::atomic<bool> loopbackReopen_{false};
    std::atomic<uint32_t> srcSampleRate_{48000};
    std::atomic<size_t> lastPacketSamples_{0};
    std::atomic<uint32_t> lastPacketSrcRate_{48000};
    std::atomic<BufferPreset> bufferPreset_{BufferPreset::Balanced};
    std::atomic<bool> lastWirelessMode_{false};
    std::atomic<bool> telemetrySuppressed_{true};
    std::atomic<float> targetBufferMs_{14.0f};
    std::atomic<float> lastBufferMs_{0.0f};

    HANDLE renderWakeEvent_ = nullptr;
    HANDLE loopbackWakeEvent_ = nullptr;
    HANDLE monitorWakeEvent_ = nullptr;
    std::thread renderThread_;
    std::thread loopbackThread_;
    std::thread monitorThread_;
};

} // namespace nomi
