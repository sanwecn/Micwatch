package android.view;

import android.content.Context;
import android.graphics.Canvas;

public class SurfaceView extends View {
    private SurfaceHolder holder = new SurfaceHolder() {
        @Override public void addCallback(Callback callback) {}
        @Override public void setFormat(int format) {}
        @Override public Surface getSurface() { return new Surface(); }
        @Override public Canvas lockCanvas() { return null; }
        @Override public void unlockCanvasAndPost(Canvas canvas) {}
    };

    public SurfaceView(Context context) {
        super(context);
    }

    public SurfaceHolder getHolder() {
        return holder;
    }

    public void setHolderForTest(SurfaceHolder customHolder) {
        this.holder = customHolder;
    }
}
