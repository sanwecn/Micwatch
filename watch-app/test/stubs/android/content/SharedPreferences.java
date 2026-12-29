package android.content;

import java.util.HashMap;
import java.util.Map;

public interface SharedPreferences {
    String getString(String key, String defValue);
    float getFloat(String key, float defValue);
    boolean getBoolean(String key, boolean defValue);
    Editor edit();

    interface Editor {
        Editor putString(String key, String value);
        Editor putFloat(String key, float value);
        Editor putBoolean(String key, boolean value);
        Editor remove(String key);
        void apply();
        boolean commit();
    }

    class InMemory implements SharedPreferences {
        private final Map<String, Object> values = new HashMap<>();

        @Override
        public synchronized String getString(String key, String defValue) {
            Object v = values.get(key);
            return (v instanceof String) ? (String) v : defValue;
        }

        @Override
        public synchronized float getFloat(String key, float defValue) {
            Object v = values.get(key);
            return (v instanceof Float) ? (Float) v : defValue;
        }

        @Override
        public synchronized boolean getBoolean(String key, boolean defValue) {
            Object v = values.get(key);
            return (v instanceof Boolean) ? (Boolean) v : defValue;
        }

        @Override
        public Editor edit() {
            return new Editor() {
                private final Map<String, Object> pending = new HashMap<>();
                private final Map<String, Boolean> removals = new HashMap<>();

                @Override
                public Editor putString(String key, String value) {
                    removals.remove(key);
                    pending.put(key, value);
                    return this;
                }

                @Override
                public Editor putFloat(String key, float value) {
                    removals.remove(key);
                    pending.put(key, value);
                    return this;
                }

                @Override
                public Editor putBoolean(String key, boolean value) {
                    removals.remove(key);
                    pending.put(key, value);
                    return this;
                }

                @Override
                public Editor remove(String key) {
                    pending.remove(key);
                    removals.put(key, Boolean.TRUE);
                    return this;
                }

                @Override
                public void apply() {
                    commit();
                }

                @Override
                public boolean commit() {
                    synchronized (InMemory.this) {
                        for (String k : removals.keySet()) {
                            values.remove(k);
                        }
                        for (Map.Entry<String, Object> e : pending.entrySet()) {
                            if (e.getValue() == null) {
                                values.remove(e.getKey());
                            } else {
                                values.put(e.getKey(), e.getValue());
                            }
                        }
                    }
                    return true;
                }
            };
        }
    }
}
