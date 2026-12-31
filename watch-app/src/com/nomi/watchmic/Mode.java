package com.nomi.watchmic;

public enum Mode {
    NONE(0, "未选择", "None"),
    USB(1, "USB 麦克风", "USB Mic"),
    WIFI(2, "Wi-Fi 项链", "Wi-Fi Duplex"),
    WIFI_MIC(3, "Wi-Fi 纯麦", "Wi-Fi Mic"),
    BLUETOOTH(4, "蓝牙纯麦", "BT Mic");

    public final int wireCode;
    public final String label;
    public final String waitingLabel;
    public final String labelEn;
    public final String waitingLabelEn;

    Mode(int wireCode, String label, String labelEn) {
        this.wireCode = wireCode;
        this.label = label;
        this.waitingLabel = label + " · 等待连接";
        this.labelEn = labelEn;
        this.waitingLabelEn = labelEn + " · Waiting";
    }

    public String getLabel() {
        return WatchStrings.modeLabel(this);
    }

    public String getLabel(WatchStrings.Lang lang) {
        return WatchStrings.modeLabel(this, lang);
    }

    public String getWaitingLabel() {
        return WatchStrings.modeWaitingLabel(this);
    }

    public String getWaitingLabel(WatchStrings.Lang lang) {
        return WatchStrings.modeWaitingLabel(this, lang);
    }
}
