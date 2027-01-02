package android.widget;

import android.content.Context;
import android.graphics.Typeface;
import android.text.TextUtils;
import android.view.View;

public class TextView extends View {
    private CharSequence text = "";
    private int textColor;
    private float textSizeSp = 14f;
    private int minHeight;
    private int minWidth;
    private boolean singleLine;
    private TextUtils.TruncateAt ellipsize;
    public int setTextCount = 0;

    public TextView(Context context) {
        super(context);
    }

    public void setText(CharSequence text) {
        this.text = text;
        this.setTextCount++;
    }
    public CharSequence getText() { return text; }
    public void setTextColor(int color) { this.textColor = color; }
    public int getTextColor() { return textColor; }
    public void setTextSize(int unit, float size) { this.textSizeSp = size; }
    public float getTextSize() { return textSizeSp; }
    public void setTypeface(Typeface tf) {}
    public void setGravity(int gravity) {}
    public void setLineSpacing(float add, float mult) {}
    public void setEllipsize(TextUtils.TruncateAt where) { this.ellipsize = where; }
    public TextUtils.TruncateAt getEllipsize() { return ellipsize; }
    public void setSingleLine(boolean singleLine) { this.singleLine = singleLine; }
    public boolean isSingleLine() { return singleLine; }
    public void setMinHeight(int minPixels) { this.minHeight = minPixels; }
    public int getMinHeight() { return minHeight; }
    public void setMinWidth(int minPixels) { this.minWidth = minPixels; }
    public int getMinWidth() { return minWidth; }
}
