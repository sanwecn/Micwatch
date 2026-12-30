package android.hardware;

public class Sensor {
    public static final int TYPE_LIGHT = 5;
    public static final int TYPE_PRESSURE = 6;
    private final int type;
    private final boolean wakeUp;

    public Sensor(int type, boolean wakeUp) {
        this.type = type;
        this.wakeUp = wakeUp;
    }

    public int getType() {
        return type;
    }

    public boolean isWakeUpSensor() {
        return wakeUp;
    }
}
