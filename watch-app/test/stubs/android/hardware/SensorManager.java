package android.hardware;

import java.util.ArrayList;
import java.util.List;

public class SensorManager {
    public static final int SENSOR_DELAY_FASTEST = 0;
    public static final int SENSOR_DELAY_GAME = 1;
    public static final int SENSOR_DELAY_UI = 2;
    public static final int SENSOR_DELAY_NORMAL = 3;

    public Sensor lightWakeSensor;
    public Sensor lightNonWakeSensor;
    public final List<SensorEventListener> registeredListeners = new ArrayList<>();
    public int registerCalls = 0;
    public int unregisterCalls = 0;

    public Sensor getDefaultSensor(int type) {
        return (type == Sensor.TYPE_LIGHT) ? lightNonWakeSensor : null;
    }

    public Sensor getDefaultSensor(int type, boolean wakeUp) {
        if (type != Sensor.TYPE_LIGHT) return null;
        return wakeUp ? lightWakeSensor : lightNonWakeSensor;
    }

    public boolean registerListener(SensorEventListener listener, Sensor sensor, int samplingPeriodUs) {
        if (listener == null || sensor == null) return false;
        registerCalls++;
        if (!registeredListeners.contains(listener)) {
            registeredListeners.add(listener);
        }
        return true;
    }

    public void unregisterListener(SensorEventListener listener) {
        if (listener == null) return;
        unregisterCalls++;
        registeredListeners.remove(listener);
    }
}
