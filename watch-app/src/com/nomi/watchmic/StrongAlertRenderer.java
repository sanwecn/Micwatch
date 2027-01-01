package com.nomi.watchmic;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;

import java.util.concurrent.ThreadLocalRandom;

/** A shared, clock-driven reaction for full-screen alerts. The clock keeps skipped frames on beat. */
final class StrongAlertRenderer {
    enum Effect { BOUNCE, CHASE, COMIC }

    /** Draw without replacement, including across the boundary between two groups. */
    static final class Shuffle {
        private final Effect[] order = Effect.values();
        private int index = order.length;
        private Effect last;

        Effect next() {
            if (index == order.length) {
                ThreadLocalRandom random = ThreadLocalRandom.current();
                // After the first group, the previous choice is in the last slot.
                for (int i = 0; i < order.length - 1; i++) {
                    int limit = i == 0 && last != null ? order.length - 1 : order.length;
                    int j = random.nextInt(i, limit);
                    Effect tmp = order[i];
                    order[i] = order[j];
                    order[j] = tmp;
                }
                index = 0;
            }
            last = order[index++];
            return last;
        }
    }

    private static final int INK = 0xff111b40;
    private static final int GOLD = 0xffffd339;
    private static final int WHITE = 0xfffffcf1;
    private final BloubCloudRenderer cloud = new BloubCloudRenderer();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF bounds = new RectF();
    private final Path glint = new Path();
    private final Path burst = new Path();

    StrongAlertRenderer() {
        paint.setStrokeCap(Paint.Cap.ROUND);
        glint.moveTo(0f, -1f);
        glint.quadTo(0.17f, -0.17f, 0.8f, 0f);
        glint.quadTo(0.17f, 0.17f, 0f, 1f);
        glint.quadTo(-0.17f, 0.17f, -0.8f, 0f);
        glint.quadTo(-0.17f, -0.17f, 0f, -1f);
        glint.close();
        // Irregular ink spikes, shared across all frames of the comic impact.
        for (int i = 0; i < 32; i++) {
            double angle = i * Math.PI / 16;
            float r = i % 2 == 1 ? 0.58f : (i % 4 == 0 ? 1f : 0.85f);
            float x = (float) Math.cos(angle) * r;
            float y = (float) Math.sin(angle) * r;
            if (i == 0) burst.moveTo(x, y);
            else burst.lineTo(x, y);
        }
        burst.close();
    }

    private static float ramp(float t, float start, float end) {
        float u = Math.max(0f, Math.min(1f, (t - start) / (end - start)));
        return u * u * (3f - 2f * u);
    }

    void draw(Canvas canvas, int w, int h, Skin skin, Effect effect, long elapsedMs, long phaseMs) {
        if (w <= 0 || h <= 0 || phaseMs <= 0) return;
        float unit = Math.min(w / 158f, h / 176f);
        canvas.save();
        canvas.translate(w * 0.5f, h * 0.5f);
        canvas.scale(unit, unit);
        if (skin == Skin.BLOUB_CLOUD && effect != Effect.BOUNCE) {
            // Each dash or punch lasts two beats. Alternate the leading side.
            float t = elapsedMs % (2 * phaseMs) / (2f * phaseMs);
            float side = elapsedMs / (2 * phaseMs) % 2 == 0 ? 1f : -1f;
            if (effect == Effect.CHASE) drawChase(canvas, elapsedMs, t, side);
            else drawComic(canvas, elapsedMs, t, side);
        } else {
            drawBounce(canvas, skin, elapsedMs, phaseMs);
        }
        canvas.restore();
    }

