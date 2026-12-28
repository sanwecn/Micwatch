package com.nomi.watchmic;

public enum Skin {
    NOMI("nomi", "NOMI", "经典纯黑伴侣"),
    BLOUB_CLOUD("bloub_cloud", "Bloub 云朵", "蓝云软弹伴侣");

    public final String id;
    public final String label;
    public final String desc;

    Skin(String id, String label, String desc) {
        this.id = id;
        this.label = label;
        this.desc = desc;
    }

    public Skin next() {
        Skin[] all = values();
        return all[(ordinal() + 1) % all.length];
    }

    public static Skin fromId(String id) {
        if (id != null) {
            for (Skin s : values()) {
                if (s.id.equals(id)) return s;
            }
        }
        return NOMI;
    }
}
