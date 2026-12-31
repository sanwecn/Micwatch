package android.view;

import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;

public class View {
    public static final int VISIBLE = 0;
    public static final int GONE = 8;

    public interface OnClickListener {
        void onClick(View v);
    }

    private final Context context;
    private int padL, padT, padR, padB;
    private int backgroundColor;
    private Drawable background;
    private boolean clickable;
    private boolean focusable;
    private int minimumHeight;
    private int minimumWidth;
    private int visibility = VISIBLE;
    private int width, height, left, top, right, bottom;
    private ViewGroup.LayoutParams layoutParams;
    private OnClickListener clickListener;
    public int setBackgroundCount = 0;
    public int postCount = 0;
    public int removeCallbacksCount = 0;
    public Runnable lastPostedRunnable;

    public View(Context context) {
        this.context = context;
    }

    public Context getContext() { return context; }
    public Resources getResources() { return context.getResources(); }
    public ViewGroup.LayoutParams getLayoutParams() { return layoutParams; }
    public void setLayoutParams(ViewGroup.LayoutParams params) { this.layoutParams = params; }
    public void setPadding(int left, int top, int right, int bottom) {
        this.padL = left; this.padT = top; this.padR = right; this.padB = bottom;
    }
    public int getPaddingLeft() { return padL; }
    public int getPaddingTop() { return padT; }
    public int getPaddingRight() { return padR; }
    public int getPaddingBottom() { return padB; }

    public void setBackgroundColor(int color) { this.backgroundColor = color; }
    public int getBackgroundColor() { return backgroundColor; }

    public void setBackground(Drawable bg) {
        this.background = bg;
        this.setBackgroundCount++;
    }
    public Drawable getBackground() { return background; }

    public void setClickable(boolean clickable) { this.clickable = clickable; }
    public boolean isClickable() { return clickable; }

    public void setFocusable(boolean focusable) { this.focusable = focusable; }
    public boolean isFocusable() { return focusable; }

    public void setMinimumHeight(int minHeight) { this.minimumHeight = minHeight; }
    public int getMinimumHeight() { return minimumHeight; }

    public void setMinimumWidth(int minWidth) { this.minimumWidth = minWidth; }
    public int getMinimumWidth() { return minimumWidth; }

    public void setVisibility(int visibility) { this.visibility = visibility; }
    public int getVisibility() { return visibility; }

    public int getWidth() { return width; }
    public int getHeight() { return height; }
    public int getLeft() { return left; }
    public int getTop() { return top; }
    public int getRight() { return right; }
    public int getBottom() { return bottom; }

    public void layout(int l, int t, int r, int b) {
        this.left = l;
        this.top = t;
        this.right = r;
        this.bottom = b;
        this.width = r - l;
        this.height = b - t;
    }

    public boolean post(Runnable action) {
        this.postCount++;
        this.lastPostedRunnable = action;
        if (action != null) action.run();
        return true;
    }

    public boolean postDelayed(Runnable action, long delayMillis) {
        return true;
    }

    public boolean removeCallbacks(Runnable action) {
        this.removeCallbacksCount++;
        return true;
    }

    public void setWillNotDraw(boolean willNotDraw) {}
    public void invalidate() {}
    protected void onDraw(Canvas canvas) {}
    public void requestApplyInsets() {}
    protected void onAttachedToWindow() {}
    protected void onDetachedFromWindow() {}
    public WindowInsets onApplyWindowInsets(WindowInsets insets) { return insets; }
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {}
    protected void onConfigurationChanged(Configuration newConfig) {}
    public boolean onTouchEvent(MotionEvent event) { return false; }

    public void setOnClickListener(OnClickListener l) { this.clickListener = l; }
    public boolean performClick() {
        if (clickListener != null) {
            clickListener.onClick(this);
            return true;
        }
        return false;
    }
}