    private void drawBounce(Canvas canvas, Skin skin, long elapsedMs, long phaseMs) {
        int beat = (int) (elapsedMs / phaseMs);
        float t = (elapsedMs % phaseMs) / (float) phaseMs;
        float side = beat % 2 == 0 ? 1f : -1f;
        int expression = NomiFaceView.EXPR_CURIOUS;
        if (beat == 2 || beat == 3) {
            // Hold the happy jump for two beats.
            t = (beat - 2 + t) * 0.5f;
            side = 1f;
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
        float sx = 1f + 0.11f * compression - 0.19f * stretch;
        float sy = 1f - compression + 0.13f * stretch;

        canvas.save();
        canvas.translate(-2f * turn, 9f - 22f * lift + 60f * compression);
        canvas.rotate(14f * turn);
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
    }

    private void drawChase(Canvas canvas, long elapsedMs, float t, float side) {
        // Eyes lead the takeoff. The body catches up, brakes, then bobs back.
        float crouch = ramp(t, 0f, 0.19f) - ramp(t, 0.19f, 0.34f);
        float dash = ramp(t, 0.19f, 0.37f) - ramp(t, 0.37f, 0.52f);
        float skid = ramp(t, 0.37f, 0.50f) - ramp(t, 0.57f, 0.74f);
        float rebound = ramp(t, 0.57f, 0.74f) - ramp(t, 0.74f, 0.97f);
        float x = side * (-17f * crouch + 21f * skid - 6f * rebound);
        float turn = side * (crouch + dash - 0.65f * skid);
        float dust = ramp(t, 0.28f, 0.49f) - ramp(t, 0.54f, 0.81f);
        if (dust > 0f) {
            canvas.save();
            canvas.scale(side, 1f);
            paint.setColor(GOLD);
            paint.setStrokeWidth(3f);
            for (int i = 0; i < 3; i++) {
                float y = -34f + 15f * i;
                canvas.drawLine(-75f, y, -75f + (i == 1 ? 50f : 36f) * dust, y, paint);
            }
            for (int i = 0; i < 4; i++) {
                float px = -66f + 13f * i;
                float py = 62f - (t - 0.28f) * (78f - i * 14f) - (i % 2) * 8f;
                float radius = (8f + 2f * i) * dust;
                paint.setColor(INK);
                canvas.drawCircle(px, py, radius * 1.18f, paint);
                paint.setColor(WHITE);
                canvas.drawCircle(px, py, radius, paint);
            }
            canvas.restore();
        }
        canvas.save();
        canvas.translate(x, 19f * crouch + 8f * dash - 15f * rebound);
        canvas.rotate(side * (11f * dash - 14f * skid + 8f * rebound));
        canvas.scale(1f - 0.016f * Math.abs(x) - 0.08f * skid,
                1f - 0.27f * crouch - 0.42f * dash + 0.12f * skid);
        cloud.drawAlertFace(canvas, elapsedMs, turn,
                t < 0.57f ? NomiFaceView.EXPR_CURIOUS : NomiFaceView.EXPR_HAPPY,
                t < 0.57f ? crouch + dash : rebound, skid);
        canvas.restore();
        if (skid > 0f) {
            sparkle(canvas, side * 58f, -58f, 17f * skid);
            sparkle(canvas, side * 35f, -74f, 9f * skid);
        }
    }

    private void drawComic(Canvas canvas, long elapsedMs, float t, float side) {
        // Pull back into a small silhouette, then punch through the ink burst.
        // A short held pose makes the impact readable even if frames are skipped.
        float pull = ramp(t, 0f, 0.20f) - ramp(t, 0.24f, 0.40f);
        float impact = ramp(t, 0.19f, 0.29f) - ramp(t, 0.53f, 0.79f);
        float pose = ramp(t, 0.24f, 0.38f) - ramp(t, 0.66f, 0.97f);
        if (impact > 0f) {
            canvas.save();
            canvas.scale(side * impact, impact);
            paint.setColor(0xffff4935);
            for (int sign = -1; sign <= 1; sign += 2) {
                for (int row = 0; row < 5; row++) {
                    for (int col = 0; col < 5 - row; col++) {
                        canvas.drawCircle(sign * (74f - col * 9f), sign * (82f - row * 9f),
                                3.6f - (row + col) * 0.55f, paint);
                    }
                }
            }
            canvas.scale(78f, 87f);
            canvas.drawPath(burst, paint);
            canvas.scale(0.91f, 0.91f);
            paint.setColor(GOLD);
            canvas.drawPath(burst, paint);
            canvas.restore();
        }
        float zoom = 1f - 0.33f * pull - 0.08f * impact;
        canvas.save();
        canvas.translate(side * (4f * pose - 16f * pull), 15f * pull - 5f * pose);
        canvas.rotate(side * (14f * pull - 11f * pose));
        canvas.scale(zoom, zoom);
        cloud.drawAlertFace(canvas, elapsedMs, side * pose, NomiFaceView.EXPR_WINK, pose, pull);
        canvas.restore();
        if (impact > 0f) {
            canvas.scale(side, 1f);
            for (int sign = -1; sign <= 1; sign += 2) {
                for (int i = 0; i < 3; i++) {
                    float x = sign * (74f - 12f * i);
                    float y = sign * (-52f - 13f * i);
                    float dx = sign * (25f - 6f * i) * impact;
                    float dy = sign * (14f + 6f * i) * impact;
                    paint.setColor(INK);
                    paint.setStrokeWidth(7f * impact);
                    canvas.drawLine(x, y, x - dx, y + dy, paint);
                    paint.setColor(WHITE);
                    paint.setStrokeWidth(3f * impact);
                    canvas.drawLine(x, y, x - dx, y + dy, paint);
                }
            }
        }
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
