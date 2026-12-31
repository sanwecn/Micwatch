package android.os;

import java.util.ArrayList;
import java.util.List;

public class Vibrator {
    public boolean hasVibratorResult = true;
    public final List<VibrationEffect> vibratedEffects = new ArrayList<>();

    public boolean hasVibrator() {
        return hasVibratorResult;
    }

    public synchronized void vibrate(VibrationEffect effect) {
        vibratedEffects.add(effect);
    }

    public synchronized int getVibrateCount() {
        return vibratedEffects.size();
    }

    public synchronized VibrationEffect getLastEffect() {
        if (vibratedEffects.isEmpty()) {
            return null;
        }
        return vibratedEffects.get(vibratedEffects.size() - 1);
    }

    public synchronized void clear() {
        vibratedEffects.clear();
    }
}
