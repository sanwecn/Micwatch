# Micwatch

把 **小米手表（Mi Watch / Wear OS）** 变成 Windows 电脑的 **三模超低延迟麦克风 & 挂脖 AI 随身伴侣**，配备原生适配 `368×448` 方形 AMOLED 屏的 **蔚来 NOMI 风格单色流体表情引擎**，以及仅 **299.5 KB** 的 **原生 C++20 Win32 + Event-Driven WASAPI 电脑伴侣**。

## 核心特性

### 1. 三种连接模式
- **USB 麦克风（48kHz · 10ms 帧 · 超低延迟）**：插上 USB 充电底座打开 App 自动进入；电脑端直连 ADB 协议端口 `127.0.0.1:5037`（`host:track-devices` 事件推送 + `tcp:19681` 音频直通），**0 `adb.exe` 轮询子进程**、无需 `adb forward`、边充边用全天挂机。
- **Wi-Fi 项链模式（16kHz 双向听 + 说）**：局域网 UDP 自动发现 + 记忆手表 IP 单播直连（连上后立即停止所有发现广播）。手表麦克风拾音送入电脑虚拟麦，电脑通过原生 WASAPI Loopback + **7-tap 半带抗混叠 FIR 滤波**下采样回传手表扬声器；内置**双端防回声互锁**，彻底消除外放自激死循环。
- **蓝牙纯麦模式（无网离线）**：基于 Classic Bluetooth SPP（RFCOMM）协议直连 Windows 蓝牙，电脑端采用原生 Windows SDP（`WSALookupServiceBeginW(NS_BTH)`）秒级解析 RFCOMM 通道（~0.3s 直连）。

### 2. 第一性原理极限优化（手表端 + 原生 PC 端）
- **原生 C++20 PC 伴侣（`pc-companion-native/`）**：
  - 单一静态编译 `.exe` 仅 **299.5 KB**，零 Python/NumPy/Pillow/Tk 依赖、零解压冷启动。
  - **事件驱动 WASAPI（`Pro Audio` MMCSS）** + **±0.15% PI 晶振漂移微调重采样**：全天插底座挂机无定期丢包/爆音/断流。
  - **零唤醒托盘**：隐藏到系统托盘后彻底停掉 UI 定时器（0 次/秒界面重绘），实测 48kHz 持续推流仅占 **0.31% 单核 CPU / 2.84 MB 私有内存**。
- **手表端深度优化（`watch-app/`）**：
  - 按采样率动态校准的 **80Hz 一阶高通滤波**（16kHz / 48kHz 均精准 -3dB）+ 单遍零分配 `short[]` DSP 与 Padé `tanh` 软限幅。
  - **DTX 不连续传输**：静音或回声互锁期间停止发送全零 PCM，改发 6–8 字节心跳（每 350ms 一次），流量降低 >2,000×。
  - **渲染 LUT + 降温护屏**：预计算 81 点圆角超椭圆 LUT、37 点高斯波纹 LUT 与静态外环 `Path` 缓存；待机静默 / 静音自动降至 **1.5 FPS** 深度降温（保持独立 `SurfaceView` + 毫秒级画布自愈看门狗，根治 Wear 3100 `SurfaceFlinger` 卡死）。

### 3. 实测对比（Windows 11 + 小米手表 Wear 3100 真机实测）

| 指标 | 旧版（Python + PyInstaller） | 极限优化版（原生 C++20 + 优化 APK） | 实测提升 |
| :--- | :--- | :--- | :--- |
| PC 伴侣可执行文件体积 | 29.9 MB | **299.5 KB** | **102× 更小** |
| PC 伴侣冷启动（托盘就绪） | ~2,500–3,500 ms | **183 ms** | **~15×–20× 更快** |
| PC 托盘后台内存（私有 / RSS） | ~70–110 MB | **2.84 MB 私有（15.9 MB RSS）** | **~25×–35× 更低** |
| PC 托盘 48kHz 持续推流 CPU | ~3–6% + 14.3 Hz UI 唤醒 | **0.31%（0 次/秒 UI 唤醒）** | **~10×–20× 更低** |
| `adb.exe` 轮询子进程数 | 2,400 次/小时（每 1.5s 一次） | **0 次（5037 推送直连）** | **彻底消除** |
| USB 音频帧长 / 目标缓冲 | 20ms 帧 / 60ms 预缓冲 | **10ms 帧 / 14ms + PI 漂移补偿** | **低延迟 + 24h 零漂移** |
| 静音 / 回声互锁发包流量 | 32–96 KB/s（50 pkt/s 全零） | **~20 B/s（DTX 心跳）** | **>2,000× 更省** |
| 手表底座充电实测温度 | 34.0°C | **32.0°C** | **直降 2.0°C** |

