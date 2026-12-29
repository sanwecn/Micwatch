package com.nomi.watchmic;

public enum Skin {
    NOMI("nomi"),
    BLOUB_CLOUD("bloub_cloud");

    public final String id;

    Skin(String id) {
        this.id = id;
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
