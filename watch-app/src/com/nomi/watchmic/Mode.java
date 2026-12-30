package com.nomi.watchmic;

public enum Mode {
    NONE("未选择", "None"),
    USB("USB 麦克风", "USB Mic"),
    WIFI("Wi-Fi 项链", "Wi-Fi Duplex"),
    WIFI_MIC("Wi-Fi 纯麦", "Wi-Fi Mic"),
    BLUETOOTH("蓝牙纯麦", "BT Mic");

    public final String label;
    public final String waitingLabel;
    public final String labelEn;
    public final String waitingLabelEn;

    Mode(String label, String labelEn) {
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
