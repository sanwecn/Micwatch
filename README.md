<p align="center">
  <img src="docs/images/hero-banner.jpg" alt="Micwatch Hero Banner" width="100%" />
</p>

<h1 align="center">Micwatch</h1>

<p align="center">
  <strong>把小米手表（Mi Watch / Wear OS）变成 Windows 四模超低延迟麦克风 & 桌搭双皮肤伴侣（NOMI / Bloub 云朵）</strong>
</p>

<p align="center">
  <a href="https://github.com/sanwecn/Micwatch/releases/latest">
    <img src="https://img.shields.io/badge/Release-v1.6.0%20(APK%20%2B%20EXE)-111827?style=flat-square&logo=github" alt="Latest Release" />
  </a>
  <img src="https://img.shields.io/badge/PC%20Companion-593%20KB%20Native%20C%2B%2B20-0f172a?style=flat-square" alt="593 KB Native C++20" />
  <img src="https://img.shields.io/badge/Wear%20OS-NOMI%20%26%20Bloub%20Cloud-1f87fc?style=flat-square" alt="Wear OS Dual Skins" />
  <img src="https://img.shields.io/badge/Coding%20by-Antigravity-000000?style=flat-square&logo=google" alt="Coding by Antigravity" />
  <img src="https://img.shields.io/badge/License-MIT-334155?style=flat-square" alt="MIT License" />
</p>

---

## 实机界面预览

<table>
  <tr>
    <td align="center" width="28%">
      <img src="docs/images/watch-cloud.png" alt="Mi Watch Bloub Cloud Skin" width="210" /><br />
      <sub><strong>Bloub 云朵皮肤（实屏 368×448）</strong><br />源自 <a href="https://github.com/meowsora/bloub">meowsora/bloub</a> <code>cloud</code> 轮廓：深色蓝云 <code>#1F87FC</code> + 3D 切平面白眼 + 软弹呼吸与拾音光环</sub>
    </td>
    <td align="center" width="28%">
      <img src="docs/images/watch-nomi.png" alt="Mi Watch Restrained NOMI Companion" width="210" /><br />
      <sub><strong>原版 NOMI 皮肤（实屏 368×448）</strong><br />纯黑无边框单色伴侣：静默纯净可爱，高于环境噪底时边缘浮现极细单色微波动光环</sub>
    </td>
    <td align="center" width="44%">
      <img src="docs/images/pc-companion.png" alt="Native C++20 PC Companion" width="360" /><br />
      <sub><strong>原生 C++20 Windows 伴侣（593 KB 单文件）</strong><br />PerMonitorV2 深色 GDI+ 面板 · 四模自适应折叠 · <code>IMMNotificationClient</code> 热插拔 · Wi-Fi AES-256-GCM 加密 · 防啸叫门控 · 托盘/最小化零唤醒</sub>
    </td>
  </tr>
</table>

---

## 一键下载预编译包（免编译）

