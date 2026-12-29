package android.content;

import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

public interface SharedPreferences {
    String getString(String key, String defValue);
    Editor edit();

    interface Editor {
        Editor putString(String key, String value);
        Editor remove(String key);
        Editor clear();
        void apply();
        boolean commit();
    }

    final class InMemory implements SharedPreferences {
        private final Map<String, String> values = new HashMap<>();

        @Override
        public synchronized String getString(String key, String defValue) {
            return values.containsKey(key) ? values.get(key) : defValue;
        }

        @Override
        public Editor edit() {
            return new Editor() {
                private final Map<String, String> pending = new HashMap<>();
                private final Set<String> removals = new HashSet<>();
                private boolean clearAll = false;

                @Override
                public Editor putString(String key, String value) {
                    removals.remove(key);
                    pending.put(key, value);
                    return this;
                }

                @Override
                public Editor remove(String key) {
                    pending.remove(key);
                    removals.add(key);
                    return this;
                }

                @Override
                public Editor clear() {
                    clearAll = true;
                    pending.clear();
                    removals.clear();
                    return this;
                }

                @Override
                public void apply() {
                    commit();
                }

                @Override
                public boolean commit() {
                    synchronized (InMemory.this) {
                        if (clearAll) {
                            values.clear();
                        }
                        for (String r : removals) {
                            values.remove(r);
                        }
                        values.putAll(pending);
                    }
                    return true;
                }
            };
        }
    }
}
