package android.graphics;

public class Paint {
    public static final int ANTI_ALIAS_FLAG = 0x01;
    public static final int FILTER_BITMAP_FLAG = 0x02;

    public enum Style { FILL, STROKE, FILL_AND_STROKE }
    public enum Cap { BUTT, ROUND, SQUARE }
    public enum Join { MITER, ROUND, BEVEL }
    public enum Align { LEFT, CENTER, RIGHT }

    public static class FontMetrics {
        public float top;
        public float ascent = -14f;
        public float descent = 4f;
        public float bottom;
        public float leading;
    }

    private int color = Color.BLACK;
    private int alpha = 255;
    private float strokeWidth = 0f;
    private float textSize = 14f;
    private Style style = Style.FILL;
    private Cap cap = Cap.BUTT;
    private Join join = Join.MITER;
    private Align textAlign = Align.LEFT;
    private Xfermode xfermode;
    private Shader shader;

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

    public void setTextAlign(Align align) { this.textAlign = align; }
    public Align getTextAlign() { return textAlign; }

    public void setTextSize(float size) { this.textSize = size; }
    public float getTextSize() { return textSize; }

    public float measureText(String text) {
        return text != null ? measureText(text, 0, text.length()) : 0f;
    }

    public float measureText(String text, int start, int end) {
        if (text == null || start < 0 || end < start || end > text.length()) {
            return 0f;
        }
        return (end - start) * textSize * 0.6f;
    }

    public float getFontMetrics(FontMetrics metrics) {
        if (metrics != null) {
            metrics.ascent = -textSize * 0.8f;
            metrics.descent = textSize * 0.2f;
        }
        return textSize;
    }

    public Shader setShader(Shader shader) {
        this.shader = shader;
        return shader;
    }
    public Shader getShader() { return shader; }

    public Xfermode setXfermode(Xfermode xfermode) {
        this.xfermode = xfermode;
        return xfermode;
    }
    public Xfermode getXfermode() { return xfermode; }
}
