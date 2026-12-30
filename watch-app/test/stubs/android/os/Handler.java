package android.os;

public class Handler {
    private final Looper looper;

    public Handler(Looper looper) {
        if (looper == null) {
            throw new NullPointerException("looper must not be null");
        }
        this.looper = looper;
    }

    public Looper getLooper() {
        return looper;
    }

    public boolean post(Runnable r) {
        return looper.enqueue(r);
    }
}
