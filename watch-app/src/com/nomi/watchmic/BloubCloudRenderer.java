package com.nomi.watchmic;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;
import android.graphics.RectF;

/**
 * Bloub "cloud" animated avatar skin for square and round AMOLED Wear OS displays.
 *
 * Cloud silhouette contour, palette (#1F87FC), eye proportions, 3D tangent-plane
 * gaze projection, and squash-and-stretch motion inspired by meowsora/bloub (MIT License).
 * Zero per-frame heap allocations for smooth software Skia rendering on Wear 3100.
 */
final class BloubCloudRenderer {

    // Bloub official dark-theme blue (#1F87FC) and calm muted slate-blue
    private static final int BODY_R = 31;
    private static final int BODY_G = 135;
    private static final int BODY_B = 252;

    private static final int MUTE_R = 64;
    private static final int MUTE_G = 86;
    private static final int MUTE_B = 116;

    // Bloub tangent-plane eye projection constants (from projection.ts)
    private static final float PROJECTION_WEIGHT = 0.68f;
    private static final float FRONT_WEIGHT = 1.0f - PROJECTION_WEIGHT;
    private static final float TANGENT_X = 0.964f;
    private static final float TANGENT_Z = 0.265f;
    private static final float CLOUD_TRAVEL_X = 0.67f;
    private static final float CLOUD_TRAVEL_Y = 0.61f;
    private static final float CLOUD_FOOT_Y = 0.926f;

    // Exact Bloub "cloud" cubic Bezier contour (design radius = 100, centered at 0,0)
    // Format: startX, startY, followed by 64 cubic segments (cx1, cy1, cx2, cy2, x, y)
    private static final float CLOUD_START_X = 103.788f;
    private static final float CLOUD_START_Y = -7.624f;
    private static final float[] CLOUD_CUBICS = {
        105.246f, -4.278f, 106.38f, -0.787f, 107.157f, 2.779f,
        107.933f, 6.346f, 108.362f, 9.99f, 108.427f, 13.64f,
        108.492f, 17.289f, 108.2f, 20.946f, 107.551f, 24.538f,
        106.902f, 28.13f, 105.9f, 31.658f, 104.562f, 35.055f,
        103.225f, 38.451f, 101.552f, 41.715f, 99.576f, 44.785f,
        97.601f, 47.854f, 95.322f, 50.728f, 92.785f, 53.353f,
        90.249f, 55.978f, 87.45f, 58.35f, 84.45f, 60.429f,
        81.45f, 62.508f, 78.24f, 64.288f, 74.892f, 65.741f,
        71.543f, 67.194f, 68.046f, 68.312f, 64.478f, 69.083f,
        60.91f, 69.854f, 56.47f, 69.082f, 53.61f, 70.324f,
        50.75f, 71.566f, 49.191f, 74.892f, 46.731f, 76.948f,
        44.272f, 79.004f, 41.658f, 80.909f, 38.903f, 82.612f,
        36.149f, 84.314f, 33.26f, 85.826f, 30.266f, 87.119f,
        27.273f, 88.412f, 24.177f, 89.491f, 21.012f, 90.336f,
        17.848f, 91.182f, 14.616f, 91.797f, 11.355f, 92.17f,
        8.095f, 92.543f, 4.805f, 92.676f, 1.527f, 92.567f,
        -1.752f, 92.458f, -5.02f, 92.105f, -8.238f, 91.519f,
        -11.456f, 90.932f, -14.624f, 90.108f, -17.706f, 89.064f,
        -20.788f, 88.02f, -23.782f, 86.75f, -26.656f, 85.283f,
        -29.531f, 83.815f, -32.262f, 82.085f, -34.891f, 80.295f,
        -37.52f, 78.505f, -39.435f, 75.48f, -42.408f, 74.572f,
        -45.381f, 73.664f, -49.7f, 74.859f, -53.346f, 74.498f,
        -56.992f, 74.137f, -60.625f, 73.449f, -64.166f, 72.422f,
        -67.708f, 71.396f, -71.17f, 70.047f, -74.479f, 68.381f,
        -77.788f, 66.715f, -80.953f, 64.744f, -83.909f, 62.491f,
        -86.865f, 60.238f, -89.619f, 57.71f, -92.114f, 54.944f,
        -94.608f, 52.179f, -96.85f, 49.18f, -98.793f, 45.998f,
        -100.736f, 42.816f, -102.384f, 39.451f, -103.706f, 35.965f,
        -105.028f, 32.478f, -106.023f, 28.867f, -106.678f, 25.199f,
        -107.333f, 21.531f, -107.641f, 17.803f, -107.608f, 14.084f,
        -107.575f, 10.365f, -107.19f, 6.652f, -106.474f, 3.013f,
        -105.759f, -0.626f, -104.699f, -4.193f, -103.334f, -7.624f,
        -101.969f, -11.056f, -100.28f, -14.352f, -98.322f, -17.459f,
        -96.365f, -20.565f, -94.116f, -23.479f, -91.647f, -26.158f,
        -89.178f, -28.836f, -85.736f, -31.054f, -83.582f, -33.442f,
        -81.427f, -35.829f, -79.572f, -38.142f, -78.655f, -40.837f,
        -77.739f, -43.531f, -78.414f, -47.012f, -77.886f, -50.071f,
        -77.359f, -53.131f, -76.568f, -56.159f, -75.511f, -59.099f,
        -74.453f, -62.039f, -73.138f, -64.896f, -71.576f, -67.618f,
        -70.015f, -70.34f, -68.212f, -72.931f, -66.192f, -75.343f,
        -64.172f, -77.755f, -61.938f, -79.992f, -59.524f, -82.014f,
        -57.109f, -84.036f, -54.515f, -85.844f, -51.784f, -87.41f,
        -49.054f, -88.975f, -46.186f, -90.296f, -43.229f, -91.357f,
        -40.273f, -92.417f, -37.226f, -93.211f, -34.142f, -93.735f,
        -31.058f, -94.26f, -27.933f, -94.507f, -24.823f, -94.487f,
        -21.713f, -94.467f, -18.613f, -94.168f, -15.578f, -93.615f,
        -12.543f, -93.063f, -9.568f, -92.239f, -6.704f, -91.186f,
        -3.839f, -90.133f, -1.082f, -88.828f, 1.527f, -87.327f,
        4.135f, -85.825f, 6.538f, -83.531f, 8.874f, -82.22f,
        11.209f, -80.91f, 13.371f, -79.459f, 15.817f, -79.468f,
        18.263f, -79.478f, 21.274f, -81.504f, 24.133f, -82.146f,
        26.991f, -82.789f, 29.924f, -83.187f, 32.876f, -83.309f,
        35.828f, -83.43f, 38.805f, -83.292f, 41.749f, -82.876f,
        44.693f, -82.46f, 47.611f, -81.78f, 50.443f, -80.833f,
        53.276f, -79.887f, 56.03f, -78.682f, 58.651f, -77.231f,
        61.272f, -75.78f, 63.765f, -74.088f, 66.082f, -72.18f,
        68.399f, -70.271f, 70.542f, -68.149f, 72.473f, -65.848f,
        74.403f, -63.547f, 76.121f, -61.068f, 77.599f, -58.454f,
        79.076f, -55.84f, 80.31f, -53.09f, 81.284f, -50.255f,
        82.257f, -47.42f, 82.966f, -44.497f, 83.406f, -41.54f,
        83.846f, -38.583f, 82.616f, -35.167f, 83.905f, -32.614f,
        85.194f, -30.061f, 88.913f, -28.062f, 91.346f, -25.491f,
        93.779f, -22.919f, 96.365f, -20.168f, 98.449f, -17.17f,
        100.534f, -14.173f, 102.33f, -10.971f, 103.788f, -7.624f
    };

