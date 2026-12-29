package android.view;

public class MotionEvent {
    public static final int ACTION_DOWN = 0;
    public static final int ACTION_UP = 1;
    public static final int ACTION_MOVE = 2;
    public static final int ACTION_CANCEL = 3;

    public int action;
    public float x;
    public float y;

    public int getActionMasked() { return action; }
    public float getX() { return x; }
    public float getY() { return y; }
}
