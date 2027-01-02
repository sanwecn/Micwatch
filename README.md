<p align="center">
  <img src="docs/images/hero-banner.jpg" alt="Micwatch Hero Banner" width="100%" />
</p>

<h1 align="center">Micwatch</h1>

<p align="center">
  <strong>把小米手表（Mi Watch / Wear OS）变成 Windows 四模超低延迟麦克风 & 桌搭双皮肤伴侣（NOMI / Bloub 云朵）</strong>
</p>

<p align="center">
  <a href="https://github.com/sanwecn/Micwatch/releases/latest">
    <img src="https://img.shields.io/badge/Release-latest%20(APK%20%2B%20EXE)-111827?style=flat-square&logo=github" alt="Latest Release" />
  </a>
  <img src="https://img.shields.io/badge/PC%20Companion-Native%20C%2B%2B20-0f172a?style=flat-square" alt="Native C++20" />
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
      <sub><strong>原生 C++20 Windows 伴侣（单文件）</strong><br />PerMonitorV2 深色 GDI+ 面板 · 四模自适应折叠 · <code>IMMNotificationClient</code> 热插拔 · Wi-Fi AES-256-GCM 加密 · 防啸叫门控 · 托盘/最小化零唤醒</sub>
    </td>
  </tr>
</table>

---

## 一键下载预编译包（免编译）