    // Bounded aura geometry constants (mutually exclusive states: speaking aura vs sleep squash)
    static final float DEFAULT_BASE_RADIUS_FRACTION = 0.340f;
    static final float CLOUD_MAX_EXTENT = 1.095f;
    static final float SPEAK_PEAK_BODY_SCALE = 1.076f; // 1.0 + 0.012 breathe + 0.064 peak voice
    static final float SPEAK_PEAK_WIDTH_FACTOR = 1.085f; // active speech squash (sleepBlend == 0)
    static final float PEAK_RING_EXPAND = 1.107f; // 1.042 + 0.055 + 0.010
    static final float SPEAK_MAX_BODY_OFFSET_FRAC = 0.065f; // gazeX == 0 during active speech
    static final float SLEEP_BODY_SCALE = 0.987f; // 1.0 + 0.012 breathe - 0.025 sleep
    static final float SLEEP_WIDTH_FACTOR = 1.149f; // 1.0 + 0.012 + 0.105 + 0.032 (no speaking aura)
    static final float SLEEP_MAX_BODY_OFFSET_FRAC = 0.035f;
    static final float MAX_OLED_DRIFT_X_PX = 9.0f;
    static final float MAX_OLED_DRIFT_Y_PX = 11.0f;
    static final float CENTER_Y_SHIFT_FRAC = 0.015f; // cy = 0.485 * h => 0.015 * h above center
    static final float AURA_STROKE_PAD_PX = 5.0f;
    static final float ROUND_BEZEL_MARGIN_PX = 4.0f;

    // Threshold matching NomiFaceView.drawMuteShushHand
    static final float MUTE_GLYPH_THRESHOLD = 0.15f;
    static final float MUTE_EYE_BEND = 0f;
    static final float SLEEP_EYE_BEND = -0.095f;

    // Synchronized lazily cached normalized cloud path (radius = 1.0f) so static geometry helpers run on JVM
    private static final Object UNIT_CLOUD_PATH_LOCK = new Object();
    private static volatile Path unitCloudPath;

