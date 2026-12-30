package android.os;

import java.util.concurrent.BlockingQueue;
import java.util.concurrent.LinkedBlockingQueue;

public class Looper {
    private static final Runnable QUIT_SENTINEL = new Runnable() {
        @Override
        public void run() {}
    };
    private static final ThreadLocal<Looper> sThreadLocal = new ThreadLocal<>();
    private static final Looper MAIN_LOOPER = new Looper(Thread.currentThread());

    private final Thread thread;
    private final BlockingQueue<Runnable> queue = new LinkedBlockingQueue<>();
    private volatile boolean quit = false;

    private Looper(Thread thread) {
        this.thread = thread;
    }

    public static Looper getMainLooper() {
        return MAIN_LOOPER;
    }

    public static Looper myLooper() {
        return sThreadLocal.get();
    }

    public static void prepare() {
        if (sThreadLocal.get() != null) {
            throw new RuntimeException("Only one Looper may be created per thread");
        }
        sThreadLocal.set(new Looper(Thread.currentThread()));
    }

    public static void loop() {
        Looper me = myLooper();
        if (me == null) {
            throw new RuntimeException("No Looper; Looper.prepare() wasn't called on this thread.");
        }
        while (!me.quit) {
            Runnable task;
            try {
                task = me.queue.take();
            } catch (InterruptedException e) {
                if (me.quit) {
                    break;
                }
                continue;
            }
            if (task == QUIT_SENTINEL) {
                break;
            }
            task.run();
        }
    }

    public Thread getThread() {
        return thread;
    }

    public void quit() {
        quit = true;
        queue.clear();
        queue.offer(QUIT_SENTINEL);
    }

    public void quitSafely() {
        quit = true;
        queue.offer(QUIT_SENTINEL);
    }

    boolean enqueue(Runnable r) {
        if (r == null || quit) {
            return false;
        }
        return queue.offer(r);
    }
}
