package android.hardware;

public class Sensor {
    public static final int TYPE_LIGHT = 5;
    public static final int TYPE_PRESSURE = 6;
    private final int type;
    private final boolean wakeUp;
    private int fifoMaxEventCount;

    public Sensor(int type, boolean wakeUp) {
        this(type, wakeUp, 0);
    }

    public Sensor(int type, boolean wakeUp, int fifoMaxEventCount) {
        this.type = type;
        this.wakeUp = wakeUp;
        this.fifoMaxEventCount = fifoMaxEventCount;
    }

    public int getType() {
        return type;
    }

    public boolean isWakeUpSensor() {
        return wakeUp;
    }

    public int getFifoMaxEventCount() {
        return fifoMaxEventCount;
    }

    public void setFifoMaxEventCount(int fifoMaxEventCount) {
        this.fifoMaxEventCount = fifoMaxEventCount;
    }
}
