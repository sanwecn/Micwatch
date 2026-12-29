package android.graphics.drawable;

public class GradientDrawable extends Drawable {
    public static final int RECTANGLE = 0;
    public static final int OVAL = 1;

    public int shape;
    public float cornerRadius;
    public int fillColor;
    public int strokeWidth;
    public int strokeColor;

    public void setShape(int shape) { this.shape = shape; }
    public void setCornerRadius(float radius) { this.cornerRadius = radius; }
    public void setColor(int argb) { this.fillColor = argb; }
    public void setStroke(int width, int color) {
        this.strokeWidth = width;
        this.strokeColor = color;
    }
}
