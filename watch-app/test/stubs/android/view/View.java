package android.view;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.drawable.Drawable;

public class View {
    public interface OnClickListener {
        void onClick(View v);
    }

    private final Context context;
    private int padL, padT, padR, padB;
    private int backgroundColor;
    private Drawable background;
    private boolean clickable;
    private OnClickListener clickListener;

    public View(Context context) {
        this.context = context;
    }

    public Resources getResources() { return context.getResources(); }
    public void setPadding(int left, int top, int right, int bottom) {
        this.padL = left; this.padT = top; this.padR = right; this.padB = bottom;
    }
    public int getPaddingLeft() { return padL; }
    public int getPaddingTop() { return padT; }
    public int getPaddingRight() { return padR; }
    public int getPaddingBottom() { return padB; }

    public void setBackgroundColor(int color) { this.backgroundColor = color; }
    public int getBackgroundColor() { return backgroundColor; }

    public void setBackground(Drawable bg) { this.background = bg; }
    public Drawable getBackground() { return background; }

    public void setClickable(boolean clickable) { this.clickable = clickable; }
    public boolean isClickable() { return clickable; }

    public void setOnClickListener(OnClickListener l) { this.clickListener = l; }
    public boolean performClick() {
        if (clickListener != null) {
            clickListener.onClick(this);
            return true;
        }
        return false;
    }
}