### 4. 挂脖防误触交互
- **单击屏幕**：忽略（防止挂脖时衣物蹭屏误触）
- **双击屏幕 / 按侧键**：一键静音 / 取消静音（线性马达单震开麦、双震静音）
- **长按屏幕（~0.7s）**：退回三模选择页
- **旋转表冠**：Wi-Fi 模式下调扬声器音量；USB / 蓝牙模式下调麦克风增益（带棘轮震感与右侧极简 HUD）

---

## 目录结构

```text
Micwatch/
├── watch-app/                  # 原生零依赖 Wear OS / Android (API 28) 手表端 Java 源码
│   ├── src/com/nomi/watchmic/
│   │   ├── MainActivity.java        # 三模调度、USB 自动检测、表冠/马达交互与画布自愈
│   │   ├── AudioBridgeService.java  # 10ms USB / Wi-Fi 双向 / BT SPP + 动态 HPF / AGC / DTX
│   │   ├── NomiFaceView.java        # 368x448 方形屏单色流体 NOMI 引擎（LUT + 1.5 FPS 降温）
│   │   ├── ModePickerView.java      # 深色单色三模选择页
│   │   ├── Mode.java
│   │   └── Protocol.java
│   └── build.ps1                    # 一键命令行编译、打包、签名 APK（无需 Android Studio）
├── pc-companion-native/        # 【推荐】原生 C++20 Windows 伴侣（299.5 KB 单文件 .exe）
│   ├── src/
│   │   ├── main.cpp                 # 深色单色 Win32 控制面板、零唤醒托盘与单实例互斥锁
│   │   ├── transports.hpp           # ADB 5037 直连推送 / Wi-Fi 双向 / 原生蓝牙 SDP
│   │   ├── wasapi_audio.hpp         # 事件驱动 Pro Audio WASAPI 渲染 + Loopback 捕获
│   │   ├── dsp.hpp                  # 零分配环形缓冲 / PI 晶振漂移重采样 / 7-tap FIR 抗混叠
│   │   └── protocol.hpp             # 二进制音频帧协议定义
│   └── build.ps1                    # LLVM-MinGW clang++ 一键静态编译 LTO 单文件 .exe
└── pc-companion/               # 遗留参考版（Python 3.12 + Tkinter + PyAudioWPatch）
```

---

## 快速使用

### 1. 安装虚拟声卡 VB-Cable（Windows）
下载并安装免费的 [VB-Cable](https://vb-audio.com/Cable/)（解压后以管理员身份运行 `VBCABLE_Setup_x64.exe`），安装后微信、QQ、Discord、OBS 及 AI 语音软件均可将 **`CABLE Output (VB-Audio Virtual Cable)`** 当作标准麦克风使用。

### 2. 编译与安装手表端 APK
准备 Android SDK `platforms/android-28` 与 `build-tools`（放置于 `tools/android-sdk/`）以及 JDK 和 ADB：

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
adb install -r watch-app/build/NomiWatchMic.apk
adb shell pm grant com.nomi.watchmic android.permission.RECORD_AUDIO
```

### 3. 编译并运行原生 C++20 电脑端伴侣（推荐）
安装 [LLVM-MinGW UCRT](https://github.com/mstorsjo/llvm-mingw)（`winget install MartinStorsjo.LLVM-MinGW.UCRT`）后一键编译：

```powershell
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
# 启动独立单文件可执行程序（仅 299.5 KB，支持 --minimized 静默托盘启动）
.\pc-companion-native\dist\NomiWatchMic.exe
```

## 开源协议

MIT License
