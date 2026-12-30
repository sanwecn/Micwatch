package com.nomi.watchmic;

public enum Skin {
    NOMI("nomi", "NOMI"),
    BLOUB_CLOUD("bloub_cloud", "Bloub 云朵");

    public final String id;
    public final String label;

    Skin(String id, String label) {
        this.id = id;
        this.label = label;
    }

    public String getLabel() {
        return WatchStrings.skinLabel(this);
    }

    public String getLabel(WatchStrings.Lang lang) {
        return WatchStrings.skinLabel(this, lang);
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
