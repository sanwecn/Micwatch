<p align="center">
  <img src="docs/images/hero-banner.jpg" alt="Micwatch Hero Banner" width="100%" />
</p>

<h1 align="center">Micwatch</h1>

<p align="center">
  <strong>把小米手表（Mi Watch / Wear OS）变成 Windows 四模超低延迟麦克风 &amp; 桌搭双皮肤伴侣（NOMI / Bloub 云朵）</strong>
</p>

<p align="center">
  <a href="https://github.com/sanwecn/Micwatch/releases/latest">
    <img src="https://img.shields.io/github/v/release/sanwecn/Micwatch?style=flat-square&logo=github&label=Release&color=111827" alt="Latest Release" />
  </a>
  <img src="https://img.shields.io/badge/PC%20Companion-Native%20C%2B%2B20-0f172a?style=flat-square" alt="Native C++20 PC Companion" />
  <img src="https://img.shields.io/badge/Wear%20OS-NOMI%20%26%20Bloub%20Cloud-1f87fc?style=flat-square" alt="Wear OS Dual Skins" />
  <img src="https://img.shields.io/badge/Coding%20by-Antigravity-000000?style=flat-square&logo=google" alt="Coding by Antigravity" />
  <img src="https://img.shields.io/badge/License-MIT-334155?style=flat-square" alt="MIT License" />
</p>

<p align="center">
  <a href="README.md">English</a> | <strong>简体中文</strong>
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
      <sub><strong>原生 C++20 Windows 伴侣（单文件 EXE）</strong><br />PerMonitorV2 深色 GDI+ 面板 · 四模自适应折叠 · <code>IMMNotificationClient</code> 热插拔 · Wi-Fi AES-256-GCM · 手表实验室传感器与 EQ · 托盘/最小化零唤醒</sub>
    </td>
  </tr>
</table>

---

## 一键下载预编译包（免编译）

