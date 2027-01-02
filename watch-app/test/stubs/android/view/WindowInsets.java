package android.view;

public class WindowInsets {
    public boolean round = false;
    public int bottomInset = 0;

    public boolean isRound() { return round; }
    public int getSystemWindowInsetBottom() { return bottomInset; }
}
