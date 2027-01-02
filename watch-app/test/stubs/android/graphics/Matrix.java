package android.graphics;

public class Matrix {
    public final float[] values = new float[9];

    public void reset() {}
    public void setRotate(float degrees, float px, float py) {}
    public void setScale(float sx, float sy) {}
    public boolean postTranslate(float dx, float dy) { return true; }
    public void setValues(float[] v) {
        System.arraycopy(v, 0, values, 0, Math.min(v.length, 9));
    }
}