前往 **[GitHub 最新发布页](https://github.com/sanwecn/Micwatch/releases/latest)** 直接下载预编译双端安装包（含 `SHA256SUMS.txt` 校验），或按文末说明一键从源码编译：

> **[v1.8.2 更新日志](docs/releases/v1.8.2.md)**　请同步更新手表 APK 和 Windows EXE，以使用统一的全屏提醒、三套云朵动效和新版 Wi-Fi 配对流程。房间 EQ 校准需要 USB 连接。

> **v1.6.0 协议安全升级提示**：本版本将 USB 通道升级为带 `SO_PEERCRED` UID 鉴权的抽象本地套接字（`localabstract:nomi_watchmic_usb`），并将 Wi-Fi UDP 升级为双向认证 + HKDF-SHA256 + 逐包 AES-256-GCM 加密传输。**请同步更新手表端 APK 与 Windows 客户端**；首次使用 Wi-Fi 模式前，支持以下两种方式完成 256-bit Wi-Fi 密钥配对（双端均支持在界面查看密钥指纹、轮换密钥或取消配对）：
> 1. **免 ADB 6 位配对码配对**：在 Windows 客户端切至 Wi-Fi 模式查看/输入 6 位配对码，并在手表端选择 Wi-Fi 模式后于配对键盘输入相同 6 位码，双端本地通过 PBKDF2-HMAC-SHA256 派生一致的 256-bit 加密密钥并立即开始局域网直连。
> 2. **USB 一次插线自动同步**：将手表插一次 USB 底座连接，即可通过安全通道自动同步随机 256-bit Wi-Fi 密钥，后续切至 Wi-Fi 无需手动输入配对码。

- **`NomiWatchMic.exe`**：Windows 原生 C++20 单文件绿软，无需 Python / 运行库，双击即用（支持 `--minimized` 静默托盘自启、PerMonitorV2 高分屏深色界面、WASAPI 设备热插拔、Wi-Fi AES-256-GCM 加密与 DPAPI 密钥管理、三档缓冲预设与丢帧统计、本机试音监听、防啸叫门控与一键导出诊断报告）。
- **`NomiWatchMic.apk`**：小米手表 / Wear OS (API 26+) 安装包，内置 **NOMI** 与 **Bloub 云朵** 双皮肤、圆/方表盘适配、手势提示与错误恢复覆盖层、USB 抽象套接字鉴权、Wi-Fi AES-256-GCM 加密与 Keystore 密钥存储、无线省电门控及「仅 USB 底座 / 用户设置常亮」策略。将 `NomiWatchMic.apk` 放在 `NomiWatchMic.exe` 同目录（或点击弹窗选择 APK）后，插上 USB 底座即可在 Windows 伴侣顶部引导栏点击 **「安装手表端」** 一键完成安装、授予录音权限并启动，也支持手动执行 `adb install -r NomiWatchMic.apk`。

### 首次运行前置条件（Windows）
- **虚拟声卡 VB-Cable（必需）**：下载并安装免费的 [VB-Cable](https://vb-audio.com/Cable/)（解压后以管理员身份运行 `VBCABLE_Setup_x64.exe`），用于将手表拾音安全路由为系统虚拟麦克风 **`CABLE Output (VB-Audio Virtual Cable)`**。未安装时，`NomiWatchMic.exe` 会自动暂停扬声器输出以防止啸叫，并在主窗口顶部提供一键下载与重新检测引导。
- **Android Platform-Tools / `adb.exe`** 用于 USB 有线直连、USB 自动同步密钥、安装手表 APK 以及上传或重置提醒音。可安装 [Android Platform-Tools](https://developer.android.com/tools/releases/platform-tools) 或执行 `winget install Google.PlatformTools`。使用 Wi-Fi 配对码或蓝牙连接本身无需 ADB。

### 手表提醒

在电脑托盘的 **手表实验室 → 测试提醒** 可预览。推门哨兵、Codex / Antigravity、声学 EQ 校准结果和自定义消息共用同一套提醒。发送自定义消息无需开启推门哨兵。

```powershell
.\scripts\watch-alert.ps1 "会议还有五分钟"
.\scripts\watch-alert.ps1 "构建完成" -CompanionPath "C:\Micwatch\NomiWatchMic.exe"
.\pc-companion-native\dist\NomiWatchMic.exe --alert "构建需要确认"
```

`scripts\watch-alert.ps1` 会委托给 `NomiWatchMic.exe` 发送提醒，并按顺序自动查找可执行文件：脚本同目录 → 脚本上级目录（仓库根目录）→ `pc-companion-native\dist\NomiWatchMic.exe` → `PATH`。如果现有用户仅单独保存了脚本或把发布版 `NomiWatchMic.exe` 放在其他目录，请通过 `-CompanionPath "<路径>\NomiWatchMic.exe"` 显式指定，或将 `NomiWatchMic.exe` 放到脚本同目录 / 加入 `PATH`。 `-TimeoutMs`（默认 `1500` ms）会原样透传给 `--alert-timeout-ms` 并作为本次等待超时。

提醒使用当前皮肤的全屏动画和双振，消息显示在屏幕底部。云朵皮肤的弹跳、追逐和美漫冲击动作每三次随机各播放一次，相邻两次不重复。提醒持续 4 秒，前 600 毫秒防误触，之后轻触屏幕任意位置即可停止。手表会请求亮屏，锁屏显示受系统限制。手表界面未绑定服务时，使用系统通知和双振。旧脚本的 `success`、`error`、`info`、`door` 和 `strong` 前缀仍可使用，均触发同一提醒。

如需自定义提醒音，请用 USB 底座连接手表并授权调试，在 **手表实验室 → 上传提醒音 (USB)** 选择文件（子菜单会显示当前生效的提醒音状态）。支持 MP3、M4A、AAC、WAV、OGG、FLAC，最大 20 MiB。由于全屏提醒固定持续 4 秒，**建议使用开头即有声音的短片段**，避免较长前奏导致试听窗口内听不到声音。声音使用手表的**媒体音量**，试听前请确认手表媒体音量未静音（若媒体音量为 0 或音频无法解码，手表全屏提醒底部会直接提示原因），切换到无线连接后仍可播放。之前上传的推门提示音自动沿用。选择 **恢复默认提醒音 (USB)** 可移除自定义文件。未上传或播放失败时使用系统提示音。

#### Codex / Antigravity 任务完成提醒（可选）

[watch_completion.py](scripts/watch_completion.py) 原生支持 **Codex** 与 **Antigravity** 的 `Stop` 完成钩子。Windows 用户可将脚本复制到固定目录（例如 `C:\Micwatch\hooks`），用 `--print-config` 自动探测当前 Python、脚本与同目录/上级目录的 `NomiWatchMic.exe` 路径并生成可直接复制的 JSON 片段：

```powershell
# 生成 Codex 配置片段（合并到 %USERPROFILE%\.codex\hooks.json）
python C:\Micwatch\hooks\watch_completion.py Codex C:\Micwatch\NomiWatchMic.exe --print-config

# 生成 Antigravity 配置片段（合并到 Antigravity 钩子配置）
python C:\Micwatch\hooks\watch_completion.py Antigravity C:\Micwatch\NomiWatchMic.exe --print-config
```

若省略 `NomiWatchMic.exe` 路径，`--print-config` 会自动探测脚本同目录或上级目录中的 `NomiWatchMic.exe`。生成的配置结构如下（保留已有钩子和 `config.toml` 中的 `notify`）：

```json
{
  "hooks": {
    "Stop": [{
      "hooks": [{
        "type": "command",
        "command": "C:\\Python312\\python.exe -I -B \"C:\\Micwatch\\hooks\\watch_completion.py\" Codex \"C:\\Micwatch\\NomiWatchMic.exe\"",
        "timeout": 5
      }]
    }]
  }
}
```

配置完成后，建议先运行自检校验路径、语言与文案，并在电脑端已运行时加 `--send-test` 验证写入电脑端管道（返回 0 仅说明写入电脑端管道成功，不能用来判断手表在线或已收到；异常时会向 stderr 打印具体原因并返回非零退出码）：

```powershell
python C:\Micwatch\hooks\watch_completion.py Codex C:\Micwatch\NomiWatchMic.exe --check
python C:\Micwatch\hooks\watch_completion.py Codex C:\Micwatch\NomiWatchMic.exe --check --send-test
```

**双语文案与自定义提示**：默认按 `--lang <auto|zh|en>` → 环境变量 `MICWATCH_HOOK_LANG` → 电脑端 `%APPDATA%\NomiWatchMic\config.ini` 的 `language` 设置 → 系统语言自动选择中文（`Codex 任务完成` / `Antigravity 任务完成`）或英文（`Codex task complete` / `Antigravity task complete`）；也可在命令行追加 `--lang en` / `--lang zh` 或 `--message "Build done"` 覆盖默认文案（若自定义消息以 `-` 开头请写作 `--message=--ready`；配合 `--print-config` 会一并写入生成命令）。

在 Codex 的 `/hooks`（或 Antigravity 钩子管理）中核对并信任这条命令即可生效。脚本会读取并解析 stdin 传入的完整钩子事件以判断是否完成，但不会转发对话正文，只在脚本目录保存最近一次成功写入管道的标识摘要用于防重；正常钩子模式下发生异常会静默返回 `{}`，不会阻塞宿主会话。要停用提醒，在对应钩子管理界面禁用这一项即可。

### 气压计推门哨兵

1. 更新手表 APK 和 Windows 客户端，保持两端连接。右键 Windows 托盘图标，进入 **手表实验室 → 气压计推门哨兵**。手表需配有气压计，并开启应用内的传感器。
2. 点击 **测试推门哨兵 (模拟演练)** 可模拟气压变化，手表会显示气压差，不会触发电脑的媒体按键或老板键。

气压变化也可能来自关门或气流，可在菜单中调整灵敏度。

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

    subgraph PC["Windows 原生 C++20 伴侣"]
        PI["无锁环形缓冲 + ±0.15% PI 晶振漂移重采样<br/>config.ini 持久化 · System32 安全加载"]
        WASAPI["双路事件驱动 Pro Audio WASAPI<br/>(仅 Wi-Fi 双向按需开启 Loopback)"]
        VBC["VB-Cable 虚拟麦克风<br/>(CABLE Output) · 零泄漏 GDI 托盘"]
    end

    MIC --> USB & WIFI & BT
    MIC -. "AGC 前超噪底平滑能量" .-> NOMI
    USB & WIFI & BT --> PI --> WASAPI --> VBC
    WASAPI -- "仅 Wi-Fi 双工模式回传" --> WIFI --> SPK
    SPK -. "Wi-Fi 双向外放能量" .-> NOMI
```

---

## 核心特性

### 1. 四种连接模式
- **USB 麦克风（48kHz · 10ms 帧 · 超低延迟）**：插上 USB 充电底座打开 App 自动进入；电脑端直连 ADB 协议端口 `127.0.0.1:5037`（`host:track-devices` 事件推送 + `localabstract:nomi_watchmic_usb` 抽象套接字音频直通），手表端通过 `SO_PEERCRED` 严格校验对端 UID（仅允许 `adbd`），**0 `adb.exe` 轮询子进程**、无需 `adb forward`、边充边用全天挂机，并在首次连入时自动通过 USB 通道安全同步 256-bit Wi-Fi 密钥。
- **Wi-Fi 双工模式（16kHz 双向听 + 说 · AES-256-GCM 加密）**：局域网 v2 双向 HMAC 认证发现 + 记忆手表 IP 单播直连（连上后立即停止广播并锁定对端 IP），每次会话通过 HKDF-SHA256 派生独立方向密钥与 4 字节 Nonce 盐值，逐包 AES-256-GCM 加密并提供 64 包滑动窗口防重放。手表麦克风拾音送入电脑虚拟麦，电脑通过原生 WASAPI Loopback + **7-tap 半带抗混叠 FIR 滤波** + 无锁 SPSC 下行队列回传手表扬声器；内置**双端防回声互锁**，彻底消除外放自激死循环。
- **Wi-Fi 无外放 / 纯麦模式（16kHz 无线纯收音 · AES-256-GCM 加密）**：适合桌搭有独立音箱/耳机、仅需无线收音的场景。手表端**不打开 `AudioTrack`、不切扬声器路由、关闭回声互锁**（电脑出声绝不截断你的语音）；电脑端自动识别手表 `FLAG_DUPLEX=0` 或由 PC 界面手动切至 **「Wi-Fi 无外放」**，**彻底关闭 WASAPI Loopback 内录**，仅每 1.2s 发送 31 字节 AES-256-GCM 认证心跳保活，零内录开销且更省电。
- **蓝牙纯麦模式（无网离线）**：基于 Classic Bluetooth SPP（RFCOMM）协议直连 Windows 蓝牙，电脑端采用**缓存通道优先 + 原生 Windows SDP（`WSALookupServiceBeginW(NS_BTH)`）+ 4 路非阻塞并发回退探测**，重连秒级直达，切模式/退出 < 200ms 瞬时取消。

### 2. 双皮肤桌搭伴侣（NOMI & Bloub 云朵）
- **原版 NOMI 皮肤**：纯黑无边框冰白单色表情（含待机微笑、眨眼、好奇、哈欠、连接挥手、静音嘘声等微交互），视觉能量取自 **AGC 前原始 `rawRms` 减自适应环境噪底**，仅在真实声源高于底噪时边缘浮现极细单色微波动圆角方环（~2.5px）。
- **Bloub 云朵皮肤**：基于开源项目 [meowsora/bloub](https://github.com/meowsora/bloub)（MIT）的 `cloud` 64 段三次贝塞尔轮廓与深色主题蓝 `#1F87FC` 打造，完整移植 3D 切平面眼球投影、线性加法（`PorterDuff.Mode.ADD`）平滑过渡、静音麦标与软弹 `squash & stretch` 物理动态；静默呼吸可爱，说话/拾音时云朵轻晃抬眼并浮现克制蓝云光环，静音自动切为低饱和灰蓝闭眼态。
- **一键切换与完整表盘适配**：适配方屏（368×448）与圆形/带下巴 Wear OS 表盘；长按屏幕回到模式选择页，点击右上角 **「⇄ NOMI / ⇄ 云朵」** 胶囊按钮（或旋转表冠统一遍历皮肤 / 四种模式 / 常亮开关 / Wi-Fi 密钥管理）即可即时切换并持久化记忆。

### 3. 第一性原理极限优化与安全加固（手表端 + 原生 PC 端）
- **原生 C++20 PC 伴侣（`pc-companion-native/`）**：
  - 单一静态编译 `.exe`，零 Python/NumPy/Pillow/Tk 依赖、零解压冷启动；启动即启用 `SetSearchPathMode` 与 `System32` DLL 加载隔离，并强化 `adb.exe` 可信目录白名单查找与 `CreateProcessW` 参数构造。
  - **全链路安全存储与配置持久化**：连接模式、音频/蓝牙/网卡设备、缓冲预设、增益、降噪与防回声选项采用**单遍解析与原子写入**保存至 `%APPDATA%\NomiWatchMic\config.ini`；256-bit Wi-Fi 密钥通过 **Windows DPAPI** 加密保存至 `wifi_psk.bin`；支持 `IMMNotificationClient` 设备热插拔无缝刷新、防啸叫门控、本机试音监听与一键导出 256 条内存环形诊断报告。
  - **嵌入式 PC 端实时语音降噪（可选）**：静态内嵌 BSD-3-Clause C99 RNNoise 神经网络降噪，无需外部 DLL。默认**关闭（原始人声 · 0ms 额外延迟）**以保留 USB 10ms 超低延迟核心体验；可在界面下拉菜单一键切换 **AI 降噪（RNNoise · +10ms 算法重叠相加延迟，强效抑制风扇与键盘声）** 或 **底噪门限（传统 · 0ms）**。
  - **双路事件驱动 WASAPI（`Pro Audio` MMCSS）+ SPSC 下行解耦**：渲染与 Wi-Fi 双向 Loopback 内录均采用 `Pro Audio` 线程优先级与事件驱动等待，配合 **±0.15% PI 晶振漂移微调重采样** 与 **7-tap 半带抗混叠 FIR**；Loopback 回调先 `ReleaseBuffer` 再经无锁 SPSC `WifiDownlinkQueue<16>` 交由独立发送线程加密发送，彻底消除实时音频回调阻塞。
  - **闲置零唤醒线程模型 & 后台控制队列**：ADB 监控、USB、蓝牙、Wi-Fi 发现/上行与监听工作线程全部改用 OS 事件/条件变量（`WSAEventSelect` + `WaitForSingleObject` / `condition_variable`）挂起；15 秒 TTL + `NotifyIpInterfaceChange` 缓存子网广播并支持 4 路并发 ADB/BT 探测；耗时设备控制卸载至 COM MTA `ControlWorker` 队列，UI 线程永不卡顿。
  - **PerMonitorV2 深色 GDI+ 面板 + 零唤醒托盘/最小化**：头部静态位图与 DPI 级 GDI+ 资源全程缓存复用，无锁 `LiveMeters` 轮询配合脏区域检查；最小化或隐藏到托盘后自动停掉 UI 定时器（**0 Hz 界面唤醒**），四态托盘图标支持低电与意外断连告警。
- **手表端深度优化（`watch-app/`）**：
  - **实时音频提权 & 低延迟外放**：音频收发线程提升至 `THREAD_PRIORITY_URGENT_AUDIO`（nice `-19`），`WakeLock` 续期下放后台线程且通过无锁 `WifiPeerSnapshot` 消除音频热路径锁竞争；Wi-Fi 双向外放采用 `AudioTrack.Builder` + `PERFORMANCE_MODE_LOW_LATENCY`（失败自动回退）。
  - **USB 抽象本地套接字鉴权**：USB 模式采用 `localabstract:nomi_watchmic_usb`（`LocalServerSocket`）并通过 `SO_PEERCRED` 仅放行 `adbd`（`SHELL_UID` / `root`），配合 Android 9 `Os.poll`、`Os.shutdown` 与 `shutdownInput/Output` 彻底杜绝本地非授权 App 窃听及关闭阻塞。
  - **Wi-Fi 逐包 AES-256-GCM + Android Keystore**：v2 双向 HMAC 认证握手 + HKDF-SHA256 独立会话密钥 + 64 包无符号防重放窗口 + Peer-IP 锁定；256-bit PSK 经 Android Keystore AES-256-GCM 封装持久化（含 Wear OS 9 Keymaster 异常别名重建与 `MODE_PRIVATE` 兜底）。
  - **无线省电门控 & 结构化错误恢复**：断连期间自动释放音频硬件与 `WifiLock`、指数退避广播并在空闲超时后退出；内置 `BridgeError` 结构化异常体系、`AudioRecord` 3 次重试、蓝牙开启自动恢复与 `RecoveryOverlayView` 交互恢复页；常亮策略坚持「仅 USB 底座 / 用户设置常亮」且只在 `onCreate()` 一次性设置，杜绝 Wear OS 9 SurfaceFlinger BufferQueue 泄漏。
  - **自适应低帧率 & 降温护屏**：预计算 81 点圆角超椭圆 LUT 与静态云朵 `Path` 缓存；断连/静默/静音自适应降至低帧率，`onPause`/`onStop` 自动停止后台渲染（保持独立 `SurfaceView` + 毫秒级画布自愈看门狗）。

### 4. 真机实测对比（Windows 11 + 小米手表 Wear 3100）

| 指标 | 旧版（Python + PyInstaller） | v1.6.0（原生 C++20 + 加密加固 APK） | 实测提升 |
| :--- | :--- | :--- | :--- |
| PC 伴侣可执行文件体积 | 29.9 MB | **593 KB**（含完整加密/GDI+/并发探测） | **~50× 更小** |
| PC 伴侣冷启动（托盘就绪） | ~2,500–3,500 ms | **< 200 ms** | **~15×–20× 更快** |
| PC 托盘 / 最小化空转唤醒 | 14.3 Hz UI + ~60 Hz 线程轮询 | **0 Hz UI / 0 Hz 空闲工作线程唤醒** | **彻底零唤醒** |
| `adb.exe` 轮询子进程数 | 2,400 次/小时（每 1.5s 一次） | **0 次（5037 推送直连）** | **彻底消除** |
| USB 音频通道与鉴权 | 明文 TCP `19681` / 20ms 帧 | **`localabstract` + `SO_PEERCRED` / 10ms 帧** | **低延迟 + 杜绝本地窃听** |
| Wi-Fi 无线通道安全 | 明文 UDP 广播与明文 PCM | **v2 双向认证 + HKDF + 逐包 AES-256-GCM** | **全链路加密防重放** |
| 静音 / 回声互锁发包流量 | 32–96 KB/s（50 pkt/s 全零） | **~23–90 B/s（DTX 心跳）** | **>500×–2,000× 更省** |
| 手表底座充电实测温度 | 34.0°C | **32.0°C** | **直降 2.0°C** |

### 5. 挂脖防误触与交互指南
- **单击屏幕**：忽略（防止挂脖时衣物蹭屏误触）
- **双击屏幕 / 按侧键**：一键静音 / 取消静音（线性马达单震开麦、双震静音，带顶部胶囊提示）
- **长按屏幕（~0.7s）**：退回模式选择页（可切换 **NOMI / Bloub 云朵** 皮肤、开关「常亮」或查看/取消 Wi-Fi 密钥配对）
- **旋转表冠**：选模式页统一遍历「皮肤 → 四种模式 → 常亮开关 → Wi-Fi 密钥」；连接后 Wi-Fi 双工模式调扬声器音量，其余模式调麦克风增益（带棘轮震感与右侧极简 HUD）

---

## 目录结构

```text
Micwatch/
├── .github/workflows/          # 多平台 CI（Linux/Windows 单测+APK/EXE）、Lint/Cppcheck 与签名 Release 流水线
├── docs/images/                # Hero 展示图与手表双皮肤 / PC 实机截图
├── AGENTS.md                   # 本地编译、测试验证命令与平台红线规范
├── watch-app/                  # 原生零依赖 Wear OS / Android (API 26+) 手表端 Java 源码
│   ├── src/com/nomi/watchmic/
│   │   ├── MainActivity.java        # 四模调度、皮肤/常亮记忆、USB 检测、表冠/马达交互、恢复层与画布自愈
│   │   ├── AudioBridgeService.java  # USB localabstract(UID鉴权) / Wi-Fi AES-256-GCM / BT SPP + DSP / 省电门控
│   │   ├── WifiCrypto.java          # v2 双向握手、HKDF-SHA256、逐包 AES-256-GCM 与 64 包防重放窗口
│   │   ├── WifiKeyStore.java        # Android Keystore AES-256-GCM 密钥封装（含 Wear OS 9 异常降级兜底）
│   │   ├── NomiFaceView.java        # 368×448/圆表双皮肤宿主、自适应低帧率、手势胶囊与画布自愈
│   │   ├── BloubCloudRenderer.java  # Bloub 云朵皮肤引擎（64段贝塞尔 + 3D切平面眼球 + 软弹物理）
│   │   ├── ModePickerView.java      # 方/圆表模式选择页、皮肤切换、常亮开关与 Wi-Fi 密钥管理
│   │   ├── RecoveryOverlayView.java # 权限/音频/网络/蓝牙结构化错误恢复覆盖层
│   │   ├── BridgeError.java / WatchPolicy.java / Skin.java / Mode.java / Protocol.java
│   ├── test/                        # 12 套无 SDK 独立 JVM 单测（含 UsbPeerUidAuthTest / WifiCryptoTest 等）
│   ├── test.ps1 / test.sh           # 跨平台手表端单测入口
│   └── build.ps1                    # 一键命令行编译、打包、签名 APK（无需 Android Studio）
└── pc-companion-native/        # 原生 C++20 Windows 伴侣（单文件 .exe）
    ├── src/
    │   ├── main.cpp                 # PerMonitorV2 深色 GDI+ 面板、自适应布局、托盘告警与 Wi-Fi 配对 UI
    │   ├── transports.hpp           # ADB 5037 直连(localabstract) / WinUSB 自愈 / Wi-Fi 加密 / 蓝牙并发探测
    │   ├── wifi_crypto.hpp          # Windows CNG AES-256-GCM / HKDF / PBKDF2 / DPAPI 与 Linux 可移植测试实现
    │   ├── wifi_downlink.hpp        # 无锁 SPSC 下行音频队列（解耦 WASAPI Loopback 回调）
    │   ├── transport_helpers.hpp    # 15s 子网广播缓存、指数退避与 4 路并发 BT/ADB 非阻塞探测
    │   ├── control_worker.hpp       # COM MTA 后台控制与设备枚举串行队列
    │   ├── idle_wait_policy.hpp     # 全线程 OS 事件/条件变量零唤醒调度策略
    │   ├── wasapi_audio.hpp         # 双路事件驱动 Pro Audio WASAPI 渲染、Loopback 与热插拔监听
    │   ├── dsp.hpp                  # 无锁环形缓冲 / PI 晶振漂移重采样 / 7-tap FIR 抗混叠
    │   ├── config.hpp / adb_path.hpp / diagnostics.hpp / monitor_logic.hpp / setup_logic.hpp
    │   └── ui_layout.hpp / ui_timer_policy.hpp / render_cache.hpp / alert_policy.hpp / protocol.hpp
    ├── tests/                       # 17 套跨平台 C++20 单测（含加密互通、零唤醒、并发探测、DSP 与布局测试）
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