    private static Path getUnitCloudPath() {
        Path local = unitCloudPath;
        if (local == null) {
            synchronized (UNIT_CLOUD_PATH_LOCK) {
                local = unitCloudPath;
                if (local == null) {
                    Path p = new Path();
                    final float inv = 0.01f;
                    p.moveTo(CLOUD_START_X * inv, CLOUD_START_Y * inv);
                    for (int i = 0; i < CLOUD_CUBICS.length; i += 6) {
                        p.cubicTo(
                                CLOUD_CUBICS[i] * inv, CLOUD_CUBICS[i + 1] * inv,
                                CLOUD_CUBICS[i + 2] * inv, CLOUD_CUBICS[i + 3] * inv,
                                CLOUD_CUBICS[i + 4] * inv, CLOUD_CUBICS[i + 5] * inv);
                    }
                    p.close();
                    unitCloudPath = p;
                    local = p;
                }
            }
        }
        return local;
    }

    private static final float PEAK_PER_BASE_RADIUS = Math.max(
            CLOUD_MAX_EXTENT * SPEAK_PEAK_BODY_SCALE * SPEAK_PEAK_WIDTH_FACTOR * PEAK_RING_EXPAND
                    + SPEAK_MAX_BODY_OFFSET_FRAC,
            CLOUD_MAX_EXTENT * SLEEP_BODY_SCALE * SLEEP_WIDTH_FACTOR
                    + SLEEP_MAX_BODY_OFFSET_FRAC);

    static float computeBaseRadius(int w, int h, boolean isRound) {
        if (w <= 0 || h <= 0) return 0f;
        float avail;
        if (isRound) {
            float maxShiftY = MAX_OLED_DRIFT_Y_PX + h * CENTER_Y_SHIFT_FRAC;
            float radialDrift = (float) Math.hypot(MAX_OLED_DRIFT_X_PX, maxShiftY);
            avail = Math.min(w, h) * 0.5f - radialDrift - AURA_STROKE_PAD_PX - ROUND_BEZEL_MARGIN_PX;
        } else {
            float availX = w * 0.5f - MAX_OLED_DRIFT_X_PX - AURA_STROKE_PAD_PX;
            float availY = h * 0.5f - (MAX_OLED_DRIFT_Y_PX + h * CENTER_Y_SHIFT_FRAC) - AURA_STROKE_PAD_PX;
            avail = Math.min(availX, availY);
        }
        if (avail <= 0f) return 0f;
        float desired = Math.min(w, h) * DEFAULT_BASE_RADIUS_FRACTION;
        float bounded = avail / PEAK_PER_BASE_RADIUS;
        return Math.min(desired, bounded);
    }

    static float computePeakAuraExtentPx(float baseR, int h, boolean isRound) {
        if (baseR <= 0f || h <= 0) return 0f;
        if (isRound) {
            float maxShiftY = MAX_OLED_DRIFT_Y_PX + h * CENTER_Y_SHIFT_FRAC;
            float radialDrift = (float) Math.hypot(MAX_OLED_DRIFT_X_PX, maxShiftY);
            return baseR * PEAK_PER_BASE_RADIUS + radialDrift + AURA_STROKE_PAD_PX;
        }
        return baseR * PEAK_PER_BASE_RADIUS + MAX_OLED_DRIFT_X_PX + AURA_STROKE_PAD_PX;
    }

    // Reusable paints & scratch geometry (0 allocations in render loop)
    private final Paint bodySpritePaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint bodySpriteAddPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint auraSpritePaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint eyeFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint eyeStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint muteGlyphFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint muteGlyphStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint muteGlyphCutoutPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path eyeArcPath = new Path();
    private final RectF eyeRect = new RectF();
    private final RectF muteGlyphRect = new RectF();
    private final Matrix eyeMatrix = new Matrix();
    private final float[] eyeMatrixVals = new float[9];

    // Pre-baked colored cloud sprites (NO ColorFilter per-pixel shader overhead on Cortex-A7!)
    // On pure black AMOLED (#000000), paint.setAlpha(lum * 255) is mathematically identical to RGB dimming.
    private Bitmap bodySprite;
    private Bitmap mutedBodySprite;
    private Bitmap auraSprite;
    private float spriteHalfW = 0f;
    private float spriteHalfH = 0f;
    private float cachedRadius = -1f;

    // Cached display geometry (skip computeBaseRadius & ensureCloudSprites on invariant frames)
    private int cachedW = -1;
    private int cachedH = -1;
    private boolean cachedIsRound = false;
    private float cachedBaseR = 0f;

    // Cached 3D gaze tangent-plane basis vectors (recomputed only when yaw/pitch/roll change)
    private float cachedYawDeg = Float.NaN;
    private float cachedPitchDeg = Float.NaN;
    private float cachedRollDeg = Float.NaN;
    private float cachedSy;
    private float cachedSp;
    private float cachedCp;
    private float cachedRightX;
    private float cachedRightY;
    private float cachedDownX;
    private float cachedDownY;
    private float cachedFaceDx;
    private float cachedFaceDy;

