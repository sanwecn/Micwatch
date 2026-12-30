package android.widget;

import android.content.Context;
import android.graphics.Typeface;
import android.text.TextUtils;
import android.view.View;

public class TextView extends View {
    private CharSequence text = "";
    private int textColor;
    private int minHeight;
    private int minWidth;
    private boolean singleLine;
    private int maxLines = Integer.MAX_VALUE;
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
    public void setTextSize(int unit, float size) {}
    public void setTypeface(Typeface tf) {}
    public void setGravity(int gravity) {}
    public void setLineSpacing(float add, float mult) {}
    public void setEllipsize(TextUtils.TruncateAt where) { this.ellipsize = where; }
    public TextUtils.TruncateAt getEllipsize() { return ellipsize; }
    public void setSingleLine(boolean singleLine) { this.singleLine = singleLine; }
    public boolean isSingleLine() { return singleLine; }
    public void setMaxLines(int maxLines) { this.maxLines = maxLines; }
    public int getMaxLines() { return maxLines; }
    public void setMinHeight(int minPixels) { this.minHeight = minPixels; }
    public int getMinHeight() { return minHeight; }
    public void setMinWidth(int minPixels) { this.minWidth = minPixels; }
    public int getMinWidth() { return minWidth; }
}