前往 **[GitHub Releases v1.6.0](https://github.com/sanwecn/Micwatch/releases/tag/v1.6.0)** 直接下载预编译双端安装包（含 `SHA256SUMS.txt` 校验），或按文末说明一键从源码编译：

> **v1.6.0 协议安全升级提示**：本版本将 USB 通道升级为带 `SO_PEERCRED` UID 鉴权的抽象本地套接字（`localabstract:nomi_watchmic_usb`），并将 Wi-Fi UDP 升级为双向认证 + HKDF-SHA256 + 逐包 AES-256-GCM 加密传输。**请同步更新手表端 APK 与 Windows 客户端**；首次使用 Wi-Fi 模式前，只需将手表插一次 USB 底座连接即可通过安全通道自动完成 256-bit Wi-Fi 密钥配对（双端均支持在界面查看密钥指纹、轮换密钥或取消配对）。

- **`NomiWatchMic.exe`**（`593 KB`）：Windows 原生 C++20 单文件绿软，无需 Python / 运行库，双击即用（支持 `--minimized` 静默托盘自启、PerMonitorV2 高分屏深色界面、WASAPI 设备热插拔、Wi-Fi AES-256-GCM 加密与 DPAPI 密钥管理、三档缓冲预设与丢帧统计、本机试音监听、防啸叫门控与一键导出诊断报告）。
- **`NomiWatchMic.apk`**（`84.5 KB`）：小米手表 / Wear OS (API 26+) 安装包，内置 **NOMI** 与 **Bloub 云朵** 双皮肤、圆/方表盘适配、手势提示与错误恢复覆盖层、USB 抽象套接字鉴权、Wi-Fi AES-256-GCM 加密与 Keystore 密钥存储、无线省电门控及「仅 USB 底座 / 用户设置常亮」策略，通过 `adb install -r NomiWatchMic.apk` 一键装入。

### 首次运行前置条件（Windows）
- **虚拟声卡 VB-Cable（必需）**：下载并安装免费的 [VB-Cable](https://vb-audio.com/Cable/)（解压后以管理员身份运行 `VBCABLE_Setup_x64.exe`），用于将手表拾音安全路由为系统虚拟麦克风 **`CABLE Output (VB-Audio Virtual Cable)`**。未安装时，`NomiWatchMic.exe` 会自动暂停扬声器输出以防止啸叫，并在主窗口顶部提供一键下载与重新检测引导。
- **Android Platform-Tools / `adb.exe`（仅 USB 有线模式与安装 APK 需要）**：如使用 USB 有线直连或 `adb install` 安装手表端 APK，请安装 [Android Platform-Tools](https://developer.android.com/tools/releases/platform-tools)（或执行 `winget install Google.PlatformTools`）。仅使用 Wi-Fi 或蓝牙模式时无需安装 ADB。

---

## 系统架构

```mermaid
flowchart LR
    subgraph Watch["小米手表 · Wear OS (368×448 AMOLED)"]
        MIC["MEMS 麦 (URGENT_AUDIO 提权)<br/>动态80Hz HPF + 单遍AGC + 电量广播缓存"]
        SPK["手表扬声器 (低延迟 AudioTrack)<br/>16kHz UDP 乱序丢弃"]
        NOMI["双皮肤引擎 (NOMI / Bloub 云朵)<br/>纯黑 AMOLED · 3D 切平面眼球 · 皮肤记忆 · 画布自愈"]
    end

    subgraph Link["四模零开销安全链路"]
        USB["USB 48kHz · 10ms<br/>localabstract:nomi_watchmic_usb (UID鉴权 · 0子进程)"]
        WIFI["Wi-Fi 16kHz 双向 / 无外放纯麦<br/>UDP AES-256-GCM + HKDF-SHA256 + DTX心跳"]
        BT["蓝牙 SPP 纯麦<br/>非阻塞并发探测 + 通道缓存"]
    end

    subgraph PC["Windows 原生 C++20 伴侣 (593 KB)"]
        PI["无锁环形缓冲 + ±0.15% PI 晶振漂移重采样<br/>config.ini 持久化 · System32 安全加载"]
        WASAPI["双路事件驱动 Pro Audio WASAPI<br/>(仅 Wi-Fi 双向按需开启 Loopback)"]
        VBC["VB-Cable 虚拟麦克风<br/>(CABLE Output) · 零泄漏 GDI 托盘"]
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
- **USB 麦克风（48kHz · 10ms 帧 · 超低延迟）**：插上 USB 充电底座打开 App 自动进入；电脑端直连 ADB 协议端口 `127.0.0.1:5037`（`host:track-devices` 事件推送 + `localabstract:nomi_watchmic_usb` 抽象套接字音频直通），手表端通过 `SO_PEERCRED` 严格校验对端 UID（仅允许 `adbd`），**0 `adb.exe` 轮询子进程**、无需 `adb forward`、边充边用全天挂机，并在首次连入时自动通过 USB 通道安全同步 256-bit Wi-Fi 密钥。
- **Wi-Fi 项链模式（16kHz 双向听 + 说 · AES-256-GCM 加密）**：局域网 v2 双向 HMAC 认证发现 + 记忆手表 IP 单播直连（连上后立即停止广播并锁定对端 IP），每次会话通过 HKDF-SHA256 派生独立方向密钥与 4 字节 Nonce 盐值，逐包 AES-256-GCM 加密并提供 64 包滑动窗口防重放。手表麦克风拾音送入电脑虚拟麦，电脑通过原生 WASAPI Loopback + **7-tap 半带抗混叠 FIR 滤波** + 无锁 SPSC 下行队列回传手表扬声器；内置**双端防回声互锁**，彻底消除外放自激死循环。
- **Wi-Fi 无外放 / 纯麦模式（16kHz 无线纯收音）**：适合桌搭有独立音箱/耳机、仅需无线收音的场景。手表端**不打开 `AudioTrack`、不切扬声器路由、关闭回声互锁**（电脑出声绝不截断你的语音）；电脑端自动识别手表 `FLAG_DUPLEX=0` 或由 PC 界面手动切至 **「Wi-Fi 无外放」**，**彻底关闭 WASAPI Loopback 内录**，仅每 1.2s 发送 6 字节 UDP 心跳保活，零内录开销且更省电。
- **蓝牙纯麦模式（无网离线）**：基于 Classic Bluetooth SPP（RFCOMM）协议直连 Windows 蓝牙，电脑端采用原生 Windows SDP（`WSALookupServiceBeginW(NS_BTH)`）秒级解析 RFCOMM 通道（~0.3s 直连）。

### 2. 双皮肤桌搭伴侣（NOMI & Bloub 云朵）
- **原版 NOMI 皮肤**：纯黑无边框冰白单色表情（含待机微笑、眨眼、好奇、哈欠、连接挥手、静音嘘声等微交互），视觉能量取自 **AGC 前原始 `rawRms` 减自适应环境噪底**，仅在真实声源高于底噪时边缘浮现极细单色微波动圆角方环（~2.5px）。
- **Bloub 云朵皮肤**：基于开源项目 [meowsora/bloub](https://github.com/meowsora/bloub)（MIT）的 `cloud` 64 段三次贝塞尔轮廓与深色主题蓝 `#1F87FC` 打造，完整移植 3D 切平面眼球投影与软弹 `squash & stretch` 物理动态；静默呼吸可爱，说话/拾音时云朵轻晃抬眼并浮现克制蓝云光环，静音自动切为低饱和灰蓝闭眼态。
- **一键切换与持久化**：长按屏幕回到模式选择页，点击右上角 **「● NOMI皮肤 / ● 云朵皮肤」** 胶囊按钮即可即时切换并持久化记忆（重启与画布自愈均保持生效）。

### 3. 第一性原理极限优化与安全加固（手表端 + 原生 PC 端）
- **原生 C++20 PC 伴侣（`pc-companion-native/`）**：
  - 单一静态编译 `.exe` 仅 **498 KB**，零 Python/NumPy/Pillow/Tk 依赖、零解压冷启动；启动即限制默认 DLL 与 `winusb.dll` 仅从 `System32` 加载，杜绝下载目录 DLL 劫持。
  - **配置持久化与稳定刷新**：连接模式、输出/内录/蓝牙设备选择、增益、降噪与防回声选项自动保存至 `%APPDATA%\NomiWatchMic\config.ini`；点击「刷新设备」按稳定设备 ID / 蓝牙 MAC 还原选中项，设备未变时不中断当前音频流。
  - **双路事件驱动 WASAPI（`Pro Audio` MMCSS）** + **±0.15% PI 晶振漂移微调重采样**：渲染与 Wi-Fi 双向 Loopback 内录均采用 `Pro Audio` 线程优先级与事件驱动等待（驱动不支持时自动回退高精度可等待定时器），全天插底座挂机无定期丢包/爆音/断流。
  - **WinUSB Bulk 管道自愈与蓝牙非阻塞重连**：内置 SetupAPI + 动态 `winusb.dll`（无需管理员权限）看门狗处理 USB `offline` / 丢设备自愈；蓝牙 RFCOMM 改用非阻塞可取消连接与工作通道缓存，切模式或退出程序 < 200ms 瞬时响应。
  - **GDI 句柄缓存 + 零唤醒托盘**：头部卡片画笔/画刷/双缓冲全程缓存复用，彻底消除 GDI 句柄泄漏；隐藏到系统托盘后停掉 UI 定时器（0 次/秒界面重绘），实测 48kHz 持续推流仅占 **0.31% 单核 CPU / 2.84 MB 私有内存**。
- **手表端深度优化（`watch-app/`）**：
  - **实时音频提权 & 低延迟外放**：音频收发线程提升至 `THREAD_PRIORITY_URGENT_AUDIO`（nice `-19`），避免渲染抢占 10ms 帧；Wi-Fi 双向外放改用 `AudioTrack.Builder` + `PERFORMANCE_MODE_LOW_LATENCY`（失败自动回退）。
  - **USB 抽象本地套接字鉴权**：USB 模式采用 `localabstract:nomi_watchmic_usb`（`LocalServerSocket`）并通过 `SO_PEERCRED` 仅放行 `adbd`（`SHELL_UID` / `root`），配合 `Os.poll` 与 `shutdownInput/Output` 彻底杜绝本地非授权 App 窃听及 Android 9 关闭阻塞。
  - **零 Binder IPC 电量缓存 & 非阻塞退出**：改用 `BroadcastReceiver` 异步缓存电量，消除实时音频线程周期性跨进程 IPC；服务销毁采用非阻塞信号停机，杜绝退出 ANR。
  - **动态 80Hz HPF + 单遍 `short[]` DSP + DTX**：静音或回声互锁期间停发全零 PCM，改发 6–8 字节心跳（流量降低 >2,000×）。
  - **渲染 LUT + 降温护屏**：预计算 81 点圆角超椭圆 LUT 与静态云朵 `Path` 缓存；待机静默 / 静音自动降至 **1.5 FPS** 深度降温（保持独立 `SurfaceView` + 毫秒级画布自愈看门狗，根治 Wear 3100 `SurfaceFlinger` 卡死）。

### 4. 真机实测对比（Windows 11 + 小米手表 Wear 3100）

| 指标 | 旧版（Python + PyInstaller） | 极限优化版（原生 C++20 + 优化 APK） | 实测提升 |
| :--- | :--- | :--- | :--- |
| PC 伴侣可执行文件体积 | 29.9 MB | **498 KB** | **~60× 更小** |
| PC 伴侣冷启动（托盘就绪） | ~2,500–3,500 ms | **183 ms** | **~15×–20× 更快** |
| PC 托盘后台内存（私有 / RSS） | ~70–110 MB | **2.84 MB 私有（15.9 MB RSS）** | **~25×–35× 更低** |
| PC 托盘 48kHz 持续推流 CPU | ~3–6% + 14.3 Hz UI 唤醒 | **0.31%（0 次/秒 UI 唤醒）** | **~10×–20× 更低** |
| `adb.exe` 轮询子进程数 | 2,400 次/小时（每 1.5s 一次） | **0 次（5037 推送直连）** | **彻底消除** |
| USB 音频帧长 / 目标缓冲 | 20ms 帧 / 60ms 预缓冲 | **10ms 帧 / 14ms + PI 漂移补偿** | **低延迟 + 24h 零漂移** |
| 静音 / 回声互锁发包流量 | 32–96 KB/s（50 pkt/s 全零） | **~20 B/s（DTX 心跳）** | **>2,000× 更省** |
| 手表底座充电实测温度 | 34.0°C | **32.0°C** | **直降 2.0°C** |

### 5. 挂脖防误触与皮肤切换交互
- **单击屏幕**：忽略（防止挂脖时衣物蹭屏误触）
- **双击屏幕 / 按侧键**：一键静音 / 取消静音（线性马达单震开麦、双震静音）
- **长按屏幕（~0.7s）**：退回四模选择页（点击右上角胶囊按钮切换 **NOMI / Bloub 云朵** 皮肤）
- **旋转表冠**：Wi-Fi 项链（双向）模式下调扬声器音量；USB / Wi-Fi 纯麦 / 蓝牙模式下调麦克风增益（带棘轮震感与右侧极简 HUD）

---

## 目录结构

```text
Micwatch/
├── docs/images/                # Hero 展示图与手表双皮肤 / PC 实机截图
├── watch-app/                  # 原生零依赖 Wear OS / Android (API 26+) 手表端 Java 源码
│   ├── src/com/nomi/watchmic/
│   │   ├── MainActivity.java        # 四模调度、皮肤记忆、USB 自动检测、表冠/马达交互与画布自愈
│   │   ├── AudioBridgeService.java  # 10ms USB(回环) / Wi-Fi 双向与纯麦 / BT SPP + 实时提权 / HPF / AGC / DTX
│   │   ├── NomiFaceView.java        # 368x448 双皮肤渲染宿主（原版 NOMI 引擎 + 1.5 FPS 降温）
│   │   ├── BloubCloudRenderer.java  # Bloub 云朵皮肤渲染引擎（64段贝塞尔轮廓 + 3D切平面眼球 + 软弹物理）
│   │   ├── ModePickerView.java      # 深色单色四模选择页 + 右上角皮肤切换胶囊
│   │   ├── Skin.java                # 皮肤枚举定义（NOMI / Bloub 云朵）
│   │   ├── Mode.java
│   │   └── Protocol.java
│   └── build.ps1                    # 一键命令行编译、打包、签名 APK（无需 Android Studio）
└── pc-companion-native/        # 【推荐】原生 C++20 Windows 伴侣（498 KB 单文件 .exe）
    ├── src/
    │   ├── main.cpp                 # 深色单色 Win32 控制面板、GDI 缓存、零唤醒托盘、热插拔/休眠事件与单实例锁
    │   ├── config.hpp               # %APPDATA%\NomiWatchMic\config.ini 配置持久化与稳定设备解析
    │   ├── transports.hpp           # ADB 5037 直连推送 / WinUSB 自愈 / Wi-Fi 双向与无外放 / 非阻塞蓝牙 SDP
    │   ├── wasapi_audio.hpp         # 双路事件驱动 Pro Audio WASAPI 渲染 + Loopback 捕获
    │   ├── dsp.hpp                  # 零分配环形缓冲 / PI 晶振漂移重采样 / 7-tap FIR 抗混叠
    │   └── protocol.hpp             # 二进制音频帧协议定义
    └── build.ps1                    # LLVM-MinGW clang++ 一键静态编译 LTO 单文件 .exe
```

> 注：遗留的 Python 3.12 伴侣已归档保留在 git tag [`v1.3.0`](https://github.com/sanwecn/Micwatch/releases/tag/v1.3.0)（可通过 `git checkout v1.3.0` 查看），当前分支仅维护原生 C++20 伴侣 `pc-companion-native/`。

---

## 从源码编译

### 1. 确认前置依赖（VB-Cable 与 ADB）
- **VB-Cable（虚拟麦克风必需）**：若尚未按上方「首次运行前置条件」安装，请先下载并安装 [VB-Cable](https://vb-audio.com/Cable/)（解压后以管理员身份运行 `VBCABLE_Setup_x64.exe`），安装后微信、QQ、Discord、游戏、OBS 及 AI 语音软件均可将 **`CABLE Output (VB-Audio Virtual Cable)`** 当作标准麦克风使用。
- **Android Platform-Tools / `adb.exe`（USB 有线模式与 APK 安装必需）**：确保 `adb.exe` 已安装（如 [Android Platform-Tools](https://developer.android.com/tools/releases/platform-tools) 或 `winget install Google.PlatformTools`）。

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
- **Bloub 云朵皮肤灵感与 `cloud` 轮廓参考**：[meowsora/bloub](https://github.com/meowsora/bloub)（MIT License）
- 开源协议：**MIT License**
