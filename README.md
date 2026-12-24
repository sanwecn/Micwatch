<p align="center">
  <img src="docs/images/hero-banner.jpg" alt="Micwatch Hero Banner" width="100%" />
</p>

<h1 align="center">Micwatch</h1>

<p align="center">
  <strong>把小米手表（Mi Watch / Wear OS）变成 Windows 四模超低延迟麦克风 & 桌搭 NOMI 随身伴侣</strong>
</p>

<p align="center">
  <a href="https://github.com/sanwecn/Micwatch/releases/latest">
    <img src="https://img.shields.io/badge/Release-v1.3.0%20(APK%20%2B%20EXE)-111827?style=flat-square&logo=github" alt="Latest Release" />
  </a>
  <img src="https://img.shields.io/badge/PC%20Companion-322.5%20KB%20Native%20C%2B%2B20-0f172a?style=flat-square" alt="322.5 KB Native C++20" />
  <img src="https://img.shields.io/badge/Wear%20OS-368%C3%97448%20NOMI%20Engine-1e293b?style=flat-square" alt="Wear OS" />
  <img src="https://img.shields.io/badge/Coding%20by-Antigravity-000000?style=flat-square&logo=google" alt="Coding by Antigravity" />
  <img src="https://img.shields.io/badge/License-MIT-334155?style=flat-square" alt="MIT License" />
</p>

---

## 实机界面预览

<table>
  <tr>
    <td align="center" width="44%">
      <img src="docs/images/watch-nomi.png" alt="Mi Watch Restrained NOMI Companion" width="260" /><br />
      <sub><strong>手表端实屏截图（368×448 AMOLED）</strong><br />纯黑无边框原版 NOMI 伴侣：静默纯净可爱，高于环境噪底时边缘柔和浮现极细单色微波动光环</sub>
    </td>
    <td align="center" width="56%">
      <img src="docs/images/pc-companion.png" alt="Native C++20 PC Companion" width="380" /><br />
      <sub><strong>原生 C++20 Windows 伴侣（322.5 KB 单文件）</strong><br />事件驱动 WASAPI · 0 <code>adb.exe</code> 轮询 · WinUSB 管道自愈 · 隐藏托盘零唤醒</sub>
    </td>
  </tr>
</table>

---

## 一键下载预编译包（免编译）

