package android.hardware;

public class SensorEvent {
    public final float[] values;
    public Sensor sensor;
    public long timestamp;

    public SensorEvent(int valueSize) {
        this.values = new float[valueSize];
    }
}
