package android.graphics;

public class Paint {
    public static final int ANTI_ALIAS_FLAG = 0x01;
    public static final int FILTER_BITMAP_FLAG = 0x02;

    public enum Style { FILL, STROKE, FILL_AND_STROKE }
    public enum Cap { BUTT, ROUND, SQUARE }
    public enum Join { MITER, ROUND, BEVEL }

    private int color = Color.BLACK;
    private int alpha = 255;
    private float strokeWidth = 0f;
    private Style style = Style.FILL;
    private Cap cap = Cap.BUTT;
    private Join join = Join.MITER;
    private Xfermode xfermode;

    public Paint() {}
    public Paint(int flags) {}

    public void setColor(int color) {
        this.color = color;
        this.alpha = (color >>> 24) & 0xFF;
    }
    public int getColor() { return color; }

    public void setAlpha(int a) { this.alpha = a; }
    public int getAlpha() { return alpha; }

    public void setStyle(Style style) { this.style = style; }
    public Style getStyle() { return style; }

    public void setStrokeWidth(float width) { this.strokeWidth = width; }
    public float getStrokeWidth() { return strokeWidth; }

    public void setStrokeCap(Cap cap) { this.cap = cap; }
    public void setStrokeJoin(Join join) { this.join = join; }

    public Xfermode setXfermode(Xfermode xfermode) {
        this.xfermode = xfermode;
        return xfermode;
    }
    public Xfermode getXfermode() { return xfermode; }
}
