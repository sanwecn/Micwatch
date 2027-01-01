package com.nomi.watchmic;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.SweepGradient;
import android.os.SystemClock;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.ViewConfiguration;
import android.view.WindowInsets;

/**
 * NIO NOMI Mate 2.0/3.0 inspired monochrome animation & gesture engine for square and round AMOLED.
 * Rendered on a dedicated SurfaceView + single-owner RenderThread (immune to ViewRootImpl
 * BufferQueue leaks and Adreno 304 EGL 12301 halts).
 */
public class NomiFaceView extends SurfaceView implements SurfaceHolder.Callback {

    public interface GestureListener {
        void onDoubleTapMute();
        void onLongPressBackToModes();
        void onSurfaceWedged();
    }

    // Idle micro-expression catalog
    static final int EXPR_NONE = 0;
    static final int EXPR_HAPPY = 1;
    static final int EXPR_WINK = 2;
    static final int EXPR_CURIOUS = 3;
    static final int EXPR_YAWN = 4;

    // Strict monochrome NIO NOMI palette (pure black AMOLED + restrained ice-white glow)
    private static final int FG_R = 234;
    private static final int FG_G = 244;
    private static final int FG_B = 255;
    private static final int COLOR_FG = 0xFF000000 | (FG_R << 16) | (FG_G << 8) | FG_B;

    // Distinct warm-amber tone for Wi-Fi duplex echo-interlock visual feedback (never confused with mic pickup or mute)
    private static final int ECHO_R = 240;
    private static final int ECHO_G = 184;
    private static final int ECHO_B = 88;
    private static final int COLOR_ECHO = 0xFF000000 | (ECHO_R << 16) | (ECHO_G << 8) | ECHO_B;

    static final float MAX_OVERLAY_FONT_SCALE = 1.35f;
    static final float ROUND_BOTTOM_INSET_FACTOR = 0.15f;
    private static final float HINT_TEXT_SP = 10f;
    private static final float HUD_TEXT_SP = 11f;
    private static final float GESTURE_HINT_TEXT_SP = 9f;
    private static final float IP_TEXT_SP = 9f;
    private static final float OVERLAY_STROKE_DP = 2.5f;
    private static final float RING_PAD_DP = 6f;
    private static final float SQUARE_BOTTOM_MARGIN_DP = 16f;
    private static final float SQUARE_HUD_BAR_INSET_DP = 8f;
    private static final float ROUND_HUD_ARC_INSET_DP = 10f;
    private static final float MIN_OVERLAY_TEXT_DP = 8f;
    private static final float TEXT_EDGE_MARGIN_DP = 6f;
    static final float MAX_WAITING_DRIFT_OFFSET_PX = 3.0f;
    private static final String ELLIPSIS = "\u2026";

    static final long DOUBLE_TAP_WINDOW_MS = 340L;
    private static final long LONG_PRESS_DURATION_MS = 720L;
    private static final long IDLE_SLEEP_DELAY_MS = 45000L;
    static final long HUD_DURATION_MS = 1600L;
    static final long SINGLE_TAP_HINT_DURATION_MS = 2600L;
    static final long ONBOARDING_HINT_DURATION_MS = 4000L;
    private static final long WAVE_HELLO_DURATION_MS = 2300L;

    static final long FRAME_INTERVAL_ACTIVE_MS = 22L;
    static final long FRAME_INTERVAL_AWAKE_IDLE_BLOUB_MS = 33L;
    static final long FRAME_INTERVAL_AWAKE_IDLE_NOMI_MS = 42L;
    static final long FRAME_INTERVAL_DISCONNECTED_MS = 60L;
    static final long FRAME_INTERVAL_DEEP_REST_MS = 333L;

    // Precomputed LUTs (0 calls to Math.pow / per-vertex sin/cos in hot render loop!)
    private static final int HALO_STEPS = 80;
    private static final float[] SQUIRCLE_UX = new float[HALO_STEPS + 1];
    private static final float[] SQUIRCLE_UY = new float[HALO_STEPS + 1];
    private static final float[] HARM_SIN2 = new float[HALO_STEPS + 1];
    private static final float[] HARM_COS2 = new float[HALO_STEPS + 1];
    private static final float[] HARM_SIN3 = new float[HALO_STEPS + 1];
    private static final float[] HARM_COS3 = new float[HALO_STEPS + 1];
    private static final float[] HARM_SIN5 = new float[HALO_STEPS + 1];
    private static final float[] HARM_COS5 = new float[HALO_STEPS + 1];

    static {
        final double exp = 2.0 / 4.2;
        for (int i = 0; i <= HALO_STEPS; i++) {
            double theta = i * (2.0 * Math.PI / HALO_STEPS);
            double ct = Math.cos(theta);
            double st = Math.sin(theta);
            SQUIRCLE_UX[i] = (float) (Math.signum(ct) * Math.pow(Math.abs(ct), exp));
            SQUIRCLE_UY[i] = (float) (Math.signum(st) * Math.pow(Math.abs(st), exp));
            HARM_SIN2[i] = (float) Math.sin(2.0 * theta);
            HARM_COS2[i] = (float) Math.cos(2.0 * theta);
            HARM_SIN3[i] = (float) Math.sin(3.0 * theta);
            HARM_COS3[i] = (float) Math.cos(3.0 * theta);
            HARM_SIN5[i] = (float) Math.sin(5.0 * theta);
            HARM_COS5[i] = (float) Math.cos(5.0 * theta);
        }
    }

    // Paints
    private final Paint eyeCorePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint haloPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint haloGlowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint arcPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint handFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint handStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint bannerFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint bannerStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint echoHaloPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint echoHaloGlowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint echoPillFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint echoPillStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint echoTextPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint.FontMetrics tempFontMetrics = new Paint.FontMetrics();
    private final FittedText cachedBannerText = new FittedText();
    private final FittedText cachedWaitingText = new FittedText();
    private final FittedText cachedIpText = new FittedText();
    private final FittedText cachedGestureHintText = new FittedText();
    private final FittedText cachedEchoText = new FittedText();
    private final FittedText cachedDowngradeText = new FittedText();