前往 **[GitHub Releases v1.3.0](https://github.com/sanwecn/Micwatch/releases/tag/v1.3.0)** 直接下载已编译好的双端安装包：

- **`NomiWatchMic.exe`**（`322.5 KB`）：Windows 原生 C++20 单文件绿软，无需 Python / 运行库，双击即用（支持 `--minimized` 静默托盘自启，内置四模调度与 WinUSB Bulk 管道自愈）。
- **`NomiWatchMic.apk`**（`44.5 KB`）：小米手表 / Wear OS (API 28+) 安装包，通过 `adb install -r NomiWatchMic.apk` 一键装入。

---

## 系统架构

```mermaid
flowchart LR
    subgraph Watch["小米手表 · Wear OS (368×448 AMOLED)"]
        MIC["MEMS 麦 + 动态80Hz HPF<br/>单遍 short[] AGC + AGC前自适应噪底"]
        SPK["手表扬声器<br/>16kHz UDP 乱序丢弃"]
        NOMI["纯黑无框原版 NOMI 伴侣<br/>81点LUT · 极细柔光微波动环 · 画布自愈"]
    end

    subgraph Link["四模零开销链路"]
        USB["USB 48kHz · 10ms<br/>直连 127.0.0.1:5037 (0子进程)"]
        WIFI["Wi-Fi 16kHz 双向 / 无外放纯麦<br/>UDP 19678-19680 + DTX心跳"]
        BT["蓝牙 SPP 纯麦<br/>Windows SDP 秒连"]
    end

    subgraph PC["Windows 原生 C++20 伴侣 (322.5 KB)"]
        PI["无锁环形缓冲 + ±0.15% PI 晶振漂移重采样"]
        WASAPI["事件驱动 Pro Audio WASAPI<br/>(仅 Wi-Fi 双向按需开启 Loopback)"]
        VBC["VB-Cable 虚拟麦克风<br/>(CABLE Output)"]
    end

    MIC --> USB & WIFI & BT
    MIC -. "AGC 前超噪底平滑能量" .-> NOMI
    USB & WIFI & BT --> PI --> WASAPI --> VBC
    WASAPI -- "仅 Wi-Fi 项链双向模式回传" --> WIFI --> SPK
    SPK -. "Wi-Fi 双向外放能量" .-> NOMI
```

---

## 核心特性

### 1. 四种连接模式
- **USB 麦克风（48kHz · 10ms 帧 · 超低延迟）**：插上 USB 充电底座打开 App 自动进入；电脑端直连 ADB 协议端口 `127.0.0.1:5037`（`host:track-devices` 事件推送 + `tcp:19681` 音频直通），**0 `adb.exe` 轮询子进程**、无需 `adb forward`、边充边用全天挂机。
- **Wi-Fi 项链模式（16kHz 双向听 + 说）**：局域网 UDP 自动发现 + 记忆手表 IP 单播直连（连上后立即停止所有发现广播）。手表麦克风拾音送入电脑虚拟麦，电脑通过原生 WASAPI Loopback + **7-tap 半带抗混叠 FIR 滤波**下采样回传手表扬声器；内置**双端防回声互锁**，彻底消除外放自激死循环。
- **Wi-Fi 无外放 / 纯麦模式（16kHz 无线纯收音）**：适合桌搭有独立音箱/耳机、仅需无线收音的场景。手表端**不打开 `AudioTrack`、不切扬声器路由、关闭回声互锁**（电脑出声绝不截断你的语音）；电脑端自动识别手表 `FLAG_DUPLEX=0` 或由 PC 界面手动切至 **「Wi-Fi 无外放」**，**彻底关闭 WASAPI Loopback 内录**，仅每 1.2s 发送 6 字节 UDP 心跳保活，零内录开销且更省电。
- **蓝牙纯麦模式（无网离线）**：基于 Classic Bluetooth SPP（RFCOMM）协议直连 Windows 蓝牙，电脑端采用原生 Windows SDP（`WSALookupServiceBeginW(NS_BTH)`）秒级解析 RFCOMM 通道（~0.3s 直连）。

### 2. 第一性原理极限优化（手表端 + 原生 PC 端）
- **原生 C++20 PC 伴侣（`pc-companion-native/`）**：
  - 单一静态编译 `.exe` 仅 **322.5 KB**，零 Python/NumPy/Pillow/Tk 依赖、零解压冷启动。
  - **事件驱动 WASAPI（`Pro Audio` MMCSS）** + **±0.15% PI 晶振漂移微调重采样**：全天插底座挂机无定期丢包/爆音/断流。
  - **WinUSB Bulk 管道自愈与热插拔恢复**：内置 SetupAPI + 动态 `winusb.dll`（无需管理员权限）看门狗。遇到 Windows xHCI / `adb 37.x`（`LIBADBUSB`）导致的设备 `offline` 或重插丢设备（能充电但无法连接）时，加锁互斥停止 `adb` → `WinUsb_ResetPipe` 重置 Bulk IN/OUT 端点并排空最高 256 KB 残留 PCM FIFO → 发送 ADB `CNXN` 同步包强制手表 `adbd` 断开半开旧流并排空回包 → 再次重置同步 DATA0 → 重启 `adb` 秒级拉回；同时监听 `WM_DEVICECHANGE` 与 `WM_POWERBROADCAST`，支持 USB 插拔与睡眠唤醒后自动重连。
  - **按需内录、零额外开销**：仅在 Wi-Fi 项链双向模式连接时才按需启动 WASAPI Loopback，USB / Wi-Fi 无外放 / 蓝牙模式下彻底关闭内录监听与扬声器下行包。
  - **零唤醒托盘**：隐藏到系统托盘后彻底停掉 UI 定时器（0 次/秒界面重绘），实测 48kHz 持续推流仅占 **0.31% 单核 CPU / 2.84 MB 私有内存**。
- **手表端深度优化（`watch-app/`）**：
  - 按采样率动态校准的 **80Hz 一阶高通滤波**（16kHz / 48kHz 均精准 -3dB）+ 单遍零分配 `short[]` DSP 与 Padé `tanh` 软限幅。
  - **DTX 不连续传输**：静音或回声互锁期间停止发送全零 PCM，改发 6–8 字节心跳（每 350ms 一次），流量降低 >2,000×。
  - **克制原版 NOMI 动效 + AGC 前自适应噪底**：连接后保持纯黑无边框的可爱 NOMI 表情（含待机微笑/眨眼/好奇/哈欠及连接挥手、静音嘘声等经典微交互）；视觉能量直接取自 **AGC 之前的原始 `rawRms` 减自适应环境噪底**，稳态底噪自动归零；仅当真实声源高于背景噪底时，边缘柔和浮现极细单色微波动圆角方环（~2.5px）并伴随眼部轻微呼吸提亮，停声约 0.5s 后平滑淡回纯黑无框。
  - **高可靠 USB 切换与重连**：手表端 `SO_REUSEADDR` 绑定前加锁注册与 1s `accept` 超时（彻底杜绝端口泄漏与 `EADDRINUSE`）、单调时钟（`SystemClock.elapsedRealtime()`）6.5s 双向心跳超时、新连接秒级抢占半开旧连接、支持粘性 `USB_STATE` 与插拔广播异步恢复；电脑端支持多 USB 设备识别、无线 ADB 过滤、WinUSB 管道重置与 ADB 离线自愈。
  - **渲染 LUT + 降温护屏**：预计算 81 点圆角超椭圆 LUT 与静态外环 `Path` 缓存；待机静默 / 静音自动降至 **1.5 FPS** 深度降温（保持独立 `SurfaceView` + 毫秒级画布自愈看门狗，根治 Wear 3100 `SurfaceFlinger` 卡死）。

### 3. 真机实测对比（Windows 11 + 小米手表 Wear 3100）

| 指标 | 旧版（Python + PyInstaller） | 极限优化版（原生 C++20 + 优化 APK） | 实测提升 |
| :--- | :--- | :--- | :--- |
| PC 伴侣可执行文件体积 | 29.9 MB | **322.5 KB** | **~95× 更小** |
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
- **长按屏幕（~0.7s）**：退回四模选择页
- **旋转表冠**：Wi-Fi 项链（双向）模式下调扬声器音量；USB / Wi-Fi 纯麦 / 蓝牙模式下调麦克风增益（带棘轮震感与右侧极简 HUD）

---

## 目录结构

```text
Micwatch/
├── docs/images/                # Hero 展示图与手表/PC 实机截图
├── watch-app/                  # 原生零依赖 Wear OS / Android (API 28) 手表端 Java 源码
│   ├── src/com/nomi/watchmic/
│   │   ├── MainActivity.java        # 四模调度、USB 自动检测、表冠/马达交互与画布自愈
│   │   ├── AudioBridgeService.java  # 10ms USB / Wi-Fi 双向 / Wi-Fi 无外放纯麦 / BT SPP + 动态 HPF / AGC / DTX
│   │   ├── NomiFaceView.java        # 368x448 方形屏克制原版 NOMI 引擎（LUT + 微波动光环 + 1.5 FPS）
│   │   ├── ModePickerView.java      # 深色单色四模选择页
│   │   ├── Mode.java
│   │   └── Protocol.java
│   └── build.ps1                    # 一键命令行编译、打包、签名 APK（无需 Android Studio）
├── pc-companion-native/        # 【推荐】原生 C++20 Windows 伴侣（322.5 KB 单文件 .exe）
│   ├── src/
│   │   ├── main.cpp                 # 深色单色 Win32 控制面板、零唤醒托盘、热插拔/休眠事件与单实例锁
│   │   ├── transports.hpp           # ADB 5037 直连推送 / WinUSB 管道自愈 / Wi-Fi 双向与无外放 / 原生蓝牙 SDP
│   │   ├── wasapi_audio.hpp         # 事件驱动 Pro Audio WASAPI 渲染 + Loopback 捕获
│   │   ├── dsp.hpp                  # 零分配环形缓冲 / PI 晶振漂移重采样 / 7-tap FIR 抗混叠
│   │   └── protocol.hpp             # 二进制音频帧协议定义
│   └── build.ps1                    # LLVM-MinGW clang++ 一键静态编译 LTO 单文件 .exe
└── pc-companion/               # 遗留参考版（Python 3.12 + Tkinter + PyAudioWPatch）
```

---

## 从源码编译

### 1. 安装虚拟声卡 VB-Cable（Windows）
下载并安装免费的 [VB-Cable](https://vb-audio.com/Cable/)（解压后以管理员身份运行 `VBCABLE_Setup_x64.exe`），安装后微信、QQ、Discord、游戏、OBS 及 AI 语音软件均可将 **`CABLE Output (VB-Audio Virtual Cable)`** 当作标准麦克风使用。

### 2. 编译与安装手表端 APK
准备 Android SDK `platforms/android-28` 与 `build-tools`（放置于 `tools/android-sdk/`）以及 JDK 和 ADB：

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
adb install -r watch-app/build/NomiWatchMic.apk
adb shell pm grant com.nomi.watchmic android.permission.RECORD_AUDIO
```

### 3. 编译并运行原生 C++20 电脑端伴侣
安装 [LLVM-MinGW UCRT](https://github.com/mstorsjo/llvm-mingw)（`winget install MartinStorsjo.LLVM-MinGW.UCRT`）后一键编译：

```powershell
powershell -ExecutionPolicy Bypass -File pc-companion-native/build.ps1
.\pc-companion-native\dist\NomiWatchMic.exe
```

---

## USB 稳定性排查建议

- **优先使用稳定的 USB 2.0 接口**：部分主板 USB 3.1/3.2 端口与老款 Wear OS USB 2.0 磁吸底座存在供电限流或高速事务兼容性问题（典型表现为每隔几十秒触发 `Input/output error` / `LIBUSB_ERROR_PIPE`，且手表 `Max charging current` 偏低甚至边充边掉电）。若遇到频繁掉线，**优先换插原生 USB 2.0 接口或带独立供电的 USB 2.0 Hub**。
- **重插只能充电 / 偶发 `offline`**：`v1.2.1` PC 伴侣已内置 WinUSB Bulk 管道 256 KB 排空 + `CNXN` 同步重置与 ADB 自愈看门狗，通常 2–3 秒内会自动恢复；也可直接点击界面右下角 **「刷新设备」** 强制触发一次重置。
- **关闭 Windows USB 选择性暂停**（推荐，减少长时间挂机或息屏唤醒后掉线）：
  ```powershell
  powercfg /SETACVALUEINDEX SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226 0
  powercfg /SETDCVALUEINDEX SCHEME_CURRENT 2a737441-1930-4402-8d77-b2bebba308a3 48e6b7a6-50f5-4782-a5d4-53bb8f07e226 0
  powercfg /SETACTIVE SCHEME_CURRENT
  ```
- **磁吸底座接触**：定期擦拭手表背面及磁吸充电底座的 4 枚金属触点（外侧 2 针供电、内侧 2 针负责 USB 数据），确保吸附端正无偏斜。

---

## 致谢与协议

- **Coding by Antigravity**
- 开源协议：**MIT License**