    BloubCloudRenderer() {
        bodySpriteAddPaint.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.ADD));

        eyeFillPaint.setStyle(Paint.Style.FILL);

        eyeStrokePaint.setStyle(Paint.Style.STROKE);
        eyeStrokePaint.setStrokeCap(Paint.Cap.ROUND);
        eyeStrokePaint.setStrokeJoin(Paint.Join.ROUND);

        muteGlyphFillPaint.setStyle(Paint.Style.FILL);

        muteGlyphStrokePaint.setStyle(Paint.Style.STROKE);
        muteGlyphStrokePaint.setStrokeCap(Paint.Cap.ROUND);
        muteGlyphStrokePaint.setStrokeJoin(Paint.Join.ROUND);

        muteGlyphCutoutPaint.setStyle(Paint.Style.STROKE);
        muteGlyphCutoutPaint.setStrokeCap(Paint.Cap.ROUND);
        muteGlyphCutoutPaint.setStrokeJoin(Paint.Join.ROUND);
    }

    private void ensureCloudSprites(float radius) {
        if (bodySprite != null && mutedBodySprite != null && auraSprite != null
                && Math.abs(cachedRadius - radius) <= 0.25f) {
            return;
        }
        cachedRadius = radius;

        // Cloud normalized extents: X in [-1.08, +1.09], Y in [-0.95, +0.93]; tight padding minimizes blit pixels
        float pad = 10f;
        int halfW = (int) Math.ceil(radius * 1.10f + pad);
        int halfH = (int) Math.ceil(radius * 0.96f + pad);
        int bmpW = halfW * 2;
        int bmpH = halfH * 2;
        spriteHalfW = halfW;
        spriteHalfH = halfH;

        Path scaled = new Path();
        Matrix m = new Matrix();
        m.setScale(radius, radius);
        m.postTranslate(halfW, halfH);
        getUnitCloudPath().transform(m, scaled);

        int blueColor = Color.rgb(BODY_R, BODY_G, BODY_B);
        int muteColor = Color.rgb(MUTE_R, MUTE_G, MUTE_B);

        Paint bp = new Paint(Paint.ANTI_ALIAS_FLAG);
        bp.setStyle(Paint.Style.FILL);

        if (bodySprite != null) bodySprite.recycle();
        bodySprite = Bitmap.createBitmap(bmpW, bmpH, Bitmap.Config.ARGB_8888);
        bp.setColor(blueColor);
        new Canvas(bodySprite).drawPath(scaled, bp);

        if (mutedBodySprite != null) mutedBodySprite.recycle();
        mutedBodySprite = Bitmap.createBitmap(bmpW, bmpH, Bitmap.Config.ARGB_8888);
        bp.setColor(muteColor);
        new Canvas(mutedBodySprite).drawPath(scaled, bp);

        if (auraSprite != null) auraSprite.recycle();
        auraSprite = Bitmap.createBitmap(bmpW, bmpH, Bitmap.Config.ARGB_8888);
        Canvas ac = new Canvas(auraSprite);
        Paint ap = new Paint(Paint.ANTI_ALIAS_FLAG);
        ap.setStyle(Paint.Style.STROKE);
        ap.setStrokeJoin(Paint.Join.ROUND);
        ap.setStrokeCap(Paint.Cap.ROUND);
        ap.setColor(blueColor);
        ap.setStrokeWidth(6.5f);
        ap.setAlpha(68);
        ac.drawPath(scaled, ap);
        ap.setStrokeWidth(2.6f);
        ap.setAlpha(235);
        ac.drawPath(scaled, ap);
    }

    void render(
            Canvas canvas,
            int w,
            int h,
            boolean isRound,
            double tSec,
            float driftX,
            float driftY,
            float lum,
            float smoothLevel,
            float audioBlend,
            float muteBlend,
            float sleepBlend,
            float connectBlend,
            float waveBlend,
            int activeExpr,
            float exprBlend,
            float curiousSign,
            float gazeX,
            float gazeY,
            float headTilt,
            float eyeSquash,
            float blinkClose,
            float haloPhase) {

        if (w <= 0 || h <= 0) return;
        if (w != cachedW || h != cachedH || isRound != cachedIsRound) {
            float computedR = computeBaseRadius(w, h, isRound);
            if (computedR <= 0f) return;
            cachedW = w;
            cachedH = h;
            cachedIsRound = isRound;
            cachedBaseR = computedR;
            ensureCloudSprites(computedR);
        }
        float baseR = cachedBaseR;

        float cx = w * 0.5f + driftX;
        float cy = h * 0.485f + driftY;

        // ===== 1. Bloub body stance: squash-and-stretch, lean, grounded pivot =====
        float breathe = (float) Math.sin(tSec * 1.65);

        // Sleepy relaxed settle (from sleep.ts: squash +0.11, turn -8.5 deg)
        float slowSway = 0f;
        float sleepBreath = 0f;
        if (sleepBlend > 0f) {
            slowSway = (float) Math.sin(tSec * 0.95);
            sleepBreath = (float) Math.sin(tSec * 1.35);
        }

        // Waiting-to-connect "think" motion (gentle upward look & slow sway)
        float thinkFactor = 1f - connectBlend;
        float thinkSway = thinkFactor > 0f ? (float) Math.sin(tSec * 1.15) : 0f;

        // Active voice "listen/speak" bounce (lively elastic squash & scale lift)
        float voiceLevel = audioBlend * smoothLevel;
        float voiceBounce = audioBlend > 0f
                ? audioBlend * (float) Math.sin(haloPhase * 1.35f) * (0.014f + 0.028f * smoothLevel)
                : 0f;

        // Wave-hello celebratory hop on connect (compute sine once and reuse for turn)
        float waveSin = waveBlend > 0f ? (float) Math.sin(tSec * 7.5) : 0f;
        float hopWave = waveBlend > 0.01f ? Math.abs(waveSin) * waveBlend : 0f;

        float bodySquash =
                -0.012f * breathe
                + 0.028f * voiceLevel + voiceBounce
                - 0.045f * hopWave
                + (0.105f - 0.032f * sleepBreath) * sleepBlend
                + 0.032f * muteBlend
                + eyeSquash * 0.025f;

        float bodyScale =
                1.0f
                + 0.012f * breathe
                + audioBlend * (0.022f + 0.042f * smoothLevel)
                + 0.025f * hopWave
                - 0.025f * sleepBlend;

        float bodyTurnDeg =
                headTilt * 0.55f
                + (-3.5f - 3.0f * voiceLevel) * audioBlend
                + (thinkSway * 5.2f) * thinkFactor
                + (-8.2f + 1.5f * slowSway) * sleepBlend
                + (waveSin * 6.5f) * waveBlend;

        float bodyOffsetX =
                baseR * (
                        gazeX * 0.06f
                        - (0.035f + 0.030f * voiceLevel) * audioBlend
                        + thinkSway * 0.045f * thinkFactor
                        - 0.035f * sleepBlend);

        float bodyOffsetY =
                baseR * (
                        -0.010f * breathe
                        - 0.075f * hopWave
                        + 0.035f * sleepBlend);

        float widthFactor = Math.max(0.82f, Math.min(1.22f, 1.0f + bodySquash));
        float scaleX = bodyScale * widthFactor;
        float scaleY = bodyScale / widthFactor;
        // Grounded foot compensation so squashing flattens against the bottom rather than shrinking up
        float groundLift = baseR * CLOUD_FOOT_Y * (1.0f - scaleY);

        // ===== 2. Colors (Pure alpha over #000000 AMOLED replaces costly ColorFilter shader!) =====
        int eyeLum = clamp255(255f * lum * (1f - 0.14f * muteBlend));
        int eyeColor = Color.rgb(eyeLum, eyeLum, eyeLum);

        canvas.save();
        canvas.translate(cx + bodyOffsetX, cy + bodyOffsetY + groundLift);
        if (Math.abs(bodyTurnDeg) >= 0.05f) {
            canvas.rotate(bodyTurnDeg);
        }
        canvas.scale(scaleX, scaleY);

        // A. Subtle restrained blue contour ripple ONLY when sound > noise floor (invisible when quiet)
        if (audioBlend > 0.01f && connectBlend > 0.05f) {
            float vis = audioBlend * connectBlend * lum;
            float ringExpand = 1.042f + smoothLevel * 0.055f + 0.010f * (float) Math.sin(haloPhase);
            canvas.save();
            canvas.scale(ringExpand, ringExpand);
            auraSpritePaint.setAlpha(Math.round((95f + 115f * smoothLevel) * vis));
            canvas.drawBitmap(auraSprite, -spriteHalfW, -spriteHalfH, auraSpritePaint);
            canvas.restore();
        }

        // B. Subtle pulsing outline while waiting for PC connection
        if (connectBlend < 0.98f) {
            float disAlpha = (1f - connectBlend) * lum;
            float pulse = 0.5f + 0.5f * (float) Math.sin(tSec * 3.0);
            float waitScale = 1.045f + pulse * 0.055f;
            canvas.save();
            canvas.scale(waitScale, waitScale);
            auraSpritePaint.setAlpha(Math.round((50f + 85f * (1f - pulse)) * disAlpha));
            canvas.drawBitmap(auraSprite, -spriteHalfW, -spriteHalfH, auraSpritePaint);
            canvas.restore();
        }

        // C. Crisp pre-baked Bloub Cloud body sprite (fast NEON blit, 0 ColorFilter overhead)
        // Additive second pass over pure black gives exact linear RGB blend with zero midpoint dip.
        int bodyAlpha = clamp255(255f * lum);
        if (muteBlend < 0.02f) {
            bodySpritePaint.setAlpha(bodyAlpha);
            canvas.drawBitmap(bodySprite, -spriteHalfW, -spriteHalfH, bodySpritePaint);
        } else if (muteBlend > 0.98f) {
            bodySpritePaint.setAlpha(bodyAlpha);
            canvas.drawBitmap(mutedBodySprite, -spriteHalfW, -spriteHalfH, bodySpritePaint);
        } else {
            bodySpritePaint.setAlpha(clamp255(bodyAlpha * (1f - muteBlend)));
            canvas.drawBitmap(bodySprite, -spriteHalfW, -spriteHalfH, bodySpritePaint);
            bodySpriteAddPaint.setAlpha(clamp255(bodyAlpha * muteBlend));
            canvas.drawBitmap(mutedBodySprite, -spriteHalfW, -spriteHalfH, bodySpriteAddPaint);
        }

        // ===== 3. Bloub 3D Tangent-Plane Gaze & Eyes =====
        // Base resting natural gaze (matches Bloub's iconic friendly 3/4 look & clockwise cloud tilt)
        float yawDeg = 12.0f + gazeX * 30.0f;
        float pitchDeg = 7.5f - gazeY * 25.0f;
        float rollDeg = 4.0f + headTilt * 0.35f;

        if (thinkFactor > 0.05f) {
            // Bloub "think": look gently upward and sweep left <-> right
            float thinkYaw = thinkSway * 20.0f;
            float thinkPitch = 20.0f + 3.0f * (float) Math.cos(tSec * 2.3);
            yawDeg = lerp(yawDeg, thinkYaw, thinkFactor);
            pitchDeg = lerp(pitchDeg, thinkPitch, thinkFactor);
            rollDeg = lerp(rollDeg, -thinkSway * 3.5f, thinkFactor);
        }
        if (audioBlend > 0.02f) {
            // Bloub "listen/speak": attentive slight turn + pitch lift with audio energy
            yawDeg += (-4.0f - 4.0f * smoothLevel) * audioBlend;
            pitchDeg += (3.0f + 4.5f * smoothLevel) * audioBlend;
            rollDeg += 1.5f * audioBlend;
        }
        if (sleepBlend > 0.02f) {
            yawDeg = lerp(yawDeg, -4.0f, sleepBlend);
            pitchDeg = lerp(pitchDeg, -12.0f + 1.5f * sleepBreath, sleepBlend);
            rollDeg = lerp(rollDeg, 1.0f, sleepBlend);
        }
        if (muteBlend > 0.02f) {
            yawDeg = lerp(yawDeg, 0f, muteBlend);
            pitchDeg = lerp(pitchDeg, -6.0f, muteBlend);
            rollDeg = lerp(rollDeg, 0f, muteBlend);
        }

        // Base eye parameters in reference-radius units (Bloub "natural": gap=0.535, w=0.216, h=0.453)
        float gap = 0.535f;
        float lw = 0.216f, lh = 0.453f, lbend = 0f, ldy = 0f;
        float rw = 0.216f, rh = 0.453f, rbend = 0f, rdy = 0f;

        // Subtle attentive eye lift during live voice (listen.ts / speak.ts)
        float audioLift = audioBlend * (0.05f + 0.14f * smoothLevel);
        lh *= (1.0f + audioLift);
        rh *= (1.0f + audioLift);
        lw *= (1.0f + audioLift * 0.35f);
        rw *= (1.0f + audioLift * 0.35f);

        // Idle micro-expressions (Bloub catalog: smile, curious, wink, drowsy)
        float happyAmt = Math.max(waveBlend, (activeExpr == NomiFaceView.EXPR_HAPPY ? exprBlend : 0f));
        if (happyAmt > 0.01f) {
            gap = lerp(gap, 0.66f, happyAmt);
            lw = lerp(lw, 0.46f, happyAmt);
            lh = lerp(lh, 0.145f, happyAmt);
            lbend = lerp(lbend, 0.095f, happyAmt);
            ldy = lerp(ldy, -0.050f, happyAmt);

            rw = lerp(rw, 0.46f, happyAmt);
            rh = lerp(rh, 0.145f, happyAmt);
            rbend = lerp(rbend, 0.095f, happyAmt);
            rdy = lerp(rdy, -0.050f, happyAmt);
        }

        if (activeExpr == NomiFaceView.EXPR_WINK && exprBlend > 0.01f) {
            gap = lerp(gap, 0.59f, exprBlend);
            // Right eye winks into a cheerful arc; left eye stays bright & slightly lifted
            lh = lerp(lh, 0.48f, exprBlend);
            rw = lerp(rw, 0.44f, exprBlend);
            rh = lerp(rh, 0.140f, exprBlend);
            rbend = lerp(rbend, 0.095f, exprBlend);
            rdy = lerp(rdy, -0.04f, exprBlend);
        }

        if (activeExpr == NomiFaceView.EXPR_CURIOUS && exprBlend > 0.01f) {
            // Bloub "curious": iconic asymmetric wide + tiny eye!
            gap = lerp(gap, 0.605f, exprBlend);
            if (curiousSign >= 0f) {
                lw = lerp(lw, 0.355f, exprBlend);
                lh = lerp(lh, 0.495f, exprBlend);
                rw = lerp(rw, 0.205f, exprBlend);
                rh = lerp(rh, 0.255f, exprBlend);
                rdy = lerp(rdy, -0.055f, exprBlend);
            } else {
                lw = lerp(lw, 0.205f, exprBlend);
                lh = lerp(lh, 0.255f, exprBlend);
                ldy = lerp(ldy, -0.055f, exprBlend);
                rw = lerp(rw, 0.355f, exprBlend);
                rh = lerp(rh, 0.495f, exprBlend);
            }
        }

        if (activeExpr == NomiFaceView.EXPR_YAWN && exprBlend > 0.01f) {
            // Bloub "drowsy": soft downward relaxed lids
            gap = lerp(gap, 0.62f, exprBlend);
            lw = lerp(lw, 0.40f, exprBlend);
            lh = lerp(lh, 0.145f, exprBlend);
            lbend = lerp(lbend, -0.055f, exprBlend);
            ldy = lerp(ldy, 0.09f, exprBlend);

            rw = lerp(rw, 0.40f, exprBlend);
            rh = lerp(rh, 0.145f, exprBlend);
            rbend = lerp(rbend, -0.055f, exprBlend);
            rdy = lerp(rdy, 0.09f, exprBlend);
        }

        // Mute / Sleep closed eyelids: flat horizontal mute eyes vs downward sleep eyelids
        float restClosed = Math.max(muteBlend, sleepBlend);
        if (restClosed > 0.01f) {
            boolean muteDominant = muteBlend >= sleepBlend;
            float targetBend = muteDominant ? MUTE_EYE_BEND : SLEEP_EYE_BEND;
            float targetH = muteDominant ? 0.105f : 0.110f;
            gap = lerp(gap, 0.62f, restClosed);
            lw = lerp(lw, 0.41f, restClosed);
            lh = lerp(lh, targetH, restClosed);
            lbend = lerp(lbend, targetBend, restClosed);
            ldy = lerp(ldy, 0.05f * sleepBlend, restClosed);

            rw = lerp(rw, 0.41f, restClosed);
            rh = lerp(rh, targetH, restClosed);
            rbend = lerp(rbend, targetBend, restClosed);
            rdy = lerp(rdy, 0.05f * sleepBlend, restClosed);
        }

        // Blink vertical open factor (Bloub smooth eyelid shut)
        float open = 1.0f - blinkClose * 0.88f;

        // Compute Bloub tangent-plane basis vectors (cached across invariant gaze frames)
        if (yawDeg != cachedYawDeg || pitchDeg != cachedPitchDeg || rollDeg != cachedRollDeg) {
            cachedYawDeg = yawDeg;
            cachedPitchDeg = pitchDeg;
            cachedRollDeg = rollDeg;

            float yr = (float) Math.toRadians(yawDeg);
            float pr = (float) Math.toRadians(pitchDeg);
            float rr = (float) Math.toRadians(rollDeg);
            float sy = (float) Math.sin(yr), cyRad = (float) Math.cos(yr);
            float sp = (float) Math.sin(pr), cp = (float) Math.cos(pr);
            float sr = (float) Math.sin(rr), cr = (float) Math.cos(rr);

            cachedSy = sy;
            cachedSp = sp;
            cachedCp = cp;
            cachedRightX = cyRad * cr + sy * sp * sr;
            cachedRightY = cp * sr;
            cachedDownX = (sy * sp * cr - cyRad * sr) * PROJECTION_WEIGHT;
            cachedDownY = PROJECTION_WEIGHT * cp * cr + FRONT_WEIGHT;

            // Projected face center displacement along cloud's safe travel envelope
            cachedFaceDx = sy * cp * CLOUD_TRAVEL_X * 0.62f;
            cachedFaceDy = -sp * CLOUD_TRAVEL_Y * 0.62f;
        }

        float sy = cachedSy;
        float sp = cachedSp;
        float cp = cachedCp;
        float rightX = cachedRightX;
        float rightY = cachedRightY;
        float downX = cachedDownX;
        float downY = cachedDownY;
        float faceDx = cachedFaceDx;
        float faceDy = cachedFaceDy;
        float halfGap = Math.max(rightX * gap, 0.34f) * 0.5f;

        // Fit scale inside cloud silhouette when gazing strongly to the edge
        float fitScale = 0.96f;

        eyeFillPaint.setColor(eyeColor);
        eyeStrokePaint.setColor(eyeColor);

        drawProjectedEye(
                canvas, baseR * fitScale,
                faceDx - halfGap, faceDy + ldy - gap * rightY * 0.5f,
                lw, lh, lbend, open,
                -1f, rightX, rightY, downX, downY, sy, sp, cp);

        drawProjectedEye(
                canvas, baseR * fitScale,
                faceDx + halfGap, faceDy + rdy + gap * rightY * 0.5f,
                rw, rh, rbend, open,
                1f, rightX, rightY, downX, downY, sy, sp, cp);

        // ===== 4. High-contrast crossed-out microphone glyph when muted =====
        if (muteBlend > MUTE_GLYPH_THRESHOLD) {
            float unitPx = baseR * fitScale;
            drawMuteMicGlyph(
                    canvas,
                    faceDx * unitPx,
                    (faceDy + 0.45f) * unitPx,
                    baseR,
                    muteBlend,
                    lum,
                    eyeColor);
        }

        canvas.restore();
    }

    private void drawMuteMicGlyph(
            Canvas canvas,
            float gx,
            float gy,
            float baseR,
            float muteBlend,
            float lum,
            int eyeColor) {

        float glyphFade = Math.min(1f, (muteBlend - MUTE_GLYPH_THRESHOLD) / (1f - MUTE_GLYPH_THRESHOLD));
        int glyphAlpha = clamp255(255f * glyphFade);
        if (glyphAlpha <= 0) return;

        float s = baseR * 0.22f;
        float slideY = (1f - glyphFade) * baseR * 0.06f;
        float strokeW = Math.max(2.6f, s * 0.15f);

        muteGlyphFillPaint.setColor(eyeColor);
        muteGlyphFillPaint.setAlpha(glyphAlpha);

        muteGlyphStrokePaint.setColor(eyeColor);
        muteGlyphStrokePaint.setAlpha(glyphAlpha);
        muteGlyphStrokePaint.setStrokeWidth(strokeW);

        int cutR = clamp255(lerp(BODY_R, MUTE_R, muteBlend) * lum);
        int cutG = clamp255(lerp(BODY_G, MUTE_G, muteBlend) * lum);
        int cutB = clamp255(lerp(BODY_B, MUTE_B, muteBlend) * lum);
        muteGlyphCutoutPaint.setColor(Color.rgb(cutR, cutG, cutB));
        muteGlyphCutoutPaint.setAlpha(glyphAlpha);
        muteGlyphCutoutPaint.setStrokeWidth(strokeW * 2.05f);

        canvas.save();
        canvas.translate(gx, gy + slideY);

        // 1. Microphone capsule head
        float capHalfW = 0.31f * s;
        muteGlyphRect.set(-capHalfW, -0.88f * s, capHalfW, 0.24f * s);
        canvas.drawRoundRect(muteGlyphRect, capHalfW, capHalfW, muteGlyphFillPaint);

        // 2. U-shaped cradle arc embracing the lower half of the capsule
        float cradleR = 0.56f * s;
        muteGlyphRect.set(-cradleR, -0.32f * s, cradleR, 0.56f * s);
        canvas.drawArc(muteGlyphRect, 0f, 180f, false, muteGlyphStrokePaint);

        // 3. Vertical stand stem below cradle
        canvas.drawLine(0f, 0.56f * s, 0f, 0.92f * s, muteGlyphStrokePaint);

        // 4. Cutout gap behind diagonal slash for crisp legibility over the white mic head
        float slashX = 0.76f * s;
        float slashY1 = -0.74f * s;
        float slashY2 = 0.78f * s;
        canvas.drawLine(-slashX, slashY1, slashX, slashY2, muteGlyphCutoutPaint);

        // 5. Crisp diagonal mute slash
        canvas.drawLine(-slashX, slashY1, slashX, slashY2, muteGlyphStrokePaint);

        canvas.restore();
    }

    private void drawProjectedEye(
            Canvas canvas,
            float unitPx,
            float ex,
            float ey,
            float width,
            float height,
            float bend,
            float open,
            float side,
            float rightX,
            float rightY,
            float downX,
            float downY,
            float sy,
            float sp,
            float cp) {

        float acrossX = PROJECTION_WEIGHT * (rightX * TANGENT_X - side * sy * cp * TANGENT_Z)
                + FRONT_WEIGHT * TANGENT_X;
        float acrossY = PROJECTION_WEIGHT * (rightY * TANGENT_X + side * sp * TANGENT_Z);

        // Set 2D affine matrix in pixel coordinates
        eyeMatrixVals[0] = acrossX;
        eyeMatrixVals[1] = downX * open;
        eyeMatrixVals[2] = ex * unitPx;
        eyeMatrixVals[3] = acrossY;
        eyeMatrixVals[4] = downY * open;
        eyeMatrixVals[5] = ey * unitPx;
        eyeMatrixVals[6] = 0f;
        eyeMatrixVals[7] = 0f;
        eyeMatrixVals[8] = 1f;
        eyeMatrix.setValues(eyeMatrixVals);

        canvas.save();
        canvas.concat(eyeMatrix);

        float wPx = width * unitPx;
        float hPx = height * unitPx;

        if (Math.abs(bend) > 0.012f && width > height * 1.15f) {
            // Curved Bloub eyelid arc (smile, wink, drowsy, sleep):
            // round-capped quadratic midline reproduces eyeCurve() cleanly with zero allocations.
            float strokeW = Math.max(6.0f, hPx);
            float halfSpan = Math.max(4f, (wPx - strokeW) * 0.5f);
            float risePx = bend * unitPx * 1.45f;

            eyeArcPath.reset();
            eyeArcPath.moveTo(-halfSpan, risePx * 0.40f);
            eyeArcPath.quadTo(0f, -risePx * 0.95f, halfSpan, risePx * 0.40f);

            eyeStrokePaint.setStrokeWidth(strokeW);
            canvas.drawPath(eyeArcPath, eyeStrokePaint);
        } else {
            // Crisp Bloub capsule / stadium eye (natural, curious, focus, blink, mute)
            float hw = wPx * 0.5f;
            float hh = Math.max(3.0f, hPx * 0.5f);
            float corner = Math.min(hw, hh);
            eyeRect.set(-hw, -hh, hw, hh);
            canvas.drawRoundRect(eyeRect, corner, corner, eyeFillPaint);
        }

        canvas.restore();
    }

    private static float lerp(float a, float b, float t) {
        return a + (b - a) * t;
    }

    private static int clamp255(float v) {
        return Math.max(0, Math.min(255, Math.round(v)));
    }
}