前往 **[GitHub Releases（最新版本）](https://github.com/sanwecn/Micwatch/releases/latest)** 直接下载最新预编译双端安装包（含 `SHA256SUMS.txt` 校验与 SLSA 构建溯源），或按文末说明从源码编译：

> **v1.7.0+ 加密传输与 Wi-Fi 配对说明**：USB 通道使用带 `SO_PEERCRED` UID 鉴权的抽象本地套接字（`localabstract:nomi_watchmic_usb`），Wi-Fi UDP 使用双向认证 + HKDF-SHA256 + 逐包 AES-256-GCM 加密传输。**请同步更新手表端 APK 与 Windows 客户端**；首次使用 Wi-Fi 模式前，支持以下两种方式完成 256-bit Wi-Fi 密钥配对（双端均支持查看密钥指纹、轮换密钥或取消配对）：
> 1. **免 ADB 6 位配对码配对**：在 Windows 客户端切至 Wi-Fi 模式查看/输入 6 位配对码，并在手表端选择 Wi-Fi 模式后于配对键盘输入相同 6 位码，双端本地通过 PBKDF2-HMAC-SHA256 派生一致的 256-bit 加密密钥并立即开始局域网直连。
> 2. **USB 一次插线自动同步**：将手表插一次 USB 底座连接，即可通过安全通道自动同步随机 256-bit Wi-Fi 密钥，后续切至 Wi-Fi 无需手动输入配对码。

- **`NomiWatchMic.exe`**：Windows 原生 C++20 单文件绿软，无需 Python / 外部运行库，双击即用。支持 `--minimized` 静默托盘自启、`--alert` 命令行桌搭提醒、PerMonitorV2 高分屏深色/高对比度界面、自动/英文/中文三态语言切换、WASAPI 设备热插拔、VB-Cable 一键修复、全局静音快捷键、桌面声学自校准 EQ、光感人来唤醒桌面、气压计推门哨兵、实时硬件传感器遥测条、Wi-Fi AES-256-GCM 加密与 DPAPI 密钥管理、RNNoise AI 降噪、本机试音监听、防啸叫门控与一键导出诊断报告。
- **`NomiWatchMic.apk`**：小米手表 / Wear OS (API 26+) 独立安装包，内置 **NOMI** 与 **Bloub 云朵** 双皮肤、圆/方表盘适配、自动/英文/中文三态本地化、环境光存在检测、气压计推门脉冲检测、桌面声学扫频校准、手势提示与错误恢复覆盖层、USB 抽象套接字鉴权、Wi-Fi AES-256-GCM 加密与 Android Keystore 密钥存储、无线省电门控及防泄漏常亮策略。将 `NomiWatchMic.apk` 放在 `NomiWatchMic.exe` 同目录（或点击弹窗选择 APK）后，插上 USB 底座即可在 Windows 伴侣顶部引导栏点击 **「安装手表端」** 一键完成安装、授予录音权限并启动，也支持手动执行 `adb install -r NomiWatchMic.apk`。

### 首次运行前置条件（Windows）
- **虚拟声卡 VB-Cable（必需）**：下载并安装免费的 [VB-Cable](https://vb-audio.com/Cable/)（解压后以管理员身份运行 `VBCABLE_Setup_x64.exe`），用于将手表拾音安全路由为系统虚拟麦克风 **`CABLE Output (VB-Audio Virtual Cable)`**。未安装、被静音或被禁用时，`NomiWatchMic.exe` 会自动暂停扬声器输出以防止啸叫，并在主窗口顶部提供下载、**一键修复** 与重新检测引导。
- **Android Platform-Tools / `adb.exe`（仅 USB 有线模式、USB 自动同步密钥与安装 APK 需要）**：如使用 USB 有线直连、通过 USB 自动同步 Wi-Fi 密钥或 `adb install` 安装手表端 APK，请安装 [Android Platform-Tools](https://developer.android.com/tools/releases/platform-tools)（或执行 `winget install Google.PlatformTools`）。仅使用 Wi-Fi（通过 6 位配对码配对）或蓝牙模式时无需安装 ADB。

---

## 系统架构

```mermaid
flowchart LR
    subgraph Watch["小米手表 · Wear OS (368×448 AMOLED)"]
        MIC["MEMS 麦 (URGENT_AUDIO 提权)<br/>动态80Hz HPF + 单遍AGC + 电量广播缓存"]
        SPK["手表扬声器 (低延迟 AudioTrack)<br/>16kHz UDP 乱序丢弃 + 0.6s 声学扫频"]
        SENS["传感器 &amp; 双皮肤 (NOMI / Bloub 云朵)<br/>光感唤醒 · 气压推门哨兵 · 桌搭提醒"]
    end

    subgraph Link["四模零开销安全链路"]
        USB["USB 48kHz · 10ms<br/>localabstract:nomi_watchmic_usb (UID鉴权 · 0子进程)"]
        WIFI["Wi-Fi 16kHz 双向 / 无外放纯麦<br/>UDP AES-256-GCM + HKDF-SHA256 + DTX心跳"]
        BT["蓝牙 SPP 纯麦<br/>非阻塞并发探测 + 通道缓存"]
    end

    subgraph PC["Windows 原生 C++20 伴侣"]
        DSP["无锁环形缓冲 + ±0.15% PI 晶振漂移重采样<br/>4段桌面声学 EQ · 可选 RNNoise · 全局静音快捷键"]
        WASAPI["双路事件驱动 Pro Audio WASAPI<br/>(仅 Wi-Fi 双向按需开启 Loopback)"]
        VBC["VB-Cable 虚拟麦克风 (CABLE Output)<br/>一键修复 · 命名管道桌搭提醒 · 实时传感器遥测"]
    end

    MIC --> USB & WIFI & BT
    MIC -. "AGC 前超噪底平滑能量" .-> SENS
    SENS -. "光感 / 气压 / 电量" .-> USB & WIFI & BT
    USB & WIFI & BT --> DSP --> WASAPI --> VBC
    WASAPI -- "仅 Wi-Fi 项链双向模式回传" --> WIFI --> SPK
    SPK -. "Wi-Fi 双向外放能量" .-> SENS
```

---

## 核心特性

### 1. 四种连接模式
- **USB 麦克风（48kHz · 10ms 帧 · 超低延迟）**：插上 USB 充电底座打开 App 自动进入；电脑端直连 ADB 协议端口 `127.0.0.1:5037`（`host:track-devices` 事件推送 + `localabstract:nomi_watchmic_usb` 抽象套接字音频直通），手表端通过 `SO_PEERCRED` 严格校验对端 UID（仅允许 `adbd`），**0 `adb.exe` 轮询子进程**、无需 `adb forward`、边充边用全天挂机，并在首次连入时自动通过 USB 通道安全同步 256-bit Wi-Fi 密钥。
- **Wi-Fi 项链模式（16kHz 双向听 + 说 · AES-256-GCM 加密）**：局域网 v2 双向 HMAC 认证发现 + 记忆手表 IP 单播直连（连上后立即停止广播并锁定对端 IP），每次会话通过 HKDF-SHA256 派生独立方向密钥与 4 字节 Nonce 盐值，逐包 AES-256-GCM 加密并提供 64 包滑动窗口防重放。手表麦克风拾音送入电脑虚拟麦，电脑通过原生 WASAPI Loopback + **7-tap 半带抗混叠 FIR 滤波** + 无锁 SPSC 下行队列回传手表扬声器；内置**双端防回声互锁**，彻底消除外放自激死循环。
- **Wi-Fi 无外放 / 纯麦模式（16kHz 无线纯收音 · AES-256-GCM 加密）**：适合桌搭有独立音箱/耳机、仅需无线收音的场景。手表端**不打开 `AudioTrack`、不切扬声器路由、关闭回声互锁**（电脑出声绝不截断你的语音）；电脑端自动识别手表 `FLAG_DUPLEX=0` 或由 PC 界面手动切至 **「Wi-Fi 无外放」**，**彻底关闭 WASAPI Loopback 内录**，仅每 1.2s 发送 31 字节 AES-256-GCM 认证心跳保活，零内录开销且更省电。
- **蓝牙纯麦模式（无网离线）**：基于 Classic Bluetooth SPP（RFCOMM）协议直连 Windows 蓝牙，电脑端采用**缓存通道优先 + 原生 Windows SDP（`WSALookupServiceBeginW(NS_BTH)`）+ 4 路非阻塞并发回退探测**，重连秒级直达，切模式/退出 < 200ms 瞬时取消。

### 2. 双皮肤桌搭伴侣（NOMI & Bloub 云朵）
- **原版 NOMI 皮肤**：纯黑无边框冰白单色表情（含待机微笑、眨眼、好奇、哈欠、连接挥手、静音嘘声与桌搭提醒反馈等微交互），视觉能量取自 **AGC 前原始 `rawRms` 减自适应环境噪底**，仅在真实声源高于底噪时边缘浮现极细单色微波动圆角方环（~2.5px）。
- **Bloub 云朵皮肤**：基于开源项目 [meowsora/bloub](https://github.com/meowsora/bloub)（MIT）的 `cloud` 64 段三次贝塞尔轮廓与深色主题蓝 `#1F87FC` 打造，完整移植 3D 切平面眼球投影、线性加法（`PorterDuff.Mode.ADD`）平滑过渡、静音麦标与软弹 `squash & stretch` 物理动态；静默呼吸可爱，说话/拾音时云朵轻晃抬眼并浮现克制蓝云光环，静音自动切为低饱和灰蓝闭眼态。
- **一键切换与完整表盘适配**：适配方屏（368×448）与圆形/带下巴 Wear OS 表盘；长按屏幕回到模式选择页，点击右上角皮肤胶囊按钮（或旋转表冠统一遍历皮肤 / 四种模式 / 常亮开关 / 语言 / Wi-Fi 密钥管理）即可即时切换并持久化记忆。

### 3. 桌搭智能、声学与易用性增强（v1.7+）
- **光感人来唤醒桌面（Presence Display Wake）**（`presence_wake.hpp` 与 `PresenceLightDetector.java`）：利用桌搭手表的环境光传感器检测光照突变（走近桌面/挥手遮挡导致的骤降，或开灯导致的骤升），自动过滤日光与云层缓慢漂移。仅在确认 Windows 显示器处于 **熄屏（Off）** 状态时才唤醒屏幕，并内置 6 秒熄屏冷却与 5 秒唤醒不应期，彻底杜绝显示器熄灭反触发自唤醒死循环。
- **气压计推门哨兵（Barometer Door Sentinel）**（`door_sentinel.hpp` 与 `BarometerDoorDetector.java`）：监听手表高精度气压计（25 Hz、0.01 Pa 分辨率）捕捉室内推门/关门引起的亥姆霍兹气压脉冲（典型 3–15 Pa、持续 0.15–1.5 秒），过滤天气与空调慢漂移。可在托盘 **「手表实验室」** 菜单中配置触发动作：**仅通知**、**暂停/恢复媒体** 或 **一键老板键（`Win+D` 最小化所有窗口）**，同时手表端弹出警示横幅并触发马达震动。
- **桌面声学自校准 EQ（Room Auto-EQ）**（`room_eq.hpp`）：零堆分配 4 段桌面声学参数均衡器（350 Hz、1 kHz、2.8 kHz、6.5 kHz，±6 dB）。在托盘 **「手表实验室」** 点击一键校准后，手表扬声器通过 USB 播放 0.6 秒对数正弦扫频（250 Hz → 12 kHz），电脑端实时测算桌面/墙面反射并合成零均值阻尼逆向 EQ 曲线，自动持久化至 `config.ini`。
- **全局静音快捷键（Global Mute Hotkey）**：在 Windows 伴侣界面自定义系统级全局静音/取消静音快捷键（需包含 `Ctrl`/`Alt`/`Shift`/`Win` 修饰键或使用 `F1–F12`），支持冲突检测、一键 **应用 / 清除** 与 `config.ini` 持久化。
- **VB-Cable 一键修复（VB-Cable Quick Fix）**（`setup_logic.hpp`）：持续诊断 VB-Cable 播放端（`CABLE Input`）与录音端（`CABLE Output`）健康状态（自动识别未安装驱动、设备被禁用、被静音或音量过低），并在顶部引导栏提供 **「一键修复」**（自动取消静音并恢复增益）或直达 Windows 声音设置。
- **实时传感器遥测（Live Sensor Telemetry）**（`telemetry.hpp`）：PC 伴侣内置硬件传感器实时遥测条，直观展示手表环境光（lux）、气压变化 `ΔP`、声学 EQ 状态、电量与丢帧统计；并可选开启无 PII 滚动运行遥测快照（输出至 `%APPDATA%\NomiWatchMic\telemetry\latest_snapshot.json`，配套 `scripts/push-telemetry-to-stitch.mjs`）。
- **自动 / 英文 / 简体中文双端语言切换**（`i18n.hpp` 与 `WatchStrings.java`）：Windows 伴侣与 Wear OS 手表端均自动识别系统语言/区域，并支持在界面随时手动切换 **自动（Auto）**、**English** 与 **简体中文**，重启后自动记住偏好。

### 4. 第一性原理极限优化与安全加固（手表端 + 原生 PC 端）
- **原生 C++20 PC 伴侣（`pc-companion-native/`）**：
  - 单一静态编译 `.exe`，零 Python/NumPy/Pillow/Tk 依赖、`< 200 ms` 极速冷启动；启动即启用 `SetSearchPathMode` 与 `System32` DLL 加载隔离，并强化 `adb.exe` 可信目录白名单查找与 `CreateProcessW` 参数构造。
  - **全链路安全存储与配置持久化**：连接模式、音频/蓝牙/网卡设备、缓冲预设、增益、降噪、EQ、快捷键与语言选项采用**单遍解析与原子写入**保存至 `%APPDATA%\NomiWatchMic\config.ini`；256-bit Wi-Fi 密钥通过 **Windows DPAPI** 加密保存至 `wifi_psk.bin`；支持 `IMMNotificationClient` 设备热插拔无缝刷新、防啸叫门控、本机试音监听与一键导出 256 条内存环形诊断报告。
  - **嵌入式 PC 端实时语音降噪（可选）**：静态内嵌 BSD-3-Clause C99 RNNoise 神经网络降噪，无需外部 DLL。默认**关闭（原始人声 · 0ms 额外延迟）**以保留 USB 10ms 超低延迟核心体验；可在界面下拉菜单一键切换 **AI 降噪（RNNoise · +10ms 算法重叠相加延迟，强效抑制风扇与键盘声）** 或 **底噪门限（传统 · 0ms）**。
  - **双路事件驱动 WASAPI（`Pro Audio` MMCSS）+ SPSC 下行解耦**：渲染与 Wi-Fi 双向 Loopback 内录均采用 `Pro Audio` 线程优先级与事件驱动等待，配合 **±0.15% PI 晶振漂移微调重采样** 与 **7-tap 半带抗混叠 FIR**；Loopback 回调先 `ReleaseBuffer` 再经无锁 SPSC `WifiDownlinkQueue<16>` 交由独立发送线程加密发送，彻底消除实时音频回调阻塞。
  - **闲置零唤醒线程模型 & 后台控制队列**：ADB 监控、USB、蓝牙、Wi-Fi 发现/上行与监听工作线程全部改用 OS 事件/条件变量（`WSAEventSelect` + `WaitForSingleObject` / `condition_variable`）挂起；15 秒 TTL + `NotifyIpInterfaceChange` 缓存子网广播并支持 4 路并发 ADB/BT 探测；耗时设备控制卸载至 COM MTA `ControlWorker` 队列，UI 线程永不卡顿；最小化或隐藏到托盘后自动停掉 UI 定时器（**0 Hz 界面唤醒**）。
- **手表端深度优化（`watch-app/`）**：
  - **实时音频提权 & 低延迟外放**：音频收发线程提升至 `THREAD_PRIORITY_URGENT_AUDIO`（nice `-19`），`WakeLock` 续期下放后台线程且通过无锁 `WifiPeerSnapshot` 消除音频热路径锁竞争；Wi-Fi 双向外放采用 `AudioTrack.Builder` + `PERFORMANCE_MODE_LOW_LATENCY`（失败自动回退）。
  - **USB 抽象本地套接字鉴权 & Wi-Fi 端到端加密**：USB 模式采用 `localabstract:nomi_watchmic_usb`（`LocalServerSocket`）并通过 `SO_PEERCRED` 仅放行 `adbd`（`SHELL_UID` / `root`）；Wi-Fi 采用 v2 双向 HMAC 认证握手 + HKDF-SHA256 独立会话密钥 + 64 包无符号防重放窗口 + Android Keystore AES-256-GCM 封装持久化（含 Wear OS 9 Keymaster 异常降级兜底）。
  - **无线省电门控 & 结构化错误恢复**：断连期间自动释放音频硬件与 `WifiLock`、指数退避广播并在空闲超时后退出；内置 `BridgeError` 结构化异常体系、`AudioRecord` 3 次重试、蓝牙开启自动恢复与 `RecoveryOverlayView` 交互恢复页；常亮策略坚持在 `onCreate()` 一次性设置，杜绝 Wear OS 9 SurfaceFlinger BufferQueue 泄漏。
  - **自适应低帧率 & 降温护屏**：预计算 81 点圆角超椭圆 LUT 与静态云朵 `Path` 缓存；断连/静默/静音自适应降至低帧率，`onPause`/`onStop` 自动停止后台渲染（保持独立 `SurfaceView` + 毫秒级画布自愈看门狗）。

### 5. 真机实测对比（Windows 11 + 小米手表 Wear 3100）

| 指标 | 旧版（Python + PyInstaller） | v1.7+（原生 C++20 + 加密加固 APK） | 实测提升 |
| :--- | :--- | :--- | :--- |
| PC 伴侣可执行文件体积 | 29.9 MB | **单文件静态原生 `.exe`（< 1 MB）** | **~30×–50× 更小** |
| PC 伴侣冷启动（托盘就绪） | ~2,500–3,500 ms | **< 200 ms** | **~15×–20× 更快** |
| PC 托盘 / 最小化空转唤醒 | 14.3 Hz UI + ~60 Hz 线程轮询 | **0 Hz UI / 0 Hz 空闲工作线程唤醒** | **彻底零唤醒** |
| `adb.exe` 轮询子进程数 | 2,400 次/小时（每 1.5s 一次） | **0 次（5037 推送直连）** | **彻底消除** |
| USB 音频通道与鉴权 | 明文 TCP `19681` / 20ms 帧 | **`localabstract` + `SO_PEERCRED` / 10ms 帧** | **低延迟 + 杜绝本地窃听** |
| Wi-Fi 无线通道安全 | 明文 UDP 广播与明文 PCM | **v2 双向认证 + HKDF + 逐包 AES-256-GCM** | **全链路加密防重放** |
| 静音 / 回声互锁发包流量 | 32–96 KB/s（50 pkt/s 全零） | **~23–90 B/s（DTX 心跳）** | **> 500×–2,000× 更省** |
| 手表底座充电实测温度 | 34.0°C | **32.0°C** | **直降 2.0°C** |

### 6. 挂脖防误触与交互指南
- **单击屏幕**：忽略（防止挂脖时衣物蹭屏误触）
- **双击屏幕 / 按侧键**：一键静音 / 取消静音（线性马达单震开麦、双震静音，带顶部胶囊提示）
- **长按屏幕（~0.7s）**：退回模式选择页（可切换 **NOMI / Bloub 云朵** 皮肤、开关「常亮」、切换界面语言或查看/取消 Wi-Fi 密钥配对）
- **旋转表冠**：选模式页统一遍历「皮肤 → 四种模式 → 常亮开关 → 语言 → Wi-Fi 密钥」；连接后 Wi-Fi 项链模式调扬声器音量，其余模式调麦克风增益（带棘轮震感与右侧极简 HUD）

---

## 桌搭提醒与 CLI 自动化

只要 `NomiWatchMic.exe` 正在运行并已连接手表，即可在构建脚本、CI 任务或 AI Agent 完成后，即时向手表推送表情动画、顶部横幅与线性马达震动提醒。

### 启动参数与一次性 CLI 提醒（`NomiWatchMic.exe`）

- **静默最小化到系统托盘启动**：
  ```powershell
  .\NomiWatchMic.exe --minimized
  ```
- **通过本地命名管道发送一次性桌搭提醒**（`\\.\pipe\NomiWatchMic_Alert_v1`）：
  ```powershell
  .\NomiWatchMic.exe --alert <success|error|info|door> "<text>"
  ```
  使用示例：
  ```powershell
  .\NomiWatchMic.exe --alert success "Build OK"
  .\NomiWatchMic.exe --alert error "Unit tests failed"
  .\NomiWatchMic.exe --alert info "AI Agent Done"
  .\NomiWatchMic.exe --alert door "Room door opened"
  ```

### PowerShell 辅助脚本（`scripts/watch-alert.ps1`）

如需在脚本中轻量发送提醒而无需启动主程序，`scripts/watch-alert.ps1` 可直接写入 `\\.\pipe\NomiWatchMic_Alert_v1`（UTF-8 格式 `<kind>|<message>\n`）：

```powershell
.\scripts\watch-alert.ps1 success "Build OK"
.\scripts\watch-alert.ps1 error "Unit tests failed"
.\scripts\watch-alert.ps1 info "AI Agent Done"
.\scripts\watch-alert.ps1 door "Front door pulse"
```

支持的类型包括 `success`、`error`、`info` 与 `door`（可选参数 `-TimeoutMs 1500` 用于控制管道连接超时）。

---

## 目录结构

```text
Micwatch/
├── .github/workflows/                 # 多平台 CI（Linux/Windows 单测 + APK/EXE）、Lint/Cppcheck 与签名 Release 流水线
├── docs/images/                       # Hero 展示图与手表双皮肤 / PC 实机截图
├── AGENTS.md                          # 本地编译、测试验证命令与平台红线规范
├── scripts/
│   ├── watch-alert.ps1                # 通过 \\.\pipe\NomiWatchMic_Alert_v1 发送桌搭提醒的 PowerShell 脚本
│   ├── push-telemetry-to-stitch.mjs   # 可选无 PII 滚动遥测快照上传脚本
│   └── push-telemetry-to-stitch.test.mjs # 遥测上传脚本的 Node.js 单元测试
├── watch-app/                         # 原生零依赖 Wear OS / Android (API 26+) 手表端 Java 源码
│   ├── src/com/nomi/watchmic/
│   │   ├── MainActivity.java          # 四模调度、皮肤/语言/常亮记忆、USB 检测、表冠/马达交互与恢复层
│   │   ├── AudioBridgeService.java    # USB localabstract (UID鉴权) / Wi-Fi AES-256-GCM / BT SPP + DSP / 省电门控
│   │   ├── WifiCrypto.java            # v2 双向握手、HKDF-SHA256、逐包 AES-256-GCM 与 64 包防重放窗口
│   │   ├── WifiKeyStore.java          # Android Keystore AES-256-GCM 密钥封装（含 Wear OS 9 异常降级兜底）
│   │   ├── WifiPairingView.java       # 手表端 6 位 Wi-Fi 配对码输入键盘界面
│   │   ├── NomiFaceView.java          # 368×448/圆表双皮肤宿主、自适应低帧率、手势胶囊与画布自愈
│   │   ├── BloubCloudRenderer.java    # Bloub 云朵皮肤引擎（64段贝塞尔 + 3D切平面眼球 + 软弹物理）
│   │   ├── ModePickerView.java        # 方/圆表模式选择页、皮肤/语言/常亮开关与 Wi-Fi 密钥管理
│   │   ├── RecoveryOverlayView.java   # 权限/音频/网络/蓝牙结构化错误恢复覆盖层
│   │   ├── WatchOverlayView.java      # 手表端横幅、胶囊提示与 HUD 通用覆盖层绘制
│   │   ├── PresenceLightDetector.java # 环境光人来唤醒检测器（区分骤降/骤升与缓慢日光漂移）
│   │   ├── BarometerDoorDetector.java # 气压计室内推门/关门脉冲检测器
│   │   ├── WatchStrings.java          # 纯 Java 自动 / English / 简体中文三态本地化
│   │   ├── MicGainDebouncer.java      # 表冠麦克风增益防抖与批量 IPC/持久化辅助
│   │   └── BridgeError.java / WatchPolicy.java / Skin.java / Mode.java / Protocol.java
│   ├── test/                          # 无 Android SDK 独立 JVM 单元测试套件
│   ├── test.ps1 / test.sh             # 跨平台手表端单测入口
│   └── build.ps1                      # 一键命令行编译、打包、签名 APK（无需 Android Studio）
└── pc-companion-native/               # 原生 C++20 Windows 伴侣（单文件 .exe）
    ├── src/
    │   ├── main.cpp                   # PerMonitorV2 深色/高对比度 GDI+ 面板、手表实验室托盘菜单、快捷键与 CLI 入口
    │   ├── transports.hpp             # ADB 5037 直连 (localabstract) / WinUSB 自愈 / Wi-Fi 加密 / 蓝牙并发探测
    │   ├── wifi_crypto.hpp            # Windows CNG AES-256-GCM / HKDF / PBKDF2 / DPAPI 与 Linux 可移植测试实现
    │   ├── wifi_key_ops.hpp           # Wi-Fi 配对、密钥轮换、取消配对与密钥不匹配状态机
    │   ├── wifi_downlink.hpp          # 无锁 SPSC 下行音频队列（解耦 WASAPI Loopback 回调）
    │   ├── transport_helpers.hpp      # 15s 子网广播缓存、指数退避与 4 路并发 BT/ADB 非阻塞探测
    │   ├── control_worker.hpp         # COM MTA 后台控制与设备枚举串行队列
    │   ├── idle_wait_policy.hpp       # 全线程 OS 事件/条件变量零唤醒调度策略
    │   ├── wasapi_audio.hpp           # 双路事件驱动 Pro Audio WASAPI 渲染、Loopback 与热插拔监听
    │   ├── dsp.hpp                    # 无锁环形缓冲 / PI 晶振漂移重采样 / 7-tap FIR 抗混叠
    │   ├── rnnoise_denoiser.hpp       # 嵌入式 C99 RNNoise 神经网络降噪封装
    │   ├── room_eq.hpp                # 4 段桌面声学参数 EQ 与 0.6s 对数扫频校准器
    │   ├── presence_wake.hpp          # 光感人来唤醒策略与熄屏/唤醒防误触冷却守卫
    │   ├── door_sentinel.hpp          # 气压计推门哨兵策略与 PC 动作（通知 / 暂停媒体 / 老板键）
    │   ├── desk_alert.hpp             # 本地命名管道（\\.\pipe\NomiWatchMic_Alert_v1）服务端与 --alert 客户端
    │   ├── telemetry.hpp              # 实时传感器遥测与无 PII 滚动运行快照采集器
    │   ├── i18n.hpp                   # 自动 / English / 简体中文 PC 界面多语言词表
    │   ├── theme_palette.hpp          # 深色模式与 Windows 高对比度主题色板解析
    │   ├── config.hpp / adb_path.hpp / diagnostics.hpp / monitor_logic.hpp / setup_logic.hpp
    │   ├── ui_layout.hpp / ui_timer_policy.hpp / render_cache.hpp / alert_policy.hpp / protocol.hpp
    │   └── win32_text_file_utils.hpp / app.manifest / app.rc
    ├── tests/                         # 跨平台 C++20 单元测试套件
    └── build.ps1                      # LLVM-MinGW clang++ 一键静态编译 LTO 单文件 .exe
```

> 注：遗留的 Python 3.12 伴侣已归档保留在 git tag [`v1.3.0`](https://github.com/sanwecn/Micwatch/releases/tag/v1.3.0)（可通过 `git checkout v1.3.0` 查看），当前分支仅维护原生 C++20 伴侣 `pc-companion-native/`。

---

## 从源码编译

### 1. 确认前置依赖（VB-Cable 与 ADB）
- **VB-Cable（虚拟麦克风必需）**：若尚未按上方「首次运行前置条件」安装，请先下载并安装 [VB-Cable](https://vb-audio.com/Cable/)（解压后以管理员身份运行 `VBCABLE_Setup_x64.exe`），安装后微信、QQ、Discord、游戏、OBS 及 AI 语音软件均可将 **`CABLE Output (VB-Audio Virtual Cable)`** 当作标准麦克风使用。
- **Android Platform-Tools / `adb.exe`（USB 有线模式与 APK 安装必需）**：确保 `adb.exe` 已安装（如 [Android Platform-Tools](https://developer.android.com/tools/releases/platform-tools) 或 `winget install Google.PlatformTools`）。

### 2. 编译与安装手表端 APK
准备 Android SDK `platforms/android-28` 与 `build-tools`（放置于 `tools/android-sdk/`）以及 JDK 17+ 和 ADB：

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
```

将手表连接 USB 底座并打开 Windows 伴侣 `NomiWatchMic.exe` 后，若检测到手表尚未安装 `com.nomi.watchmic`，顶部「环境准备」引导栏会自动显示 **「安装手表端」** 按钮：点击即可自动识别同目录 `NomiWatchMic.apk`（或弹窗选择 APK 文件），在后台一键完成安装、授予 `RECORD_AUDIO` 权限并启动手表应用。

如需手动通过命令行安装（备选）：

```powershell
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
- **重插只能充电 / 偶发 `offline`**：PC 伴侣已内置 WinUSB Bulk 管道 256 KB 排空 + `CNXN` 同步重置与事件驱动 ADB 自愈看门狗，通常 2–3 秒内会自动恢复；也可直接点击界面右下角 **「刷新设备」** 强制触发一次重置。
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
- **嵌入式 PC 端实时语音降噪**：[Xiph.Org RNNoise](https://github.com/xiph/rnnoise)（BSD-3-Clause License，详见 `pc-companion-native/third_party/rnnoise/COPYING`）
- 开源协议：**MIT License**
