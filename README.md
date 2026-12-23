# Micwatch

把 **小米手表（Mi Watch / Wear OS）** 变成 Windows 电脑的 **三模无线麦克风 & 挂脖 AI 随身伴侣**，配备原生适配 `368×448` 方形 AMOLED 屏的 **蔚来 NOMI 风格单色流体表情引擎**。

## 核心特性

### 1. 三种连接模式
- **USB 麦克风（48kHz 超低延迟）**：插上 USB 线打开 App 自动进入，通过 ADB TCP 隧道直连电脑虚拟声卡，零无线干扰、边充边用。
- **Wi-Fi 项链模式（双向听 + 说）**：局域网 UDP 自动发现 + 记忆手表 IP 单播直连（免输 IP）。手表麦克风拾音送入电脑虚拟麦，同时电脑通过 WASAPI Loopback 抓取系统或指定软件声音回传给手表扬声器，挂在脖子上即可实现实时 AI 语音对话/通话；内置**双端防回声互锁**，彻底消除外放自激死循环。
- **蓝牙纯麦模式（无网离线）**：基于 Classic Bluetooth SPP（RFCOMM）协议直连 Windows 蓝牙，脱离 Wi-Fi 也能当无线麦克风。

### 2. 专为手表优化的音频引擎
- **广播级自适应 AGC + 高通滤噪 + 软限幅**：针对小米手表低灵敏度硬件 MEMS 麦（原生约 `-41 dB`）定制 80Hz 高通滤波、24× 基准动态 AGC（8×–50× 快压慢放）与 `tanh` 软限幅，正常距离说话响亮清晰、近距离不破音。
- **60ms 抗抖动预缓冲（Jitter Buffer）**：消除 USB/Wi-Fi 微小网络抖动导致的 WASAPI 欠载失真。
- **双端防回声互锁**：手表端（360ms 声学尾音窗口 + 40ms 平滑淡入 + AGC 冻结）配合电脑端（420ms 往返互锁），防止 2cm 近距扬声器与麦克风产生啸叫或自我打断。

### 3. 蔚来 NOMI 风格单色流体表情（`368×448` 方形屏适配）
- **极简单色防烧屏**：纯黑 `#000000` AMOLED 底色 + 单一冰白 `#EAF4FF` 柔光，持续无感利萨如微像素漂移。
- **圆角方形流体光环**：贴合 `368×448` 方形表盘圆角边界，连接时彗星流光绕边、说话时倾听波纹呼吸起伏。
- **拟人化手势与多维微表情**：
  - 连接成功：弯月笑眼 + 挥手打招呼
  - 倾听说话：歪头聚焦 + 侧耳倾听小手 + 声波弧
  - 扬声器发声：弯月笑眼 + 高斯收尾流体声波丝带 + 律动双小手
  - 静音：闭眼 + “嘘”手势
  - 等待连接：托腮思考 + 仰望眼神 + 彗星光环
  - 待机陪伴：自然连眨眼、3D 球面视差扫视、微笑、眨单眼、好奇挑眉、打哈欠
- **独立 `SurfaceView` + 自动画布自愈看门狗**：针对骁龙 Wear 3100（Android 9）底层 `SurfaceFlinger` 缓冲槽偶发卡死缺陷，检测到 `lockCanvas()` 失败自动毫秒级无感热替换画布，音画持久不卡死。

### 4. 挂脖防误触交互
- **单击屏幕**：忽略（防止挂脖时衣物蹭屏误触）
- **双击屏幕 / 按侧键**：一键静音 / 取消静音（线性马达单震开麦、双震静音）
- **长按屏幕（~0.7s）**：退回三模选择页
- **旋转表冠**：Wi-Fi 模式下调扬声器音量；USB / 蓝牙模式下调麦克风增益（带棘轮震感与右侧极简 HUD，NOMI 眼神会联动右看）

---

## 目录结构

```text
Micwatch/
├── watch-app/           # 原生零依赖 Wear OS / Android (API 28) 手表端 Java 源码与构建脚本
│   ├── src/com/nomi/watchmic/
│   │   ├── MainActivity.java        # 三模调度、USB 自动检测、表冠/马达交互与画布自愈
│   │   ├── AudioBridgeService.java  # USB TCP / Wi-Fi UDP 双向 / BT SPP + AGC & 防回声互锁
│   │   ├── NomiFaceView.java        # 368x448 方形屏单色流体 NOMI 表情与手势引擎
│   │   ├── ModePickerView.java      # 深色单色三模选择页
│   │   ├── Mode.java
│   │   └── Protocol.java
│   └── build.ps1                    # 一键命令行编译、打包、签名 APK（无需 Android Studio）
└── pc-companion/        # Windows 端伴侣源码（Python 3.12 + Tkinter + pystray + PyAudioWPatch）
    ├── app.py                       # 深色单色控制面板、系统托盘与单实例防重开
    ├── audio_engine.py              # 三模音频桥接、WASAPI Loopback 捕获与 Jitter Buffer
    ├── protocol.py                  # 二进制音频帧协议定义
    ├── requirements.txt
    └── build_exe.ps1                # PyInstaller 打包独立 NomiWatchMic.exe
```

---

## 快速使用

### 1. 安装虚拟声卡 VB-Cable（Windows）
下载并安装免费的 [VB-Cable](https://vb-audio.com/Cable/)（解压后以管理员身份运行 `VBCABLE_Setup_x64.exe`），安装后微信、QQ、Discord、游戏、OBS 及 AI 语音软件均可将 **`CABLE Output (VB-Audio Virtual Cable)`** 当作标准麦克风使用。

### 2. 编译与安装手表端 APK
准备 Android SDK `platforms/android-28` 与 `build-tools`（放置于 `tools/android-sdk/`）以及 JDK 和 ADB：

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/build.ps1
adb install -r watch-app/build/NomiWatchMic.apk
adb shell pm grant com.nomi.watchmic android.permission.RECORD_AUDIO
```

### 3. 运行或打包电脑端伴侣
```powershell
cd pc-companion
python -m venv .venv
.\.venv\Scripts\pip install -r requirements.txt
# 直接运行
.\.venv\Scripts\python app.py
# 或打包为独立 Windows .exe（输出到 pc-companion/dist/NomiWatchMic.exe）
powershell -ExecutionPolicy Bypass -File build_exe.ps1
```

## 开源协议

MIT License
