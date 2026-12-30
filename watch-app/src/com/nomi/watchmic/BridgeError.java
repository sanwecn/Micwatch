package com.nomi.watchmic;

/**
 * Structured error states surfaced from AudioBridgeService and MainActivity
 * to the watch RecoveryOverlayView.
 */
public enum BridgeError {
    MIC_PERMISSION_DENIED(
            "需要麦克风权限",
            "请前往应用设置开启麦克风权限，返回后将自动继续",
            "打开设置",
            true
    ),
    BLUETOOTH_UNAVAILABLE(
            "蓝牙不可用",
            "当前设备不支持蓝牙或蓝牙适配器异常",
            null,
            false
    ),
    BLUETOOTH_DISABLED(
            "蓝牙未开启",
            "开启蓝牙后将自动进入等待连接状态",
            "开启蓝牙",
            true
    ),
    AUDIO_INIT_FAILED(
            "音频初始化失败",
            "麦克风或扬声器暂时不可用，请重试",
            "重试",
            true
    ),
    NETWORK_BIND_FAILED(
            "网络端口占用",
            "Wi-Fi 音频端口初始化失败，请重试",
            "重试",
            true
    );

    public final String title;
    public final String message;
    public final String primaryActionLabel;
    public final boolean defaultRecoverable;

    BridgeError(String title, String message, String primaryActionLabel, boolean defaultRecoverable) {
        this.title = title;
        this.message = message;
        this.primaryActionLabel = primaryActionLabel;
        this.defaultRecoverable = defaultRecoverable;
    }

    public String getTitle() {
        return WatchStrings.errorTitle(this);
    }

    public String getTitle(WatchStrings.Lang lang) {
        return WatchStrings.errorTitle(this, lang);
    }

    public String getMessage() {
        return WatchStrings.errorMessage(this);
    }

    public String getMessage(WatchStrings.Lang lang) {
        return WatchStrings.errorMessage(this, lang);
    }

    public String getPrimaryActionLabel() {
        return WatchStrings.errorAction(this);
    }

    public String getPrimaryActionLabel(WatchStrings.Lang lang) {
        return WatchStrings.errorAction(this, lang);
    }
}
