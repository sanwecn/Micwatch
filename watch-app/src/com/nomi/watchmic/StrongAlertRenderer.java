package com.nomi.watchmic;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;

/** A shared, clock-driven reaction for full-screen alerts. The clock keeps skipped frames on beat. */
final class StrongAlertRenderer {
    private static final int INK = 0xff111b40;
    private static final int GOLD = 0xffffd339;
    private static final int WHITE = 0xfffffcf1;
    private final BloubCloudRenderer cloud = new BloubCloudRenderer();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF bounds = new RectF();
    private final Path glint = new Path();

    StrongAlertRenderer() {
        paint.setStrokeCap(Paint.Cap.ROUND);
        glint.moveTo(0f, -1f);
        glint.quadTo(0.17f, -0.17f, 0.8f, 0f);
        glint.quadTo(0.17f, 0.17f, 0f, 1f);
        glint.quadTo(-0.17f, 0.17f, -0.8f, 0f);
        glint.quadTo(-0.17f, -0.17f, 0f, -1f);
        glint.close();
    }

    private static float ramp(float t, float start, float end) {
        float u = Math.max(0f, Math.min(1f, (t - start) / (end - start)));
        return u * u * (3f - 2f * u);
    }

    void draw(Canvas canvas, int w, int h, Skin skin, long elapsedMs, long phaseMs) {
        if (w <= 0 || h <= 0 || phaseMs <= 0) return;
        int beat = (int) (elapsedMs / phaseMs);
        float t = (elapsedMs % phaseMs) / (float) phaseMs;
        float side = beat % 2 == 0 ? 1f : -1f;
        int expression = NomiFaceView.EXPR_CURIOUS;
        float roll = 0f;
        if (beat == 2 || beat == 3) {
            // A single big wind-up and flip across two beats.
            t = (beat - 2 + t) * 0.5f;
            side = 1f;
            roll = 360f * ramp(t, 0.18f, 0.74f);
            expression = NomiFaceView.EXPR_HAPPY;
        } else if (beat == 4 || beat == 5) {
            expression = NomiFaceView.EXPR_WINK;
        } else if (beat == 7) {
            expression = NomiFaceView.EXPR_HAPPY;
        }
        float windup = ramp(t, 0f, 0.14f) - ramp(t, 0.14f, 0.26f);
        float flight = Math.max(0f, Math.min(1f, (t - 0.16f) / 0.59f));
        float lift = 4f * flight * (1f - flight);
        float land = ramp(t, 0.68f, 0.79f) - ramp(t, 0.79f, 0.95f);
        float stretch = ramp(t, 0.14f, 0.25f) - ramp(t, 0.25f, 0.46f);
        float accent = ramp(t, 0.16f, 0.32f) - ramp(t, 0.63f, 0.75f);
        float turn = side * (accent - 0.32f * windup);
        float compression = 0.26f * windup + 0.36f * land;
        float spin = roll > 0f && roll < 360f ? lift : 0f;
        // Most of the available width is already occupied. Compress vertically
        // on landing, keep the feet planted and leave extra space for the flip.
        float sx = 1f + 0.11f * compression - 0.19f * stretch - 0.13f * spin;
        float sy = 1f - compression + 0.13f * stretch - 0.13f * spin;
        float unit = Math.min(w / 158f, h / 176f);
        canvas.save();
        canvas.translate(w * 0.5f, h * 0.5f);
        canvas.scale(unit, unit);

        canvas.save();
        canvas.translate(-2f * turn, 9f - 22f * lift + 60f * compression);
        canvas.rotate(roll + 14f * turn);
        canvas.scale(sx, sy);
        if (skin == Skin.BLOUB_CLOUD) {
            cloud.drawAlertFace(canvas, elapsedMs, turn, expression, accent, windup);
        } else {
            drawNomi(canvas, turn, expression, accent, windup);
        }
        canvas.restore();

        // Keep accents inside the corners of the stage even at maximum scale.
        canvas.scale(side, 1f);
        if (accent > 0.04f) {
            float pop = accent + 0.10f * stretch;
            if (expression == NomiFaceView.EXPR_CURIOUS) {
                canvas.save();
                canvas.translate(54f, -54f);
                canvas.rotate(16f);
                canvas.scale(pop * 0.67f, pop * 0.67f);
                drawBang(canvas, INK, 25f);
                drawBang(canvas, GOLD, 16f);
                canvas.restore();
            } else {
                sparkle(canvas, 56f, -51f, 18f * pop);
                sparkle(canvas, 44f, -72f, 7f * pop);
            }
            sparkle(canvas, -60f, -39f, 14f * pop);
            sparkle(canvas, -46f, -59f, 8f * pop);
        }
        if (land > 0.04f) {
            paint.setColor(GOLD);
            paint.setStrokeWidth(4f * land);
            for (int sign = -1; sign <= 1; sign += 2) {
                canvas.drawLine(sign * 57f, 65f, sign * (57f + 17f * land), 65f - 7f * land, paint);
                canvas.drawLine(sign * 54f, 72f, sign * (54f + 12f * land), 72f + 4f * land, paint);
            }
        }
        canvas.restore();
    }

    private void drawNomi(Canvas canvas, float turn, int expression, float accent, float blink) {
        paint.setColor(WHITE);
        for (int sign = -1; sign <= 1; sign += 2) {
            float x = sign * 26f + turn * 9f;
            float y = -5f * accent;
            boolean close = expression == NomiFaceView.EXPR_HAPPY
                    || (expression == NomiFaceView.EXPR_WINK && sign > 0);
            float ry = (26f + 9f * accent) * (1f - 0.85f * Math.max(blink, close ? accent : 0f));
            bounds.set(x - 15f, y - ry, x + 15f, y + ry);
            canvas.drawRoundRect(bounds, 15f, 15f, paint);
        }
    }

    private void drawBang(Canvas canvas, int color, float width) {
        paint.setColor(color);
        paint.setStrokeWidth(width);
        canvas.drawLine(0f, -26f, 0f, 5f, paint);
        canvas.drawCircle(0f, 32f, width * 0.5f, paint);
    }

    private void sparkle(Canvas canvas, float x, float y, float size) {
        canvas.save();
        canvas.translate(x, y);
        canvas.scale(size, size);
        paint.setColor(GOLD);
        canvas.drawPath(glint, paint);
        canvas.scale(0.58f, 0.58f);
        paint.setColor(WHITE);
        canvas.drawPath(glint, paint);
        canvas.restore();
    }
}
