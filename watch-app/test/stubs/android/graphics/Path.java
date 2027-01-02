package android.graphics;

public class Path {
    public int moveCount = 0;
    public int quadCount = 0;
    public int cubicCount = 0;
    public float lastQuadCtrlY = 0f;
    public float lastMoveY = 0f;

    public void reset() {
        moveCount = 0;
        quadCount = 0;
        cubicCount = 0;
        lastQuadCtrlY = 0f;
        lastMoveY = 0f;
    }

    public void moveTo(float x, float y) {
        moveCount++;
        lastMoveY = y;
    }

    public void lineTo(float x, float y) {}

    public void quadTo(float x1, float y1, float x2, float y2) {
        quadCount++;
        lastQuadCtrlY = y1;
    }

    public void cubicTo(float x1, float y1, float x2, float y2, float x3, float y3) {
        cubicCount++;
    }

    public void close() {}
    public void transform(Matrix matrix, Path dst) {}
}
