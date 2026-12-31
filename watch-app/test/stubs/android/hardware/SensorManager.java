package android.hardware;

import android.os.Handler;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

public class SensorManager {
    public static final int SENSOR_DELAY_FASTEST = 0;
    public static final int SENSOR_DELAY_GAME = 1;
    public static final int SENSOR_DELAY_UI = 2;
    public static final int SENSOR_DELAY_NORMAL = 3;

    public Sensor lightWakeSensor;
    public Sensor lightNonWakeSensor;
    public Sensor pressureSensor;
    public Sensor lastRegisteredSensor;
    public int lastSamplingPeriodUs = -1;
    public int lastMaxReportLatencyUs = -1;
    public final List<SensorEventListener> registeredListeners = new ArrayList<>();
    public final Map<SensorEventListener, Handler> registeredHandlers = new HashMap<>();
    public int registerCalls = 0;
    public int registerWithHandlerCalls = 0;
    public int unregisterCalls = 0;

    public Sensor getDefaultSensor(int type) {
        if (type == Sensor.TYPE_LIGHT) return lightNonWakeSensor;
        if (type == Sensor.TYPE_PRESSURE) return pressureSensor;
        return null;
    }

    public Sensor getDefaultSensor(int type, boolean wakeUp) {
        if (type == Sensor.TYPE_LIGHT) {
            return wakeUp ? lightWakeSensor : lightNonWakeSensor;
        }
        if (type == Sensor.TYPE_PRESSURE) {
            return wakeUp ? null : pressureSensor;
        }
        return null;
    }

    public boolean registerListener(SensorEventListener listener, Sensor sensor, int samplingPeriodUs) {
        return registerListener(listener, sensor, samplingPeriodUs, 0, null);
    }

    public boolean registerListener(SensorEventListener listener, Sensor sensor, int samplingPeriodUs, Handler handler) {
        return registerListener(listener, sensor, samplingPeriodUs, 0, handler);
    }

    public boolean registerListener(
            SensorEventListener listener,
            Sensor sensor,
            int samplingPeriodUs,
            int maxReportLatencyUs,
            Handler handler) {
        if (listener == null || sensor == null) return false;
        registerCalls++;
        lastRegisteredSensor = sensor;
        lastSamplingPeriodUs = samplingPeriodUs;
        lastMaxReportLatencyUs = maxReportLatencyUs;
        if (handler != null) {
            registerWithHandlerCalls++;
            registeredHandlers.put(listener, handler);
        } else {
            registeredHandlers.remove(listener);
        }
        if (!registeredListeners.contains(listener)) {
            registeredListeners.add(listener);
        }
        return true;
    }

    public void unregisterListener(SensorEventListener listener) {
        if (listener == null) return;
        unregisterCalls++;
        registeredListeners.remove(listener);
        registeredHandlers.remove(listener);
    }
}