    private final Path tempPath = new Path();
    private final Path wavePath = new Path();
    private final Path squircleUnitPath = new Path();
    private float cachedSquircleW = -1f, cachedSquircleH = -1f;
    private final RectF tempRect = new RectF();
    private final Matrix sweepMatrix = new Matrix();
    private SweepGradient cometShader;
    private Bitmap eyeGlowSprite;
    private final Paint spritePaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);

    private final Object surfaceLock = new Object();
    private volatile boolean surfaceReady = false;
    private volatile boolean running = false;
    private Thread renderThread;
    private GestureListener gestureListener;
    private final BloubCloudRenderer bloubCloudRenderer = new BloubCloudRenderer();

    // External state
    private volatile Skin skin = Skin.NOMI;
    private volatile Mode mode = Mode.USB;
    private volatile boolean connected = false;
    private volatile boolean muted = false;
    private volatile boolean wifiDuplexActive = false;
    private volatile boolean echoSuppressed = false;
    private volatile float targetLevel = 0f;
    private volatile String localIp = "";

    // Transient HUD (crown volume/gain with right bar/arc, or text-only status banner pill)
    private volatile String hudLabel = "";
    private volatile float hudProgress = 0f;
    private volatile boolean hudShowBar = false;
    private volatile long hudStartTime = 0L;
    private volatile long hudExpireTime = 0L;

    // Contextual bottom gesture hint (single-tap or one-time onboarding after wave-hello)
    private volatile long gestureHintStartTime = 0L;
    private volatile long gestureHintExpireTime = 0L;
    private volatile long pendingOnboardingHintMs = 0L;

    // Timing
    private long startTimeMs = SystemClock.uptimeMillis();
    private volatile long lastActivityMs = SystemClock.uptimeMillis();
    private long lastFrameMs = SystemClock.uptimeMillis();

    // Restrained original NOMI acoustic halo physics (pure black borderless when quiet)
    private static final long AUDIO_HOLD_MS = 500L;
    private float smoothLevel = 0f;
    private float audioBlend = 0f;
    private long lastAudioSignalMs = 0L;

    private float muteBlend = 0f;
    private float echoBlend = 0f;
    private float sleepBlend = 0f;
    private float connectBlend = 0f;

    // Wave-hello gesture on connect
    private long waveHelloEndMs = 0L;
    private float waveBlend = 0f;

    // Idle micro-expression scheduler
    private int activeExpr = EXPR_NONE;
    private long exprStartMs = 0L;
    private long exprDurationMs = 0L;
    private long nextExprMs = SystemClock.uptimeMillis() + 6500L;
    private int exprCounter = 0;
    private float exprBlend = 0f;
    private float curiousSign = 1f;

    // Spring-damper physics for organic NOMI head/gaze/tilt/bounce
    private float gazeX = 0f, gazeVelX = 0f, targetGazeX = 0f;
    private float gazeY = 0f, gazeVelY = 0f, targetGazeY = 0f;
    private float headTilt = 0f, headTiltVel = 0f, targetHeadTilt = 0f;
    private float eyeSquash = 0f, eyeSquashVel = 0f;

    private long nextGazeMs = SystemClock.uptimeMillis() + 3600L;

    // Organic blink (supports natural occasional double-blink)
    private long nextBlinkMs = SystemClock.uptimeMillis() + 2800L;
    private float blinkClose = 0f;
    private boolean blinking = false;
    private boolean doubleBlinkPending = false;
    private long blinkStartMs = 0L;

    // Continuous subtle halo ripple phase
    private float haloPhase = 0f;

    // Touch anti-accidental-touch state (volatile for safe UI->RenderThread reads)
    private final float dragCancelSlopSq;
    private final float doubleTapSlopSq;
    private volatile long lastTapUpMs = 0L;
    private volatile boolean singleTapPending = false;
    private float lastTapX = 0f;
    private float lastTapY = 0f;
    private volatile boolean pointerDown = false;
    private volatile long pointerDownMs = 0L;
    private float pointerDownX = 0f;
    private float pointerDownY = 0f;
    private volatile boolean longPressTriggered = false;

    // Cached display shape, chin insets & density-scaled overlay metrics (UI->RenderThread volatile)
    private volatile boolean isScreenRound;
    private volatile int bottomChinInsetPx = 0;
    private volatile float hintTextSizePx;
    private volatile float hudTextSizePx;
    private volatile float gestureHintTextSizePx;
    private volatile float ipTextSizePx;
    private volatile float overlayStrokePx;
    private volatile float ringPadPx;
    private volatile float squareBottomMarginPx;
    private volatile float squareHudBarInsetPx;
    private volatile float roundHudArcInsetPx;
    private volatile float minOverlayTextSizePx;
    private volatile float textEdgeMarginPx;
    private volatile int overlayMetricsVersion = 0;

    public NomiFaceView(Context context) {
        super(context);
        getHolder().setFormat(PixelFormat.RGBA_8888);
        getHolder().addCallback(this);
        setFocusable(true);

        DisplayMetrics dm = context.getResources().getDisplayMetrics();
        ViewConfiguration vc = ViewConfiguration.get(context);
        float dragSlop = computeDragCancelSlopPx(vc.getScaledTouchSlop(), dm.density);
        float doubleTapSlop = computeDoubleTapSlopPx(vc.getScaledDoubleTapSlop(), dm.density);
        dragCancelSlopSq = dragSlop * dragSlop;
        doubleTapSlopSq = doubleTapSlop * doubleTapSlop;

        isScreenRound = context.getResources().getConfiguration().isScreenRound();
        refreshOverlayMetrics();

        eyeCorePaint.setStyle(Paint.Style.FILL);
        eyeCorePaint.setColor(COLOR_FG);

        haloPaint.setStyle(Paint.Style.STROKE);
        haloPaint.setColor(COLOR_FG);
        haloPaint.setStrokeCap(Paint.Cap.ROUND);
        haloPaint.setStrokeJoin(Paint.Join.ROUND);

        haloGlowPaint.setStyle(Paint.Style.STROKE);
        haloGlowPaint.setColor(COLOR_FG);
        haloGlowPaint.setStrokeCap(Paint.Cap.ROUND);
        haloGlowPaint.setStrokeJoin(Paint.Join.ROUND);

        arcPaint.setStyle(Paint.Style.STROKE);
        arcPaint.setColor(COLOR_FG);
        arcPaint.setStrokeCap(Paint.Cap.ROUND);
        arcPaint.setStrokeJoin(Paint.Join.ROUND);

        handFillPaint.setStyle(Paint.Style.FILL);
        handFillPaint.setColor(Color.BLACK);

        handStrokePaint.setStyle(Paint.Style.STROKE);
        handStrokePaint.setColor(COLOR_FG);
        handStrokePaint.setStrokeCap(Paint.Cap.ROUND);
        handStrokePaint.setStrokeJoin(Paint.Join.ROUND);

        textPaint.setColor(COLOR_FG);
        textPaint.setTextAlign(Paint.Align.CENTER);
        textPaint.setTextSize(hintTextSizePx);

        bannerFillPaint.setStyle(Paint.Style.FILL);
        bannerFillPaint.setColor(Color.rgb(24, 28, 34));

        bannerStrokePaint.setStyle(Paint.Style.STROKE);
        bannerStrokePaint.setColor(COLOR_FG);
        bannerStrokePaint.setStrokeWidth(2.2f);

        echoHaloPaint.setStyle(Paint.Style.STROKE);
        echoHaloPaint.setColor(COLOR_ECHO);
        echoHaloPaint.setStrokeCap(Paint.Cap.ROUND);
        echoHaloPaint.setStrokeJoin(Paint.Join.ROUND);

        echoHaloGlowPaint.setStyle(Paint.Style.STROKE);
        echoHaloGlowPaint.setColor(COLOR_ECHO);
        echoHaloGlowPaint.setStrokeCap(Paint.Cap.ROUND);
        echoHaloGlowPaint.setStrokeJoin(Paint.Join.ROUND);

        echoPillFillPaint.setStyle(Paint.Style.FILL);
        echoPillFillPaint.setColor(Color.rgb(34, 26, 14));

        echoPillStrokePaint.setStyle(Paint.Style.STROKE);
        echoPillStrokePaint.setColor(COLOR_ECHO);
        echoPillStrokePaint.setStrokeWidth(2.0f);

        echoTextPaint.setColor(COLOR_ECHO);
        echoTextPaint.setTextAlign(Paint.Align.CENTER);
        echoTextPaint.setTextSize(hintTextSizePx);
    }

    private void refreshOverlayMetrics() {
        DisplayMetrics dm = getResources().getDisplayMetrics();
        float rawHintPx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, HINT_TEXT_SP, dm);
        float rawHudPx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, HUD_TEXT_SP, dm);
        float rawGesturePx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, GESTURE_HINT_TEXT_SP, dm);
        float rawIpPx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, IP_TEXT_SP, dm);
        hintTextSizePx = clampScaledSpPx(rawHintPx, HINT_TEXT_SP, dm.density, MAX_OVERLAY_FONT_SCALE);
        hudTextSizePx = clampScaledSpPx(rawHudPx, HUD_TEXT_SP, dm.density, MAX_OVERLAY_FONT_SCALE);
        gestureHintTextSizePx = clampScaledSpPx(rawGesturePx, GESTURE_HINT_TEXT_SP, dm.density, MAX_OVERLAY_FONT_SCALE);
        ipTextSizePx = clampScaledSpPx(rawIpPx, IP_TEXT_SP, dm.density, MAX_OVERLAY_FONT_SCALE);
        overlayStrokePx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, OVERLAY_STROKE_DP, dm);
        ringPadPx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, RING_PAD_DP, dm);
        squareBottomMarginPx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, SQUARE_BOTTOM_MARGIN_DP, dm);
        squareHudBarInsetPx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, SQUARE_HUD_BAR_INSET_DP, dm);
        roundHudArcInsetPx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, ROUND_HUD_ARC_INSET_DP, dm);
        minOverlayTextSizePx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, MIN_OVERLAY_TEXT_DP, dm);
        textEdgeMarginPx = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, TEXT_EDGE_MARGIN_DP, dm);
        overlayMetricsVersion = overlayMetricsVersion + 1;
    }

    int getOverlayMetricsVersion() {
        return overlayMetricsVersion;
    }

    static float computeDragCancelSlopPx(int scaledTouchSlopPx, float density) {
        float safeDensity = Math.max(0.5f, density);
        float minWatchSlop = 16f * safeDensity;
        return Math.max(scaledTouchSlopPx, minWatchSlop);
    }

    static float computeDoubleTapSlopPx(int scaledDoubleTapSlopPx, float density) {
        float safeDensity = Math.max(0.5f, density);
        if (scaledDoubleTapSlopPx > 0) {
            return scaledDoubleTapSlopPx;
        }
        return 45f * safeDensity;
    }

    static float clampScaledSpPx(float rawSpPx, float baseSp, float density, float maxFontScale) {
        float safeDensity = Math.max(0.5f, density);
        float minPx = baseSp * safeDensity * 0.85f;
        float maxPx = baseSp * safeDensity * Math.max(1.0f, maxFontScale);
        if (rawSpPx <= 0f) {
            return baseSp * safeDensity;
        }
        return Math.max(minPx, Math.min(maxPx, rawSpPx));
    }

    static float computeClampedSpPx(float baseSp, float density, float scaledDensity, float maxFontScale) {
        float safeDensity = Math.max(0.5f, density);
        float rawSpPx = (scaledDensity > 0f) ? (baseSp * scaledDensity) : (baseSp * safeDensity);
        return clampScaledSpPx(rawSpPx, baseSp, safeDensity, maxFontScale);
    }

    static float computeBottomTextBaselineY(
            int w,
            int h,
            boolean isRound,
            int bottomChinPx,
            float squareBottomMarginPx,
            float textSizePx) {
        if (w <= 0 || h <= 0) return 0f;
        int chin = Math.max(0, bottomChinPx);
        float baseMargin = Math.max(0f, squareBottomMarginPx);
        float margin;
        if (isRound) {
            float roundSafe = Math.min(w, h) * ROUND_BOTTOM_INSET_FACTOR;
            margin = Math.max(baseMargin, roundSafe) + chin;
        } else {
            margin = baseMargin + chin;
        }
        float baseline = h - margin;
        float minBaseline = Math.max(textSizePx, h * 0.68f);
        return Math.max(minBaseline, Math.min(h - 2f, baseline));
    }

    static float computeRoundHudArcRadius(int w, int h, float arcInsetPx, float strokeWidthPx) {
        if (w <= 0 || h <= 0) return 0f;
        float inset = Math.max(Math.max(0f, arcInsetPx), Math.max(0f, strokeWidthPx) * 2f);
        return Math.max(0f, Math.min(w, h) * 0.5f - inset);
    }

    /** Pre-allocated single-line text fit cache to avoid per-frame allocations in RenderThread. */
    static final class FittedText {
        String sourceText;
        float requestedSizePx;
        float minSizePx;
        float maxWidthPx;
        String fittedText = "";
        float fittedSizePx;
        float fittedWidthPx;
        float baselineCenterOffsetPx;
        boolean hasBaselineMetrics;
        int metricsVersion;
        boolean allowEllipsis;
        boolean valid;
    }

    /**
     * Computes symmetric available horizontal width around {@code w * 0.5f + centerOffsetX}
     * within the circular chord (on round displays) or display width (on square displays)
     * across vertical span {@code [yTop, yBottom]}, preserving {@code edgeMarginPx} on both sides.
     */
    static float computeSafeLineWidthPx(
            int w,
            int h,
            boolean isRound,
            float yTop,
            float yBottom,
            float centerOffsetX,
            float edgeMarginPx) {
        if (w <= 0 || h <= 0) return 0f;
        float margin = Math.max(0f, edgeMarginPx);
        float absOffset = Math.abs(centerOffsetX);
        float halfSpan;
        if (isRound) {
            float r = Math.min(w, h) * 0.5f;
            float cy = h * 0.5f;
            float dy = Math.max(Math.abs(yTop - cy), Math.abs(yBottom - cy));
            if (dy >= r) return 0f;
            halfSpan = (float) Math.sqrt(r * r - dy * dy);
        } else {
            halfSpan = w * 0.5f;
        }
        float availHalf = halfSpan - margin - absOffset;
        return Math.max(0f, availHalf * 2f);
    }

    /**
     * Fits single-line text into {@code maxWidthPx} by first scaling font size down to
     * {@code minSizePx}, then truncating with a trailing ellipsis when still too wide.
     * Reuses {@code out} as a zero-allocation cache when inputs are unchanged.
     */
    static FittedText fitSingleLineText(
            Paint paint,
            String text,
            float requestedSizePx,
            float minSizePx,
            float maxWidthPx,
            FittedText out) {
        return fitSingleLineText(paint, text, requestedSizePx, minSizePx, maxWidthPx, null, 0, out);
    }

    static FittedText fitSingleLineText(
            Paint paint,
            String text,
            float requestedSizePx,
            float minSizePx,
            float maxWidthPx,
            Paint.FontMetrics scratchMetrics,
            FittedText out) {
        return fitSingleLineText(paint, text, requestedSizePx, minSizePx, maxWidthPx, scratchMetrics, 0, out);
    }

    static FittedText fitSingleLineText(
            Paint paint,
            String text,
            float requestedSizePx,
            float minSizePx,
            float maxWidthPx,
            Paint.FontMetrics scratchMetrics,
            int metricsVersion,
            FittedText out) {
        FittedText result = (out != null) ? out : new FittedText();
        String safeText = (text != null) ? text : "";
        float safeReq = Math.max(1f, requestedSizePx);
        float safeMin = Math.min(safeReq, Math.max(1f, minSizePx));
        float safeMaxW = Math.max(0f, maxWidthPx);
        boolean needsBaseline = (scratchMetrics != null);

        if (result.valid
                && result.allowEllipsis
                && result.metricsVersion == metricsVersion
                && (!needsBaseline || result.hasBaselineMetrics)
                && (safeText == result.sourceText || safeText.equals(result.sourceText))
                && Math.abs(result.requestedSizePx - safeReq) < 0.05f
                && Math.abs(result.minSizePx - safeMin) < 0.05f
                && Math.abs(result.maxWidthPx - safeMaxW) < 0.5f) {
            return result;
        }

        result.sourceText = safeText;
        result.requestedSizePx = safeReq;
        result.minSizePx = safeMin;
        result.maxWidthPx = safeMaxW;
        result.metricsVersion = metricsVersion;
        result.allowEllipsis = true;
        result.valid = true;

        if (safeText.isEmpty() || safeMaxW <= 0f || paint == null) {
            result.fittedText = "";
            result.fittedSizePx = safeReq;
            result.fittedWidthPx = 0f;
            result.baselineCenterOffsetPx = 0f;
            result.hasBaselineMetrics = needsBaseline;
            return result;
        }

        paint.setTextSize(safeReq);
        float fullW = paint.measureText(safeText);
        if (fullW <= safeMaxW) {
            result.fittedText = safeText;
            result.fittedSizePx = safeReq;
            result.fittedWidthPx = fullW;
            cacheBaselineCenterOffset(paint, scratchMetrics, result);
            return result;
        }

        float scaledSize = (fullW > 0f) ? Math.max(safeMin, safeReq * (safeMaxW / fullW)) : safeMin;
        paint.setTextSize(scaledSize);
        float scaledW = paint.measureText(safeText);
        if (scaledW <= safeMaxW) {
            result.fittedText = safeText;
            result.fittedSizePx = scaledSize;
            result.fittedWidthPx = scaledW;
            cacheBaselineCenterOffset(paint, scratchMetrics, result);
            return result;
        }

        paint.setTextSize(safeMin);
        float ellipsisW = paint.measureText(ELLIPSIS);
        if (ellipsisW >= safeMaxW) {
            result.fittedText = ELLIPSIS;
            result.fittedSizePx = safeMin;
            result.fittedWidthPx = ellipsisW;
            cacheBaselineCenterOffset(paint, scratchMetrics, result);
            return result;
        }

        int lo = 0;
        int hi = safeText.length() - 1;
        int best = 0;
        float targetPrefixW = safeMaxW - ellipsisW;
        while (lo <= hi) {
            int mid = (lo + hi) >>> 1;
            float wPrefix = paint.measureText(safeText, 0, mid);
            if (wPrefix <= targetPrefixW) {
                best = mid;
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }
        if (best > 0 && Character.isHighSurrogate(safeText.charAt(best - 1))) {
            best--;
        }
        while (best > 0 && Character.isWhitespace(safeText.charAt(best - 1))) {
            best--;
        }

        String truncated = (best > 0) ? (safeText.substring(0, best) + ELLIPSIS) : ELLIPSIS;
        float truncW = paint.measureText(truncated);
        while (truncW > safeMaxW && best > 0) {
            best--;
            if (best > 0 && Character.isHighSurrogate(safeText.charAt(best - 1))) {
                best--;
            }
            truncated = (best > 0) ? (safeText.substring(0, best) + ELLIPSIS) : ELLIPSIS;
            truncW = paint.measureText(truncated);
        }

        result.fittedText = truncated;
        result.fittedSizePx = safeMin;
        result.fittedWidthPx = truncW;
        cacheBaselineCenterOffset(paint, scratchMetrics, result);
        return result;
    }

    /**
     * Fits single-line text into {@code maxWidthPx} using pure proportional font scaling
     * ({@code requestedSizePx * (maxWidthPx / measuredW)}) with no minimum font-size floor
     * and no ellipsis truncation, matching gesture hint and echo-suppression pill layout.
     * Reuses {@code out} as a zero-allocation cache when inputs are unchanged.
     */
    static FittedText fitScaledSingleLineText(
            Paint paint,
            String text,
            float requestedSizePx,
            float maxWidthPx,
            Paint.FontMetrics scratchMetrics,
            FittedText out) {
        return fitScaledSingleLineText(paint, text, requestedSizePx, maxWidthPx, scratchMetrics, 0, out);
    }

    static FittedText fitScaledSingleLineText(
            Paint paint,
            String text,
            float requestedSizePx,
            float maxWidthPx,
            Paint.FontMetrics scratchMetrics,
            int metricsVersion,
            FittedText out) {
        FittedText result = (out != null) ? out : new FittedText();
        String safeText = (text != null) ? text : "";
        float safeReq = Math.max(1f, requestedSizePx);
        float safeMaxW = Math.max(0f, maxWidthPx);
        boolean needsBaseline = (scratchMetrics != null);

        if (result.valid
                && !result.allowEllipsis
                && result.metricsVersion == metricsVersion
                && (!needsBaseline || result.hasBaselineMetrics)
                && (safeText == result.sourceText || safeText.equals(result.sourceText))
                && Math.abs(result.requestedSizePx - safeReq) < 0.05f
                && Math.abs(result.maxWidthPx - safeMaxW) < 0.5f) {
            return result;
        }

        result.sourceText = safeText;
        result.requestedSizePx = safeReq;
        result.minSizePx = 0f;
        result.maxWidthPx = safeMaxW;
        result.metricsVersion = metricsVersion;
        result.allowEllipsis = false;
        result.valid = true;

        if (safeText.isEmpty() || safeMaxW <= 0f || paint == null) {
            result.fittedText = "";
            result.fittedSizePx = safeReq;
            result.fittedWidthPx = 0f;
            result.baselineCenterOffsetPx = 0f;
            result.hasBaselineMetrics = needsBaseline;
            return result;
        }

        paint.setTextSize(safeReq);
        float measuredW = paint.measureText(safeText);
        float fittedSize = safeReq;
        float fittedW = measuredW;
        if (measuredW > safeMaxW && measuredW > 0f) {
            fittedSize = safeReq * (safeMaxW / measuredW);
            paint.setTextSize(fittedSize);
            fittedW = paint.measureText(safeText);
        }

        result.fittedText = safeText;
        result.fittedSizePx = fittedSize;
        result.fittedWidthPx = fittedW;
        cacheBaselineCenterOffset(paint, scratchMetrics, result);
        return result;
    }

    private static void cacheBaselineCenterOffset(
            Paint paint, Paint.FontMetrics scratchMetrics, FittedText result) {
        if (scratchMetrics != null) {
            paint.getFontMetrics(scratchMetrics);
            result.baselineCenterOffsetPx = -(scratchMetrics.ascent + scratchMetrics.descent) * 0.5f;
            result.hasBaselineMetrics = true;
        } else {
            result.baselineCenterOffsetPx = 0f;
            result.hasBaselineMetrics = false;
        }
    }

    static String getGestureHintText(Mode mode, boolean wifiDuplexActive) {
        if (mode == Mode.WIFI && wifiDuplexActive) {
            return WatchStrings.gestureHintVolume();
        }
        return WatchStrings.gestureHintGain();
    }

    static String getGestureHintText(Mode mode) {
        return getGestureHintText(mode, mode == Mode.WIFI);
    }

    static String getMuteBannerText(boolean muted) {
        return WatchStrings.muteBanner(muted);
    }

    static String getEchoSuppressedLabel() {
        return WatchStrings.echoSuppressedLabel();
    }

    static String getWifiDuplexDowngradedBadgeLabel() {
        return WatchStrings.wifiDuplexDowngradedBadgeLabel();
    }

    static boolean isEffectiveEchoSuppressed(boolean connected, boolean muted, boolean echoSuppressed) {
        return connected && !muted && echoSuppressed;
    }

    static boolean isEffectiveWifiDuplexDowngraded(Mode mode, boolean connected, boolean wifiDuplexActive) {
        return mode == Mode.WIFI && connected && !wifiDuplexActive;
    }

    static String resolveWifiDuplexTransitionBanner(
            Mode activeMode, boolean previousDuplexActive, boolean duplexActive, boolean connected) {
        if (activeMode != Mode.WIFI || previousDuplexActive == duplexActive) {
            return null;
        }
        if (!duplexActive) {
            return WatchStrings.wifiDuplexDowngradedBanner();
        }
        return connected ? WatchStrings.wifiDuplexRestoredBanner() : null;
    }

    static float computeBottomPillMaxWidthPx(
            int w,
            int h,
            boolean roundScreen,
            int chinInsetPx,
            float squareBottomMarginPx,
            float textEdgeMarginPx,
            float badgeTextSize) {
        if (w <= 0 || h <= 0) return 0f;
        float pillH = Math.max(26f, badgeTextSize * 1.95f);
        float safeBottomY = computeBottomTextBaselineY(
                w, h, roundScreen, chinInsetPx, squareBottomMarginPx, badgeTextSize);
        float pillCy = Math.max(h * 0.73f, safeBottomY - pillH * 0.30f);
        float chordAvailW = computeSafeLineWidthPx(
                w, h, roundScreen, pillCy - pillH * 0.5f, pillCy + pillH * 0.5f, 0f, textEdgeMarginPx);
        return Math.max(0f, Math.min(w * 0.76f, chordAvailW));
    }

    static float computeBottomPillMaxTextWidthPx(
            int w,
            int h,
            boolean roundScreen,
            int chinInsetPx,
            float squareBottomMarginPx,
            float textEdgeMarginPx,
            float badgeTextSize) {
        float maxPillW = computeBottomPillMaxWidthPx(
                w, h, roundScreen, chinInsetPx, squareBottomMarginPx, textEdgeMarginPx, badgeTextSize);
        float pillH = Math.max(26f, badgeTextSize * 1.95f);
        float pillHorizPad = pillH * 0.45f;
        float capTextW = roundScreen ? (w * 0.64f) : (w * 0.78f);
        return Math.max(0f, Math.min(capTextW, maxPillW - pillHorizPad * 2f));
    }

    static boolean shouldTriggerSingleTapHint(
            boolean singleTapPending, boolean pointerDown, long lastTapUpMs, long nowMs) {
        return singleTapPending && !pointerDown && (nowMs - lastTapUpMs) > DOUBLE_TAP_WINDOW_MS;
    }

    static boolean shouldTriggerOnboardingHint(
            long pendingOnboardingHintMs, boolean connected, long nowMs, long waveHelloEndMs, float waveBlend) {
        return pendingOnboardingHintMs > 0L && connected && nowMs >= waveHelloEndMs && waveBlend < 0.08f;
    }

    static float computeLongPressProgress(
            boolean pointerDown, boolean longPressTriggered, long pointerDownMs, long nowMs) {
        if (!pointerDown || longPressTriggered) return -1f;
        long held = nowMs - pointerDownMs;
        if (held <= 180L) return -1f;
        return Math.min(1f, (held - 180f) / (LONG_PRESS_DURATION_MS - 180f));
    }

    static float computeFadeVisibility(
            long nowMs, long startMs, long expireMs, float fadeInMs, float fadeOutMs) {
        if (nowMs >= expireMs || expireMs <= startMs) return 0f;
        float fadeIn = (fadeInMs > 0f) ? Math.min(1f, Math.max(0f, (nowMs - startMs) / fadeInMs)) : 1f;
        float fadeOut = (fadeOutMs > 0f) ? Math.min(1f, Math.max(0f, (expireMs - nowMs) / fadeOutMs)) : 1f;
        return Math.min(fadeIn, fadeOut);
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        requestApplyInsets();
    }

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        if (insets != null) {
            if (insets.isRound()) {
                isScreenRound = true;
            }
            bottomChinInsetPx = Math.max(0, insets.getSystemWindowInsetBottom());
        }
        return super.onApplyWindowInsets(insets);
    }

    @Override
    protected void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        if (newConfig != null) {
            isScreenRound = newConfig.isScreenRound();
        }
        refreshOverlayMetrics();
    }

    public void setGestureListener(GestureListener listener) {
        this.gestureListener = listener;
    }

    public void setMode(Mode mode) {
        this.mode = mode;
        this.wifiDuplexActive = (mode == Mode.WIFI);
        this.hudExpireTime = 0L;
        this.gestureHintExpireTime = 0L;
        this.pendingOnboardingHintMs = 0L;
        this.singleTapPending = false;
        this.lastTapUpMs = 0L;
        wakeUp();
    }

    public void setWifiDuplexActive(boolean active) {
        if (this.wifiDuplexActive != active) {
            this.wifiDuplexActive = active;
            wakeUp();
        }
    }

    public void setLocalIp(String ip) {
        String normalized = (ip != null) ? ip : "";
        if (!normalized.equals(this.localIp)) {
            this.localIp = normalized;
            wakeUp();
        }
    }

    public void setSkin(Skin skin) {
        this.skin = (skin != null) ? skin : Skin.NOMI;
        wakeUp();
    }

    public void setConnected(boolean connected) {
        if (this.connected != connected) {
            this.connected = connected;
            if (connected) {
                // Friendly NIO NOMI wave-hello gesture on connection
                waveHelloEndMs = SystemClock.uptimeMillis() + WAVE_HELLO_DURATION_MS;
                activeExpr = EXPR_NONE;
                nextExprMs = SystemClock.uptimeMillis() + 7500L;
                eyeSquashVel = 2.8f;
            } else {
                pendingOnboardingHintMs = 0L;
            }
            wakeUp();
        }
    }

    public boolean isMuted() {
        return muted;
    }

    public void setMuted(boolean muted) {
        if (this.muted != muted) {
            this.muted = muted;
            if (muted) activeExpr = EXPR_NONE;
            wakeUp();
        }
    }

    public boolean isEchoSuppressed() {
        return echoSuppressed;
    }

    public void setEchoSuppressed(boolean suppressed) {
        if (this.echoSuppressed != suppressed) {
            this.echoSuppressed = suppressed;
            if (suppressed) activeExpr = EXPR_NONE;
            wakeUp();
        }
    }

    public void updateAudioLevel(float level) {
        this.targetLevel = Math.max(0f, Math.min(1f, level));
        if (this.targetLevel > 0.06f) {
            lastActivityMs = SystemClock.uptimeMillis();
        }
    }

    public void showCrownHud(String label, float progress01) {
        long now = SystemClock.uptimeMillis();
        this.hudLabel = (label != null) ? label : "";
        this.hudProgress = Math.max(0f, Math.min(1f, progress01));
        this.hudShowBar = true;
        this.hudStartTime = now;
        this.hudExpireTime = now + HUD_DURATION_MS;
        wakeUp();
    }

    public void showStatusBanner(String label) {
        long now = SystemClock.uptimeMillis();
        this.hudLabel = (label != null) ? label : "";
        this.hudShowBar = false;
        this.hudStartTime = now;
        this.hudExpireTime = now + HUD_DURATION_MS;
        wakeUp();
    }

    public void scheduleOnboardingGestureHint(long durationMs) {
        if (durationMs <= 0L) return;
        this.pendingOnboardingHintMs = durationMs;
        wakeUp();
    }

    public void wakeUp() {
        lastActivityMs = SystemClock.uptimeMillis();
    }

    public void startAnimation() {
        synchronized (surfaceLock) {
            running = true;
            lastFrameMs = SystemClock.uptimeMillis();
            lastActivityMs = lastFrameMs;
            if (surfaceReady && renderThread == null) {
                startRenderThreadLocked();
            }
        }
    }

    public void stopAnimation() {
        Thread toJoin;
        synchronized (surfaceLock) {
            running = false;
            toJoin = renderThread;
            renderThread = null;
        }
        joinRenderThread(toJoin);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        synchronized (surfaceLock) {
            surfaceReady = true;
            if (running && renderThread == null) {
                startRenderThreadLocked();
            }
        }
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        // Canvas dimensions are read dynamically from lockCanvas() each frame
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        Thread toJoin;
        synchronized (surfaceLock) {
            surfaceReady = false;
            toJoin = renderThread;
            renderThread = null;
        }
        joinRenderThread(toJoin);
    }

    private void startRenderThreadLocked() {
        lastFrameMs = SystemClock.uptimeMillis();
        Thread t = new Thread(this::renderLoop, "NomiSurfaceRender");
        renderThread = t;
        t.start();
    }

    private static void joinRenderThread(Thread t) {
        if (t != null && t != Thread.currentThread()) {
            t.interrupt();
            try { t.join(600); } catch (InterruptedException ignored) {}
        }
    }

    static long computeTargetFrameIntervalMs(
            Skin skin,
            float audioBlend,
            float waveBlend,
            float connectBlend,
            float exprBlend,
            float muteBlend,
            float sleepBlend,
            boolean blinking,
            boolean isGazeMoving,
            boolean pointerDown,
            boolean singleTapPending,
            long nowMs,
            long hudExpireTime,
            long gestureHintExpireTime) {
        return computeTargetFrameIntervalMs(
                skin, audioBlend, waveBlend, connectBlend, exprBlend, muteBlend, 0f, sleepBlend,
                blinking, isGazeMoving, pointerDown, singleTapPending,
                nowMs, hudExpireTime, gestureHintExpireTime);
    }

    static long computeTargetFrameIntervalMs(
            Skin skin,
            float audioBlend,
            float waveBlend,
            float connectBlend,
            float exprBlend,
            float muteBlend,
            float echoBlend,
            float sleepBlend,
            boolean blinking,
            boolean isGazeMoving,
            boolean pointerDown,
            boolean singleTapPending,
            long nowMs,
            long hudExpireTime,
            long gestureHintExpireTime) {
        boolean isTransitioning = (muteBlend > 0.01f && muteBlend < 0.99f)
                || (echoBlend > 0.01f && echoBlend < 0.99f)
                || (sleepBlend > 0.01f && sleepBlend < 0.99f)
                || (connectBlend > 0.01f && connectBlend < 0.99f)
                || (waveBlend > 0.01f && waveBlend < 0.99f)
                || (exprBlend > 0.01f && exprBlend < 0.99f)
                || (audioBlend > 0.01f && audioBlend < 0.99f);
        boolean isActiveMotion = audioBlend > 0.02f || waveBlend > 0.02f
                || exprBlend > 0.02f || blinking || isGazeMoving || isTransitioning || pointerDown
                || singleTapPending
                || nowMs < hudExpireTime
                || nowMs < gestureHintExpireTime;
        if (isActiveMotion) {
            return FRAME_INTERVAL_ACTIVE_MS;
        }
        boolean isDeepRest = sleepBlend > 0.98f || muteBlend > 0.98f;
        if (isDeepRest) {
            return FRAME_INTERVAL_DEEP_REST_MS;
        }
        if (connectBlend <= 0.01f) {
            return FRAME_INTERVAL_DISCONNECTED_MS;
        }
        return (skin == Skin.BLOUB_CLOUD)
                ? FRAME_INTERVAL_AWAKE_IDLE_BLOUB_MS
                : FRAME_INTERVAL_AWAKE_IDLE_NOMI_MS;
    }

    static long computeFrameSleepMs(Skin skin, long targetMs, long spentMs) {
        // Keep the software renderer off the CPU between frames, even when
        // it misses a deadline. Count the normal pacing delay towards this audio headroom.
        long minYieldMs;
        if (skin == Skin.BLOUB_CLOUD && targetMs <= FRAME_INTERVAL_AWAKE_IDLE_BLOUB_MS) {
            // Leave a third of the cycle free, increasing the delay on a throttled watch.
            minYieldMs = Math.min(80L, Math.max((spentMs + 1L) / 2L, spentMs - targetMs));
        } else {
            minYieldMs = spentMs >= 10L ? Math.min(80L, spentMs * 2L) : 0L;
        }
        return Math.max(targetMs - spentMs, minYieldMs);
    }

    private void renderLoop() {
        int consecutiveLockFails = 0;
        Thread renderer = Thread.currentThread();
        Skin previousSkin = null;
        while (running && surfaceReady && !renderer.isInterrupted()) {
            Skin frameSkin = skin;
            if (frameSkin != previousSkin) {
                // On Wear 3100, background scheduling can extend a 17ms sleep to 50ms.
                // Stay below the urgent audio threads and only use normal priority for Bloub.
                renderer.setPriority(frameSkin == Skin.BLOUB_CLOUD ? Thread.NORM_PRIORITY : Thread.MIN_PRIORITY);
                previousSkin = frameSkin;
            }
            long frameStart = SystemClock.uptimeMillis();
            stepAnimation();

            boolean drewOk = false;
            Canvas canvas = null;
            SurfaceHolder holder = getHolder();
            synchronized (surfaceLock) {
                if (!running || !surfaceReady) break;
                if (holder.getSurface() != null && holder.getSurface().isValid()) {
                    try {
                        canvas = holder.lockCanvas();
                        if (canvas != null) {
                            renderFrame(canvas, canvas.getWidth(), canvas.getHeight());
                            drewOk = true;
                        }
                    } catch (Throwable ignored) {
                    } finally {
                        if (canvas != null) {
                            try {
                                holder.unlockCanvasAndPost(canvas);
                            } catch (Throwable ignored) {
                                drewOk = false;
                            }
                        }
                    }
                }
            }

            if (drewOk) {
                consecutiveLockFails = 0;
            } else if (running && surfaceReady) {
                consecutiveLockFails++;
                if (consecutiveLockFails >= 2) {
                    // Wear 3100 SurfaceFlinger wedged BufferQueueProducer (max dequeued buffer count = 2):
                    // Immediately trigger transparent SurfaceView hot-swap!
                    GestureListener gl = gestureListener;
                    if (gl != null) {
                        gl.onSurfaceWedged();
                    }
                    break;
                }
            }

            // Silky adaptive FPS pacing:
            // Active motion (audio / expression / blink / gaze spring / transitions / HUD) -> 45 FPS (22ms)
            // Calm awake breathing idle -> 30 FPS (33ms) for Bloub Cloud, 24 FPS (42ms) for NOMI
            // Steady disconnected waiting (connectBlend <= 0.01) -> ~16.7 FPS (60ms)
            // Deep rest (sleep / mute, steady) -> ~3 FPS (333ms) so slow breathing stays fluid with minimal CPU
            boolean isGazeMoving = Math.abs(targetGazeX - gazeX) > 0.008f
                    || Math.abs(targetGazeY - gazeY) > 0.008f
                    || Math.abs(gazeVelX) > 0.02f || Math.abs(gazeVelY) > 0.02f
                    || Math.abs(targetHeadTilt - headTilt) > 0.08f
                    || Math.abs(headTiltVel) > 0.08f
                    || Math.abs(eyeSquash) > 0.01f || Math.abs(eyeSquashVel) > 0.02f;
            long nowLoop = SystemClock.uptimeMillis();
            long targetMs = computeTargetFrameIntervalMs(
                    frameSkin,
                    audioBlend, waveBlend, connectBlend, exprBlend, muteBlend, echoBlend, sleepBlend,
                    blinking, isGazeMoving, pointerDown, singleTapPending,
                    nowLoop, hudExpireTime, gestureHintExpireTime);
            long spent = SystemClock.uptimeMillis() - frameStart;
            long sleepMs = computeFrameSleepMs(frameSkin, targetMs, spent);
            if (sleepMs > 0L) {
                try {
                    Thread.sleep(sleepMs);
                } catch (InterruptedException e) {
                    break;
                }
            }
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        long now = SystemClock.uptimeMillis();
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                pointerDown = true;
                longPressTriggered = false;
                pointerDownMs = now;
                pointerDownX = event.getX();
                pointerDownY = event.getY();
                return true;

            case MotionEvent.ACTION_MOVE:
                if (pointerDown) {
                    float dx = event.getX() - pointerDownX;
                    float dy = event.getY() - pointerDownY;
                    if (dx * dx + dy * dy > dragCancelSlopSq) {
                        pointerDown = false;
                        singleTapPending = false;
                        lastTapUpMs = 0L;
                    }
                }
                return true;

            case MotionEvent.ACTION_UP:
                if (pointerDown && !longPressTriggered) {
                    long pressTime = now - pointerDownMs;
                    if (pressTime < 280L) {
                        float dx = event.getX() - lastTapX;
                        float dy = event.getY() - lastTapY;
                        if (now - lastTapUpMs <= DOUBLE_TAP_WINDOW_MS && (dx * dx + dy * dy) < doubleTapSlopSq) {
                            lastTapUpMs = 0L;
                            singleTapPending = false;
                            gestureHintExpireTime = 0L;
                            wakeUp();
                            if (gestureListener != null) {
                                gestureListener.onDoubleTapMute();
                            }
                        } else {
                            lastTapUpMs = now;
                            lastTapX = event.getX();
                            lastTapY = event.getY();
                            singleTapPending = true;
                        }
                    } else {
                        singleTapPending = false;
                        lastTapUpMs = 0L;
                    }
                }
                pointerDown = false;
                return true;

            case MotionEvent.ACTION_CANCEL:
                pointerDown = false;
                singleTapPending = false;
                lastTapUpMs = 0L;
                return true;
        }
        return super.onTouchEvent(event);
    }

    private void stepAnimation() {
        stepAnimationAt(SystemClock.uptimeMillis());
    }

    void stepAnimationAt(long now) {
        float dt = Math.min(0.10f, Math.max(0.004f, (now - lastFrameMs) / 1000f));
        lastFrameMs = now;

        // Long-press check
        if (pointerDown && !longPressTriggered && (now - pointerDownMs) >= LONG_PRESS_DURATION_MS) {
            longPressTriggered = true;
            pointerDown = false;
            singleTapPending = false;
            lastTapUpMs = 0L;
            wakeUp();
            if (gestureListener != null) {
                gestureListener.onLongPressBackToModes();
            }
        }

        // Single-tap contextual hint (fires only after double-tap window closes with no second tap)
        if (shouldTriggerSingleTapHint(singleTapPending, pointerDown, lastTapUpMs, now)) {
            singleTapPending = false;
            lastTapUpMs = 0L;
            gestureHintStartTime = now;
            gestureHintExpireTime = now + SINGLE_TAP_HINT_DURATION_MS;
            wakeUp();
        }

        // Priority: Disconnected > Manual Mute > Echo-Guard Auto-Mute > Normal Pickup
        boolean effectiveEcho = isEffectiveEchoSuppressed(connected, muted, echoSuppressed);

        // Pre-AGC SNR-gated acoustic energy -> restrained halo fade & gentle eye life
        float lvlIn = (connected && !muted) ? targetLevel : 0f;
        float lvlRate = lvlIn > smoothLevel ? 14f : 5.5f;
        smoothLevel += (lvlIn - smoothLevel) * Math.min(1f, dt * lvlRate);

        if (connected && !muted && lvlIn > 0.06f) {
            lastAudioSignalMs = now;
            lastActivityMs = now;
        }
        if (effectiveEcho) {
            lastActivityMs = now;
        }
        boolean isAudioActive = connected && !muted && !effectiveEcho && lastAudioSignalMs > 0L
                && (now - lastAudioSignalMs) <= AUDIO_HOLD_MS;
        boolean isWaving = connected && !muted && !effectiveEcho && !isAudioActive && now < waveHelloEndMs;

        audioBlend = approach(audioBlend, isAudioActive ? 1f : 0f, dt, isAudioActive ? 5.8f : 3.2f);
        muteBlend = approach(muteBlend, muted ? 1f : 0f, dt, 7.0f);
        echoBlend = approach(echoBlend, effectiveEcho ? 1f : 0f, dt, effectiveEcho ? 9.5f : 6.0f);
        connectBlend = approach(connectBlend, connected ? 1f : 0f, dt, 4.5f);
        waveBlend = approach(waveBlend, isWaving ? 1f : 0f, dt, isWaving ? 8.0f : 5.0f);

        // One-time onboarding gesture hint after wave-hello animation ends
        long pendingHint = pendingOnboardingHintMs;
        if (shouldTriggerOnboardingHint(pendingHint, connected, now, waveHelloEndMs, waveBlend)) {
            pendingOnboardingHintMs = 0L;
            gestureHintStartTime = now;
            gestureHintExpireTime = now + pendingHint;
            wakeUp();
        }

        // Advance gentle halo ripple phase
        haloPhase += dt * (1.8f + smoothLevel * 2.4f);

        boolean shouldSleep = connected && !muted && !effectiveEcho && !isAudioActive && !isWaving
                && (now - lastActivityMs > IDLE_SLEEP_DELAY_MS)
                && (now > hudExpireTime) && (now >= gestureHintExpireTime) && !pointerDown;
        sleepBlend = approach(sleepBlend, shouldSleep ? 1f : 0f, dt, shouldSleep ? 1.1f : 6.5f);

        // Idle micro-expression scheduler (only in calm connected idle)
        boolean canExpress = connected && !muted && !effectiveEcho && !isAudioActive && !isWaving
                && !shouldSleep && now > hudExpireTime;
        if (!canExpress) {
            activeExpr = EXPR_NONE;
        } else if (activeExpr == EXPR_NONE && now >= nextExprMs) {
            // Cycle cleanly through NIO NOMI's signature micro-expressions
            int[] pool = new int[]{EXPR_HAPPY, EXPR_CURIOUS, EXPR_WINK, EXPR_YAWN};
            activeExpr = pool[exprCounter % pool.length];
            exprCounter++;
            exprStartMs = now;
            curiousSign = (exprCounter % 2 == 0) ? 1f : -1f;
            if (activeExpr == EXPR_WINK) exprDurationMs = 1550L;
            else if (activeExpr == EXPR_HAPPY) exprDurationMs = 2400L;
            else if (activeExpr == EXPR_CURIOUS) exprDurationMs = 2700L;
            else exprDurationMs = 2800L; // EXPR_YAWN
            eyeSquashVel = 1.6f;
        } else if (activeExpr != EXPR_NONE && (now - exprStartMs) >= exprDurationMs) {
            activeExpr = EXPR_NONE;
            long jitter = ((now * 1103515245L + 12345L) >>> 16) % 5000L;
            nextExprMs = now + 8500L + jitter;
        }
        exprBlend = approach(exprBlend, activeExpr != EXPR_NONE ? 1f : 0f, dt, activeExpr != EXPR_NONE ? 7.5f : 5.5f);

        // Determine target gaze & organic head tilt
        boolean hudActive = now < hudExpireTime;
        if (!connected) {
            // Thoughtful chin-rest waiting pose
            targetGazeX = 0.25f;
            targetGazeY = -0.18f;
            targetHeadTilt = -3.8f;
        } else if (hudActive && hudShowBar) {
            // Subtle glance toward the right crown HUD bar/arc while user turns crown!
            targetGazeX = 0.34f;
            targetGazeY = (0.5f - hudProgress) * 0.35f;
            targetHeadTilt = 2.0f;
        } else if (muteBlend > 0.4f || sleepBlend > 0.4f) {
            targetGazeX = 0f;
            targetGazeY = 0.12f;
            targetHeadTilt = 0f;
        } else if (isWaving) {
            targetGazeX = 0.06f;
            targetGazeY = -0.06f;
            targetHeadTilt = -5.5f;
        } else if (isAudioActive) {
            targetGazeX = 0f;
            targetGazeY = -0.02f;
            targetHeadTilt = 0f;
        } else if (activeExpr == EXPR_CURIOUS) {
            targetGazeX = curiousSign * 0.16f;
            targetGazeY = -0.10f;
            targetHeadTilt = curiousSign * 7.5f;
        } else if (activeExpr == EXPR_WINK) {
            targetGazeX = 0.08f;
            targetGazeY = -0.04f;
            targetHeadTilt = -4.5f;
        } else if (activeExpr == EXPR_HAPPY) {
            targetGazeX = 0f;
            targetGazeY = -0.06f;
            targetHeadTilt = 2.5f;
        } else if (activeExpr == EXPR_YAWN) {
            targetGazeX = 0f;
            targetGazeY = 0.08f;
            targetHeadTilt = -2.5f;
        } else {
            // Calm idle companionship glances
            targetHeadTilt = 0f;
            if (now >= nextGazeMs) {
                long hash = (now * 2654435761L) >>> 16;
                int pick = (int) (hash % 7);
                if (pick == 0) {
                    targetGazeX = -0.34f; targetGazeY = -0.04f;
                } else if (pick == 1) {
                    targetGazeX = 0.34f; targetGazeY = -0.04f;
                } else if (pick == 2) {
                    targetGazeX = 0.20f; targetGazeY = -0.18f;
                } else {
                    targetGazeX = 0f; targetGazeY = 0f;
                }
                nextGazeMs = now + 3600L + (hash % 3200L);
            }
        }

        // Critically-damped spring physics (zero-allocation scalar integration)
        float acc;
        acc = (targetGazeX - gazeX) * 26f - gazeVelX * 9.0f;
        gazeVelX += acc * dt;
        gazeX += gazeVelX * dt;

        acc = (targetGazeY - gazeY) * 26f - gazeVelY * 9.0f;
        gazeVelY += acc * dt;
        gazeY += gazeVelY * dt;

        acc = (targetHeadTilt - headTilt) * 30f - headTiltVel * 9.4f;
        headTiltVel += acc * dt;
        headTilt += headTiltVel * dt;

        acc = (0f - eyeSquash) * 110f - eyeSquashVel * 12f;
        eyeSquashVel += acc * dt;
        eyeSquash += eyeSquashVel * dt;

        // Organic blink with occasional double-blink (stays natural even during quiet sound)
        boolean allowBlink = muteBlend < 0.4f && sleepBlend < 0.4f
                && waveBlend < 0.45f && activeExpr == EXPR_NONE;
        if (!blinking && now >= nextBlinkMs && allowBlink) {
            blinking = true;
            blinkStartMs = now;
            doubleBlinkPending = ((now / 137L) % 5L == 0L);
        }
        if (blinking) {
            long elapsed = now - blinkStartMs;
            if (elapsed < 70L) {
                float p = elapsed / 70f;
                blinkClose = p * p;
            } else if (elapsed < 172L) {
                float p = (elapsed - 70f) / 102f;
                blinkClose = 1f - (1f - (1f - p) * (1f - p));
            } else {
                blinkClose = 0f;
                blinking = false;
                eyeSquashVel = -1.2f;
                if (doubleBlinkPending) {
                    doubleBlinkPending = false;
                    nextBlinkMs = now + 180L;
                } else {
                    long jitter = ((now * 1103515245L + 12345L) >>> 16) % 2800L;
                    nextBlinkMs = now + 3000L + jitter;
                }
            }
        } else {
            blinkClose = 0f;
        }
    }

    void renderFrame(Canvas canvas, int w, int h) {
        if (w <= 0 || h <= 0) return;
        canvas.drawColor(Color.BLACK);

        long now = SystemClock.uptimeMillis();
        double tSec = (now - startTimeMs) / 1000.0;

        // OLED anti-burn-in continuous Lissajous micro-orbit (+/- 9px X, +/- 11px Y)
        float driftX = (float) (Math.sin(tSec * 0.041) * 9.0);
        float driftY = (float) (Math.cos(tSec * 0.029) * 11.0);

        float lum = 1.0f - 0.50f * sleepBlend;
        int baseAlpha = Math.max(85, Math.min(255, Math.round(lum * 255f)));

        boolean roundScreen = isScreenRound;
        int chinInsetPx = bottomChinInsetPx;
        int metricsVersion = overlayMetricsVersion;

        // Deferred 0.28Hz breathing float (skipped on connected Bloub Cloud frames)
        float breatheWave = Float.NaN;

        if (skin == Skin.BLOUB_CLOUD) {
            bloubCloudRenderer.render(
                    canvas, w, h, roundScreen, tSec,
                    driftX, driftY, lum,
                    smoothLevel, audioBlend, muteBlend, sleepBlend, connectBlend, waveBlend,
                    activeExpr, exprBlend, curiousSign,
                    gazeX, gazeY, headTilt, eyeSquash, blinkClose, haloPhase);
        } else {
            breatheWave = (float) Math.sin(tSec * 1.75);
            float breatheY = breatheWave * (2.6f - sleepBlend * 1.2f);
            float breatheScale = 1.0f + breatheWave * 0.014f;

            float faceCx = w * 0.5f + driftX;
            float faceCy = h * 0.485f + driftY;
            float haloHalfW = w * 0.435f;
            float haloHalfH = h * 0.440f;

            // 1. Connecting Comet (when disconnected) or Ultra-Fine Restrained Sound Ripple Halo (when sound > noise floor)
            drawNomiHalo(canvas, faceCx, faceCy, haloHalfW, haloHalfH, tSec, breatheWave, baseAlpha);

            // 2. Original NIO NOMI Face ALWAYS stays present (borderless pure black when quiet, subtle eye life when active)
            int nomiAlpha = baseAlpha;
            canvas.save();
            canvas.translate(faceCx, faceCy + breatheY);
            canvas.rotate(headTilt);

            float domeOffsetX = gazeX * w * 0.095f;
            float domeOffsetY = gazeY * h * 0.065f;
            float eyeSep = w * 0.275f;
            float eyeBaseW = w * 0.130f * breatheScale;
            float eyeBaseH = w * 0.154f * breatheScale;

            // 3D spherical dome foreshortening
            float leftScaleX = 1.0f - gazeX * 0.11f;
            float rightScaleX = 1.0f + gazeX * 0.11f;
            float leftArcY = gazeX * gazeX * 4.5f + (gazeX > 0 ? gazeX * 3.5f : 0f);
            float rightArcY = gazeX * gazeX * 4.5f + (gazeX < 0 ? -gazeX * 3.5f : 0f);

            // Subtle restrained eye widening/breathing (~4-9%) when sound rises above ambient noise floor
            float openBoost = 1.0f + audioBlend * (0.04f + smoothLevel * 0.05f) + eyeSquash * 0.06f;
            float widthBoost = 1.0f + audioBlend * (0.015f + smoothLevel * 0.02f) - eyeSquash * 0.04f;

            // Curious expression: asymmetric eye scale (one wide, one slightly narrowed) + eyebrow arc
            float leftCuriousScale = 1f;
            float rightCuriousScale = 1f;
            if (activeExpr == EXPR_CURIOUS && exprBlend > 0.05f) {
                if (curiousSign > 0) {
                    leftCuriousScale = 1f - 0.14f * exprBlend;
                    rightCuriousScale = 1f + 0.16f * exprBlend;
                } else {
                    leftCuriousScale = 1f + 0.16f * exprBlend;
                    rightCuriousScale = 1f - 0.14f * exprBlend;
                }
            }

            // Happy / Wave / Wink crescent blend per eye
            float happyCrescent = Math.max(waveBlend, (activeExpr == EXPR_HAPPY ? exprBlend : 0f));
            float leftCrescent = happyCrescent;
            float rightCrescent = Math.max(happyCrescent, (activeExpr == EXPR_WINK ? exprBlend : 0f));

            // Sleepy yawn eye squint
            float yawnFactor = (activeExpr == EXPR_YAWN) ? exprBlend : 0f;

            float leftX = -eyeSep * 0.5f + domeOffsetX;
            float rightX = eyeSep * 0.5f + domeOffsetX;
            float eyeY = -h * 0.025f + domeOffsetY;

            drawNomiEye(canvas, leftX, eyeY + leftArcY,
                    eyeBaseW * leftScaleX * widthBoost * leftCuriousScale,
                    eyeBaseH * openBoost * leftCuriousScale * (1f - 0.42f * yawnFactor),
                    nomiAlpha, leftCrescent);
            drawNomiEye(canvas, rightX, eyeY + rightArcY,
                    eyeBaseW * rightScaleX * widthBoost * rightCuriousScale,
                    eyeBaseH * openBoost * rightCuriousScale * (1f - 0.42f * yawnFactor),
                    nomiAlpha, rightCrescent);

            // Curious raised eyebrow arc above the widened eye
            if (activeExpr == EXPR_CURIOUS && exprBlend > 0.05f) {
                float bx = (curiousSign > 0) ? rightX : leftX;
                float by = eyeY - eyeBaseH * 0.80f;
                arcPaint.setStrokeWidth(4.0f);
                arcPaint.setAlpha(Math.round(nomiAlpha * 0.85f * exprBlend));
                tempPath.reset();
                tempPath.moveTo(bx - 16f, by + 5f);
                tempPath.quadTo(bx, by - 8f, bx + 16f, by + 3f);
                canvas.drawPath(tempPath, arcPaint);
            }

            // Idle Expression Mouth (Happy Smile / Yawn Oval)
            float mouthCx = domeOffsetX * 0.55f;
            float mouthCy = h * 0.118f + domeOffsetY * 0.5f;
            if (waveBlend > 0.05f || (activeExpr == EXPR_HAPPY && exprBlend > 0.05f)) {
                float sm = Math.max(waveBlend, (activeExpr == EXPR_HAPPY ? exprBlend : 0f));
                arcPaint.setStrokeWidth(4.2f);
                arcPaint.setAlpha(Math.round(nomiAlpha * 0.88f * sm));
                tempPath.reset();
                tempPath.moveTo(mouthCx - 19f, mouthCy - 2f);
                tempPath.quadTo(mouthCx, mouthCy + 14f * sm, mouthCx + 19f, mouthCy - 2f);
                canvas.drawPath(tempPath, arcPaint);
            } else if (yawnFactor > 0.08f) {
                float yr = (8f + 9f * (float) Math.sin(Math.min(1f, (now - exprStartMs) / (float) Math.max(1L, exprDurationMs)) * Math.PI));
                arcPaint.setStrokeWidth(4.0f);
                arcPaint.setAlpha(Math.round(nomiAlpha * 0.82f * yawnFactor));
                tempRect.set(mouthCx - yr * 0.75f, mouthCy - yr * 0.85f, mouthCx + yr * 0.75f, mouthCy + yr * 0.85f);
                canvas.drawOval(tempRect, arcPaint);
            }

            // Minimalist Monochrome NIO NOMI Hand Gestures (non-audio companion states only)
            if (waveBlend > 0.05f) {
                drawWaveHelloHand(canvas, w, h, waveBlend, tSec, nomiAlpha);
            }
            if (muteBlend > 0.15f) {
                drawMuteShushHand(canvas, mouthCx, mouthCy + 8f, muteBlend, nomiAlpha);
            }
            if (connectBlend < 0.90f) {
                drawThinkingChinHand(canvas, w, h, 1f - connectBlend, tSec, nomiAlpha);
            }
            if (yawnFactor > 0.15f) {
                drawYawnPatHand(canvas, mouthCx + 24f, mouthCy + 16f, yawnFactor, tSec, nomiAlpha);
            }

            canvas.restore();
        }

        // ===== MUTUALLY EXCLUSIVE BOTTOM OVERLAY SLOT (round- & chin-safe geometry) =====

        // 4. Priority 1: Long-press Return Progress Ring + Label
        float longPressProgress = computeLongPressProgress(pointerDown, longPressTriggered, pointerDownMs, now);
        boolean longPressActive = longPressProgress >= 0f;
        if (longPressActive) {
            arcPaint.setStrokeWidth(overlayStrokePx);
            arcPaint.setAlpha(215);
            float pad = ringPadPx;
            tempRect.set(pad, pad, w - pad, h - pad);
            canvas.drawArc(tempRect, -90f, 360f * longPressProgress, false, arcPaint);

            float lpSize = Math.min(hintTextSizePx, h * 0.08f);
            float lpY = computeBottomTextBaselineY(
                    w, h, roundScreen, chinInsetPx, squareBottomMarginPx, lpSize);
            int labelAlpha = Math.round(Math.min(1f, longPressProgress * 3.0f) * 225f);
            textPaint.setAlpha(labelAlpha);
            textPaint.setTextSize(lpSize);
            canvas.drawText(WatchStrings.longPressExit(), w * 0.5f, lpY, textPaint);
        }

        // 5. Priority 2: Transient HUD (Crown Volume/Gain with bar/arc, OR centered mute status banner pill)
        boolean hudOverlayActive = false;
        if (now < hudExpireTime) {
            float hudVis = computeFadeVisibility(now, hudStartTime, hudExpireTime, 140f, 360f);
            int hudAlpha = Math.round(hudVis * 235f);

            if (hudShowBar) {
                hudOverlayActive = true;
                arcPaint.setStrokeWidth(overlayStrokePx);
                if (roundScreen) {
                    float arcR = computeRoundHudArcRadius(w, h, roundHudArcInsetPx, overlayStrokePx);
                    if (arcR > 0f) {
                        float cx = w * 0.5f;
                        float cy = h * 0.5f;
                        tempRect.set(cx - arcR, cy - arcR, cx + arcR, cy + arcR);
                        arcPaint.setAlpha(Math.round(hudAlpha * 0.20f));
                        canvas.drawArc(tempRect, -40f, 80f, false, arcPaint);

                        arcPaint.setAlpha(hudAlpha);
                        canvas.drawArc(tempRect, 40f, -80f * hudProgress, false, arcPaint);
                    }
                } else {
                    float barX = w - squareHudBarInsetPx;
                    float barTop = h * 0.26f;
                    float barBottom = h * 0.74f;
                    arcPaint.setAlpha(Math.round(hudAlpha * 0.20f));
                    canvas.drawLine(barX, barTop, barX, barBottom, arcPaint);

                    float fillTop = barBottom - (barBottom - barTop) * hudProgress;
                    arcPaint.setAlpha(hudAlpha);
                    canvas.drawLine(barX, barBottom, barX, fillTop, arcPaint);
                }

                if (!longPressActive) {
                    float hudSize = Math.min(hudTextSizePx, h * 0.085f);
                    float hudY = computeBottomTextBaselineY(
                            w, h, roundScreen, chinInsetPx, squareBottomMarginPx, hudSize);
                    textPaint.setAlpha(hudAlpha);
                    textPaint.setTextSize(hudSize);
                    canvas.drawText(hudLabel, w * 0.5f, hudY, textPaint);
                }
            } else if (!hudLabel.isEmpty() && !longPressActive) {
                hudOverlayActive = true;
                float bannerTextSize = Math.min(hintTextSizePx, h * 0.075f);
                float pillH = Math.max(32f, bannerTextSize * 2.1f);
                float safeBottomY = computeBottomTextBaselineY(
                        w, h, roundScreen, chinInsetPx, squareBottomMarginPx, bannerTextSize);
                float pillCx = w * 0.5f;
                float pillCy = Math.max(h * 0.72f, safeBottomY - pillH * 0.32f);
                float chordAvailW = computeSafeLineWidthPx(
                        w, h, roundScreen, pillCy - pillH * 0.5f, pillCy + pillH * 0.5f, 0f, textEdgeMarginPx);
                float maxPillW = Math.min(w * 0.76f, chordAvailW);
                float pillHorizPad = pillH * 0.45f;
                float maxInnerTextW = Math.max(0f, maxPillW - pillHorizPad * 2f);
                FittedText fittedBanner = fitSingleLineText(
                        textPaint,
                        hudLabel,
                        bannerTextSize,
                        Math.min(bannerTextSize, minOverlayTextSizePx),
                        maxInnerTextW,
                        tempFontMetrics,
                        metricsVersion,
                        cachedBannerText);
                float pillW = Math.min(maxPillW, Math.max(pillH * 2.5f, fittedBanner.fittedWidthPx + pillHorizPad * 2f));
                tempRect.set(pillCx - pillW * 0.5f, pillCy - pillH * 0.5f,
                        pillCx + pillW * 0.5f, pillCy + pillH * 0.5f);

                bannerFillPaint.setAlpha(Math.round(hudVis * 228f));
                canvas.drawRoundRect(tempRect, pillH * 0.5f, pillH * 0.5f, bannerFillPaint);

                bannerStrokePaint.setAlpha(Math.round(hudVis * 185f));
                canvas.drawRoundRect(tempRect, pillH * 0.5f, pillH * 0.5f, bannerStrokePaint);

                textPaint.setTextSize(fittedBanner.fittedSizePx);
                float textBaseline = pillCy + fittedBanner.baselineCenterOffsetPx;
                textPaint.setAlpha(hudAlpha);
                canvas.drawText(fittedBanner.fittedText, pillCx, textBaseline, textPaint);
            }
        }

        // 6. Priority 3 & 4: Contextual Gesture Hint OR Waiting + Local IPv4 Hint (strictly mutually exclusive)
        if (!longPressActive && !hudOverlayActive) {
            if (now < gestureHintExpireTime) {
                float hintVis = computeFadeVisibility(now, gestureHintStartTime, gestureHintExpireTime, 220f, 450f);
                String hintText = getGestureHintText(mode, wifiDuplexActive);
                float gSize = Math.min(gestureHintTextSizePx, h * 0.068f);
                float maxHintWidth = roundScreen ? (w * 0.72f) : (w * 0.90f);
                FittedText fittedHint = fitScaledSingleLineText(
                        textPaint, hintText, gSize, maxHintWidth, null, metricsVersion, cachedGestureHintText);
                float fittedHintSize = fittedHint.fittedSizePx;
                textPaint.setTextSize(fittedHintSize);
                float gY = computeBottomTextBaselineY(
                        w, h, roundScreen, chinInsetPx, squareBottomMarginPx, fittedHintSize);
                textPaint.setAlpha(Math.round(hintVis * 175f));
                canvas.drawText(fittedHint.fittedText, w * 0.5f, gY, textPaint);
            } else if (echoBlend > 0.05f && connectBlend > 0.05f && muteBlend < 0.5f) {
                float echoVis = echoBlend * connectBlend * (1f - muteBlend);
                String echoText = getEchoSuppressedLabel();
                float badgeTextSize = Math.min(gestureHintTextSizePx, h * 0.068f);
                float maxTextWidth = roundScreen ? (w * 0.64f) : (w * 0.78f);
                FittedText fittedEcho = fitScaledSingleLineText(
                        echoTextPaint, echoText, badgeTextSize, maxTextWidth,
                        tempFontMetrics, metricsVersion, cachedEchoText);
                float fittedEchoSize = fittedEcho.fittedSizePx;
                float textW = fittedEcho.fittedWidthPx;
                float pillH = Math.max(26f, fittedEchoSize * 1.95f);
                float pillW = Math.min(w * 0.76f, Math.max(pillH * 2.2f, textW + pillH * 0.9f));
                float safeBottomY = computeBottomTextBaselineY(
                        w, h, roundScreen, chinInsetPx, squareBottomMarginPx, fittedEchoSize);
                float pillCx = w * 0.5f;
                float pillCy = Math.max(h * 0.73f, safeBottomY - pillH * 0.30f);
                tempRect.set(pillCx - pillW * 0.5f, pillCy - pillH * 0.5f,
                        pillCx + pillW * 0.5f, pillCy + pillH * 0.5f);

                echoPillFillPaint.setAlpha(Math.round(echoVis * 215f));
                canvas.drawRoundRect(tempRect, pillH * 0.5f, pillH * 0.5f, echoPillFillPaint);

                echoPillStrokePaint.setAlpha(Math.round(echoVis * 195f));
                canvas.drawRoundRect(tempRect, pillH * 0.5f, pillH * 0.5f, echoPillStrokePaint);

                echoTextPaint.setTextSize(fittedEchoSize);
                float textBaseline = pillCy + fittedEcho.baselineCenterOffsetPx;
                echoTextPaint.setAlpha(Math.round(echoVis * 235f));
                canvas.drawText(fittedEcho.fittedText, pillCx, textBaseline, echoTextPaint);
            } else if (isEffectiveWifiDuplexDowngraded(mode, connected, wifiDuplexActive) && connectBlend > 0.05f) {
                float downgradeVis = connectBlend;
                String badgeText = getWifiDuplexDowngradedBadgeLabel();
                float badgeTextSize = Math.min(gestureHintTextSizePx, h * 0.068f);
                float maxPillW = computeBottomPillMaxWidthPx(
                        w, h, roundScreen, chinInsetPx, squareBottomMarginPx, textEdgeMarginPx, badgeTextSize);
                float maxTextWidth = computeBottomPillMaxTextWidthPx(
                        w, h, roundScreen, chinInsetPx, squareBottomMarginPx, textEdgeMarginPx, badgeTextSize);
                FittedText fittedBadge = fitScaledSingleLineText(
                        echoTextPaint, badgeText, badgeTextSize, maxTextWidth,
                        tempFontMetrics, metricsVersion, cachedDowngradeText);
                float fittedBadgeSize = fittedBadge.fittedSizePx;
                float textW = fittedBadge.fittedWidthPx;
                float pillH = Math.max(26f, fittedBadgeSize * 1.95f);
                float pillW = Math.min(maxPillW, Math.max(Math.min(maxPillW, pillH * 2.2f), textW + pillH * 0.9f));
                float safeBottomY = computeBottomTextBaselineY(
                        w, h, roundScreen, chinInsetPx, squareBottomMarginPx, fittedBadgeSize);
                float pillCx = w * 0.5f;
                float pillCy = Math.max(h * 0.73f, safeBottomY - pillH * 0.30f);
                tempRect.set(pillCx - pillW * 0.5f, pillCy - pillH * 0.5f,
                        pillCx + pillW * 0.5f, pillCy + pillH * 0.5f);

                echoPillFillPaint.setAlpha(Math.round(downgradeVis * 200f));
                canvas.drawRoundRect(tempRect, pillH * 0.5f, pillH * 0.5f, echoPillFillPaint);

                echoPillStrokePaint.setAlpha(Math.round(downgradeVis * 180f));
                canvas.drawRoundRect(tempRect, pillH * 0.5f, pillH * 0.5f, echoPillStrokePaint);

                echoTextPaint.setTextSize(fittedBadgeSize);
                float textBaseline = pillCy + fittedBadge.baselineCenterOffsetPx;
                echoTextPaint.setAlpha(Math.round(downgradeVis * 225f));
                canvas.drawText(fittedBadge.fittedText, pillCx, textBaseline, echoTextPaint);
            } else if (connectBlend < 0.98f) {
                if (Float.isNaN(breatheWave)) {
                    breatheWave = (float) Math.sin(tSec * 1.75);
                }
                float hintAlpha = (1f - connectBlend) * (0.55f + 0.25f * breatheWave);
                float hintX = w * 0.5f + driftX * 0.3f;
                Mode currentMode = mode;
                String waitingText = (currentMode != null) ? currentMode.getWaitingLabel() : Mode.NONE.getWaitingLabel();
                String ip = localIp;
                boolean showWifiIp = (currentMode == Mode.WIFI || currentMode == Mode.WIFI_MIC)
                        && ip != null && !ip.isEmpty();
                float driftReserve = Math.max(MAX_WAITING_DRIFT_OFFSET_PX, Math.abs(driftX * 0.3f));
                if (showWifiIp) {
                    float ipSize = Math.min(ipTextSizePx, h * 0.066f);
                    float line1Size = Math.min(hintTextSizePx, h * 0.070f);
                    float bottomY = computeBottomTextBaselineY(
                            w, h, roundScreen, chinInsetPx, squareBottomMarginPx, ipSize);
                    float topY = bottomY - ipSize * 1.28f;
                    float availTopW = computeSafeLineWidthPx(
                            w, h, roundScreen, topY - line1Size * 0.85f, topY + line1Size * 0.25f,
                            driftReserve, textEdgeMarginPx);
                    FittedText fittedWait = fitSingleLineText(
                            textPaint, waitingText, line1Size,
                            Math.min(line1Size, minOverlayTextSizePx), availTopW,
                            null, metricsVersion, cachedWaitingText);
                    textPaint.setAlpha(Math.round(baseAlpha * hintAlpha));
                    textPaint.setTextSize(fittedWait.fittedSizePx);
                    canvas.drawText(fittedWait.fittedText, hintX, topY, textPaint);

                    float availIpW = computeSafeLineWidthPx(
                            w, h, roundScreen, bottomY - ipSize * 0.85f, bottomY + ipSize * 0.25f,
                            driftReserve, textEdgeMarginPx);
                    FittedText fittedIp = fitSingleLineText(
                            textPaint, ip, ipSize,
                            Math.min(ipSize, minOverlayTextSizePx), availIpW,
                            null, metricsVersion, cachedIpText);
                    textPaint.setAlpha(Math.round(baseAlpha * hintAlpha * 0.92f));
                    textPaint.setTextSize(fittedIp.fittedSizePx);
                    canvas.drawText(fittedIp.fittedText, hintX, bottomY, textPaint);
                } else {
                    float hintSize = Math.min(hintTextSizePx, h * 0.08f);
                    float hintY = computeBottomTextBaselineY(
                            w, h, roundScreen, chinInsetPx, squareBottomMarginPx, hintSize);
                    float availWaitW = computeSafeLineWidthPx(
                            w, h, roundScreen, hintY - hintSize * 0.85f, hintY + hintSize * 0.25f,
                            driftReserve, textEdgeMarginPx);
                    FittedText fittedWait = fitSingleLineText(
                            textPaint, waitingText, hintSize,
                            Math.min(hintSize, minOverlayTextSizePx), availWaitW,
                            null, metricsVersion, cachedWaitingText);
                    textPaint.setAlpha(Math.round(baseAlpha * hintAlpha));
                    textPaint.setTextSize(fittedWait.fittedSizePx);
                    canvas.drawText(fittedWait.fittedText, hintX, hintY, textPaint);
                }
            }
        }
    }

    // ==================== MINIMALIST MONOCHROME NOMI HANDS ====================

    /**
     * Draws a clean, iconic NIO NOMI rounded-mitten monochrome hand silhouette (black fill + luminous outline)
     * so it cleanly overlaps the face without visual clutter.
     */
    private void drawNomiMittenHand(Canvas canvas, float scale, float alpha01, int baseAlpha, boolean mirrorX) {
        canvas.save();
        canvas.scale(mirrorX ? -scale : scale, scale);

        tempPath.reset();
        // Compact, plump NIO NOMI mitten palm + gentle thumb curve
        tempPath.moveTo(-12f, 16f);
        tempPath.cubicTo(-16f, 6f, -16f, -12f, -6f, -18f);
        tempPath.cubicTo(2f, -22f, 12f, -16f, 13f, -4f);
        // Little thumb bump on the side
        tempPath.cubicTo(21f, -6f, 23f, 5f, 14f, 10f);
        tempPath.cubicTo(11f, 17f, -4f, 20f, -12f, 16f);
        tempPath.close();

        int a = Math.round(baseAlpha * alpha01);
        // Soft ambient glow
        haloGlowPaint.setStrokeWidth(9f);
        haloGlowPaint.setAlpha(Math.round(a * 0.16f));
        canvas.drawPath(tempPath, haloGlowPaint);

        // Clean black interior occludes lines cleanly; luminous monochrome contour
        handFillPaint.setAlpha(Math.round(255 * alpha01));
        canvas.drawPath(tempPath, handFillPaint);

        handStrokePaint.setStrokeWidth(3.8f);
        handStrokePaint.setAlpha(a);
        canvas.drawPath(tempPath, handStrokePaint);

        canvas.restore();
    }

    private void drawWaveHelloHand(Canvas canvas, int w, int h, float blend, double tSec, int baseAlpha) {
        float slide = (1f - blend) * 36f;
        float waveAng = (float) Math.sin(tSec * 14.0) * 19f;
        float hx = w * 0.295f;
        float hy = h * 0.085f + slide;

        canvas.save();
        canvas.translate(hx, hy);
        canvas.rotate(14f + waveAng);
        drawNomiMittenHand(canvas, 1.08f, blend * 0.96f, baseAlpha, true);

        // Two subtle motion ticks near waving hand
        arcPaint.setStrokeWidth(2.6f);
        arcPaint.setAlpha(Math.round(baseAlpha * blend * 0.55f));
        tempRect.set(-28f, -34f, 28f, 22f);
        canvas.drawArc(tempRect, -70f, 36f, false, arcPaint);
        canvas.restore();
    }

    private void drawMuteShushHand(Canvas canvas, float cx, float cy, float blend, int baseAlpha) {
        float slide = (1f - blend) * 26f;
        float x = cx;
        float y = cy + slide;
        int a = Math.round(baseAlpha * 0.85f * blend);

        canvas.save();
        canvas.translate(x, y);

        // Minimalist vertical shush finger capsule + tiny tucked palm base
        tempRect.set(-5.5f, -20f, 5.5f, 8f);
        handFillPaint.setAlpha(Math.round(255 * blend));
        canvas.drawRoundRect(tempRect, 5.5f, 5.5f, handFillPaint);
        handStrokePaint.setStrokeWidth(3.4f);
        handStrokePaint.setAlpha(a);
        canvas.drawRoundRect(tempRect, 5.5f, 5.5f, handStrokePaint);

        // Soft curved palm base below finger
        tempRect.set(-13f, 2f, 13f, 20f);
        canvas.drawRoundRect(tempRect, 9f, 9f, handFillPaint);
        canvas.drawRoundRect(tempRect, 9f, 9f, handStrokePaint);

        canvas.restore();
    }

    private void drawThinkingChinHand(Canvas canvas, int w, int h, float blend, double tSec, int baseAlpha) {
        float slide = (1f - blend) * 24f;
        float hx = -w * 0.14f;
        float hy = h * 0.165f + slide + (float) Math.sin(tSec * 2.0) * 2.0f;

        canvas.save();
        canvas.translate(hx, hy);
        canvas.rotate(34f);
        drawNomiMittenHand(canvas, 0.90f, blend * 0.72f, baseAlpha, false);
        canvas.restore();
    }

    private void drawYawnPatHand(Canvas canvas, float cx, float cy, float blend, double tSec, int baseAlpha) {
        float pat = (float) Math.sin(tSec * 8.0) * 4.5f;
        canvas.save();
        canvas.translate(cx, cy + (1f - blend) * 24f + pat);
        canvas.rotate(-28f + pat * 1.5f);
        drawNomiMittenHand(canvas, 0.88f, blend * 0.82f, baseAlpha, true);
        canvas.restore();
    }

    // ==================== 368x448 ROUNDED-SQUARE HALO (LUT ZERO-TRIG), EYES & RIBBON ====================

    private void ensureCachedStaticSquircle(float halfW, float halfH) {
        if (Math.abs(cachedSquircleW - halfW) > 0.5f || Math.abs(cachedSquircleH - halfH) > 0.5f) {
            cachedSquircleW = halfW;
            cachedSquircleH = halfH;
            squircleUnitPath.reset();
            for (int i = 0; i <= HALO_STEPS; i++) {
                float px = SQUIRCLE_UX[i] * halfW;
                float py = SQUIRCLE_UY[i] * halfH;
                if (i == 0) squircleUnitPath.moveTo(px, py);
                else squircleUnitPath.lineTo(px, py);
            }
            squircleUnitPath.close();
        }
    }

    /**
     * Builds animated wave-modulated squircle using precomputed LUT + angle-addition identities:
     * 0 calls to Math.pow/sin/cos inside the 81-vertex loop (~23x faster on Cortex-A7).
     */
    private void buildAnimatedSquirclePath(Path out, float cx, float cy, float halfW, float halfH, float waveAmp, float phase) {
        final float cosP1 = (float) Math.cos(phase);
        final float sinP1 = (float) Math.sin(phase);
        final float p2 = -phase * 1.35f;
        final float cosP2 = (float) Math.cos(p2);
        final float sinP2 = (float) Math.sin(p2);
        final float p3 = phase * 0.7f;
        final float cosP3 = (float) Math.cos(p3);
        final float sinP3 = (float) Math.sin(p3);

        out.reset();
        for (int i = 0; i <= HALO_STEPS; i++) {
            float s2 = HARM_SIN2[i] * cosP1 + HARM_COS2[i] * sinP1;
            float s3 = HARM_SIN3[i] * cosP2 + HARM_COS3[i] * sinP2;
            float c5 = HARM_COS5[i] * cosP3 - HARM_SIN5[i] * sinP3;
            float radialMod = (0.55f * s2 + 0.30f * s3 + 0.15f * c5) * waveAmp;
            float px = cx + SQUIRCLE_UX[i] * (halfW + radialMod);
            float py = cy + SQUIRCLE_UY[i] * (halfH + radialMod);
            if (i == 0) out.moveTo(px, py);
            else out.lineTo(px, py);
        }
        out.close();
    }

    private void drawNomiHalo(Canvas canvas, float cx, float cy, float halfW, float halfH, double tSec, float breathe, int baseAlpha) {
        // A. Subtle connecting comet while waiting for connection
        if (connectBlend < 0.99f) {
            float disAlpha = 1f - connectBlend;
            if (cometShader == null) {
                cometShader = new SweepGradient(
                        0f, 0f,
                        new int[]{
                                Color.argb(0, FG_R, FG_G, FG_B),
                                Color.argb(0, FG_R, FG_G, FG_B),
                                Color.argb(95, FG_R, FG_G, FG_B),
                                Color.argb(235, FG_R, FG_G, FG_B),
                                Color.argb(0, FG_R, FG_G, FG_B)
                        },
                        new float[]{0.0f, 0.55f, 0.82f, 0.97f, 1.0f}
                );
            }
            float rotDeg = (float) ((tSec * 105.0) % 360.0);
            sweepMatrix.reset();
            sweepMatrix.setRotate(rotDeg, 0f, 0f);
            cometShader.setLocalMatrix(sweepMatrix);

            ensureCachedStaticSquircle(halfW, halfH);
            canvas.save();
            canvas.translate(cx, cy);
            haloPaint.setShader(cometShader);
            haloPaint.setStrokeWidth(3.4f);
            haloPaint.setAlpha(Math.round(baseAlpha * 0.88f * disAlpha));
            canvas.drawPath(squircleUnitPath, haloPaint);
            haloPaint.setShader(null);
            canvas.restore();
        }

        // B. Ultra-fine restrained original NOMI wave halo: invisible when quiet, softly fades in when sound > noise floor
        if (audioBlend > 0.01f && echoBlend < 0.99f && connectBlend > 0.05f) {
            float vis = audioBlend * (1f - echoBlend) * connectBlend;
            float waveAmp = (1.8f + smoothLevel * 4.2f) * audioBlend; // Restrained +/-2..6px ripple
            float expand = breathe * 1.4f + smoothLevel * 2.5f;

            buildAnimatedSquirclePath(wavePath, cx, cy, halfW + expand, halfH + expand, waveAmp, haloPhase);

            // Soft subtle outer bloom
            haloGlowPaint.setStrokeWidth(7.5f);
            haloGlowPaint.setAlpha(Math.round(baseAlpha * 0.14f * vis));
            canvas.drawPath(wavePath, haloGlowPaint);

            // Crisp ultra-fine monochrome contour (~2.5px)
            haloPaint.setStrokeWidth(2.5f);
            haloPaint.setAlpha(Math.round(baseAlpha * (0.48f + 0.30f * smoothLevel) * vis));
            canvas.drawPath(wavePath, haloPaint);
        }

        // C. Distinct warm-amber echo-guard halo during Wi-Fi duplex speaker playback (never disguised as mic pickup)
        if (echoBlend > 0.01f && connectBlend > 0.05f && muteBlend < 0.95f) {
            float vis = echoBlend * connectBlend * (1f - muteBlend);
            float waveAmp = (0.9f + smoothLevel * 2.0f) * echoBlend;
            float expand = breathe * 0.8f + smoothLevel * 1.2f;

            buildAnimatedSquirclePath(wavePath, cx, cy, halfW + expand, halfH + expand, waveAmp, haloPhase * 0.65f);

            echoHaloGlowPaint.setStrokeWidth(6.0f);
            echoHaloGlowPaint.setAlpha(Math.round(baseAlpha * 0.14f * vis));
            canvas.drawPath(wavePath, echoHaloGlowPaint);

            echoHaloPaint.setStrokeWidth(2.2f);
            echoHaloPaint.setAlpha(Math.round(baseAlpha * (0.42f + 0.22f * smoothLevel) * vis));
            canvas.drawPath(wavePath, echoHaloPaint);
        }
    }

    private Bitmap getOrCreateEyeGlowSprite() {
        if (eyeGlowSprite == null) {
            int sz = 128;
            Bitmap bmp = Bitmap.createBitmap(sz, sz, Bitmap.Config.ARGB_8888);
            Canvas c = new Canvas(bmp);
            Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            p.setShader(new RadialGradient(
                    sz * 0.5f, sz * 0.5f, sz * 0.5f,
                    new int[]{
                            Color.argb(60, FG_R, FG_G, FG_B),
                            Color.argb(16, FG_R, FG_G, FG_B),
                            Color.argb(0, FG_R, FG_G, FG_B)
                    },
                    new float[]{0.30f, 0.70f, 1.0f},
                    Shader.TileMode.CLAMP
            ));
            c.drawCircle(sz * 0.5f, sz * 0.5f, sz * 0.5f, p);
            eyeGlowSprite = bmp;
        }
        return eyeGlowSprite;
    }

    private void drawNomiEye(Canvas canvas, float cx, float cy, float w, float h, int baseAlpha, float crescentBlend) {
        float closed = Math.max(blinkClose, Math.max(muteBlend, sleepBlend));

        // 1. Warm Curved Crescent Eye (Happy / Wave / Wink / Strong Beat Groove)
        if (crescentBlend > 0.45f && closed < 0.5f) {
            float sFactor = (crescentBlend - 0.45f) / 0.55f;
            float archW = w * 1.12f;
            float archH = h * (0.30f + Math.min(0.14f, smoothLevel * 0.25f)) * sFactor;
            float strokeW = Math.max(8f, w * 0.25f);

            tempPath.reset();
            tempPath.moveTo(cx - archW * 0.5f, cy + archH * 0.45f);
            tempPath.quadTo(cx, cy - archH * 1.15f, cx + archW * 0.5f, cy + archH * 0.45f);

            haloGlowPaint.setStrokeWidth(strokeW + 10f);
            haloGlowPaint.setAlpha(Math.round(baseAlpha * 0.14f * sFactor));
            canvas.drawPath(tempPath, haloGlowPaint);

            arcPaint.setStrokeWidth(strokeW);
            arcPaint.setAlpha(baseAlpha);
            canvas.drawPath(tempPath, arcPaint);
            return;
        }

        // 2. Graceful Closed Resting Arc (Blink / Sleep / Mute)
        if (closed > 0.72f) {
            float arcW = w * 1.15f;
            float depth = (muteBlend > sleepBlend) ? 5f : 15f;
            float strokeW = Math.max(6.5f, w * 0.19f);

            tempPath.reset();
            tempPath.moveTo(cx - arcW * 0.5f, cy + 4f);
            tempPath.quadTo(cx, cy + 4f + depth, cx + arcW * 0.5f, cy + 4f);

            haloGlowPaint.setStrokeWidth(strokeW + 8f);
            haloGlowPaint.setAlpha(Math.round(baseAlpha * 0.12f));
            canvas.drawPath(tempPath, haloGlowPaint);

            arcPaint.setStrokeWidth(strokeW);
            arcPaint.setAlpha(baseAlpha);
            canvas.drawPath(tempPath, arcPaint);
            return;
        }

        // 3. Organic Superellipse NIO NOMI Eye with Pre-Baked Silky Monochrome Glow Sprite
        float effH = Math.max(8f, h * (1f - closed * 0.88f) * (1f - crescentBlend * 0.22f));
        float effW = w * (1f + closed * 0.18f);
        float rx = effW * 0.5f;
        float ry = effH * 0.5f;
        float bottomLift = crescentBlend * ry * 0.48f;

        // Draw pre-baked silky radial bloom sprite (subtle lift during sound, 0 allocations)
        float glowBoost = 1.0f + audioBlend * (0.06f + smoothLevel * 0.08f);
        float glowRx = rx * 1.85f * glowBoost;
        float glowRy = ry * 1.80f * glowBoost;
        spritePaint.setAlpha(Math.min(255, Math.round(baseAlpha * (0.90f + 0.10f * audioBlend))));
        tempRect.set(cx - glowRx, cy - glowRy, cx + glowRx, cy + glowRy - bottomLift * 0.4f);
        canvas.drawBitmap(getOrCreateEyeGlowSprite(), null, tempRect, spritePaint);

        // Crisp luminous core
        buildOrganicEyePath(tempPath, cx, cy, rx, ry, bottomLift);
        eyeCorePaint.setAlpha(baseAlpha);
        canvas.drawPath(tempPath, eyeCorePaint);
    }

    private void buildOrganicEyePath(Path p, float cx, float cy, float rx, float ry, float bottomLift) {
        float kx = rx * 0.62f;
        float ky = ry * 0.62f;
        float topY = cy - ry;
        float botY = cy + ry - bottomLift;

        p.reset();
        p.moveTo(cx, topY);
        p.cubicTo(cx + kx, topY, cx + rx, cy - ky, cx + rx, cy);
        p.cubicTo(cx + rx, cy + ky * 0.85f, cx + kx, botY, cx, botY);
        p.cubicTo(cx - kx, botY, cx - rx, cy + ky * 0.85f, cx - rx, cy);
        p.cubicTo(cx - rx, cy - ky, cx - kx, topY, cx, topY);
        p.close();
    }

    private static float approach(float cur, float target, float dt, float speed) {
        return cur + (target - cur) * Math.min(1f, dt * speed);
    }
}
