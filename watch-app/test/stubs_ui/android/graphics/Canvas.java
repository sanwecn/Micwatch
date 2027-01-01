package android.graphics;

import java.util.ArrayList;
import java.util.List;

public class Canvas {
    public static final class DrawOp {
        public final String kind;
        public final Bitmap bitmap;
        public final Path path;
        public final int alpha;
        public final int color;
        public final Xfermode xfermode;
        public final float strokeWidth;
        public final float quadCtrlY;
        public final float moveY;
        public final String text;

        DrawOp(String kind, Bitmap bitmap, Paint paint, Path path) {
            this(kind, bitmap, paint, path, null);
        }

        DrawOp(String kind, Bitmap bitmap, Paint paint, Path path, String text) {
            this.kind = kind;
            this.bitmap = bitmap;
            this.path = path;
            this.alpha = paint != null ? paint.getAlpha() : 255;
            this.color = paint != null ? paint.getColor() : 0;
            this.xfermode = paint != null ? paint.getXfermode() : null;
            this.strokeWidth = paint != null ? paint.getStrokeWidth() : 0f;
            this.quadCtrlY = path != null ? path.lastQuadCtrlY : 0f;
            this.moveY = path != null ? path.lastMoveY : 0f;
            this.text = text;
        }
    }

    private final Bitmap targetBitmap;
    public final List<DrawOp> ops = new ArrayList<>();
    public final List<float[]> concats = new ArrayList<>();
    public final List<Float> rotations = new ArrayList<>();
    public int width = 368;
    public int height = 448;

    public Canvas() {
        this.targetBitmap = null;
    }

    public Canvas(Bitmap bitmap) {
        this.targetBitmap = bitmap;
        if (bitmap != null) {
            this.width = bitmap.width;
            this.height = bitmap.height;
        }
    }

    public int getWidth() { return width; }
    public int getHeight() { return height; }

    public void drawColor(int color) {}
    public int save() { return 0; }
    public void restore() {}
    public void translate(float dx, float dy) {}
    public void rotate(float degrees) {
        rotations.add(degrees);
    }
    public void scale(float sx, float sy) {}
    public void concat(Matrix matrix) {
        if (matrix != null) {
            float[] copy = new float[9];
            System.arraycopy(matrix.values, 0, copy, 0, 9);
            concats.add(copy);
        }
    }

    public void drawBitmap(Bitmap bitmap, float left, float top, Paint paint) {
        ops.add(new DrawOp("bitmap", bitmap, paint, null));
    }

    public void drawBitmap(Bitmap bitmap, Rect src, RectF dst, Paint paint) {
        ops.add(new DrawOp("bitmap", bitmap, paint, null));
    }

    public void drawPath(Path path, Paint paint) {
        if (targetBitmap != null && paint != null) {
            targetBitmap.drawnColor = paint.getColor();
        }
        ops.add(new DrawOp("path", null, paint, path));
    }

    public void drawRoundRect(RectF rect, float rx, float ry, Paint paint) {
        ops.add(new DrawOp("roundRect", null, paint, null));
    }

    public void drawOval(RectF oval, Paint paint) {
        ops.add(new DrawOp("oval", null, paint, null));
    }

    public void drawCircle(float cx, float cy, float radius, Paint paint) {
        ops.add(new DrawOp("circle", null, paint, null));
    }

    public void drawArc(RectF oval, float startAngle, float sweepAngle, boolean useCenter, Paint paint) {
        ops.add(new DrawOp("arc", null, paint, null));
    }

    public void drawLine(float startX, float startY, float stopX, float stopY, Paint paint) {
        ops.add(new DrawOp("line", null, paint, null));
    }

    public void drawText(String text, float x, float y, Paint paint) {
        ops.add(new DrawOp("text", null, paint, null, text));
    }
}
