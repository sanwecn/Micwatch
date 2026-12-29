package com.nomi.watchmic;

public enum Mode {
    NONE("未选择"),
    USB("USB 麦克风"),
    WIFI("Wi-Fi 项链"),
    WIFI_MIC("Wi-Fi 纯麦"),
    BLUETOOTH("蓝牙纯麦");

    public final String label;
    public final String waitingLabel;

    Mode(String label) {
        this.label = label;
        this.waitingLabel = label + " · 等待连接";
    }
}
