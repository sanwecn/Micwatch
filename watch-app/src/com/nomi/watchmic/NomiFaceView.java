package com.nomi.watchmic;

import android.content.Context;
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
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;

/**
 * NIO NOMI Mate 2.0/3.0 inspired monochrome animation & gesture engine for 368x448 AMOLED.
 * Rendered on a dedicated SurfaceView + single-owner RenderThread (immune to ViewRootImpl
 * BufferQueue leaks and Adreno 304 EGL 12301 halts).
 */
public class NomiFaceView extends SurfaceView implements SurfaceHolder.Callback {

    public interface GestureListener {
        void onDoubleTapMute();
        void onLongPressBackToModes();
        void onIdleSleepChanged(boolean sleeping);
        void onSurfaceWedged();
    }

    // Idle micro-expression catalog
    private static final int EXPR_NONE = 0;
    private static final int EXPR_HAPPY = 1;
    private static final int EXPR_WINK = 2;
    private static final int EXPR_CURIOUS = 3;
    private static final int EXPR_YAWN = 4;

    // Strict monochrome NIO NOMI palette (pure black AMOLED + restrained ice-white glow)
    private static final int FG_R = 234;
    private static final int FG_G = 244;
    private static final int FG_B = 255;
    private static final int COLOR_FG = Color.rgb(FG_R, FG_G, FG_B);

    private static final long DOUBLE_TAP_WINDOW_MS = 340L;
    private static final long LONG_PRESS_DURATION_MS = 720L;
    private static final long IDLE_SLEEP_DELAY_MS = 45000L;
    private static final long HUD_DURATION_MS = 1600L;
    private static final long WAVE_HELLO_DURATION_MS = 2300L;

    // Precomputed LUTs (0 calls to Math.pow / Math.exp / per-vertex sin/cos in hot render loop!)
    private static final int HALO_STEPS = 80;
    private static final float[] SQUIRCLE_UX = new float[HALO_STEPS + 1];
    private static final float[] SQUIRCLE_UY = new float[HALO_STEPS + 1];
    private static final float[] CIRCLE_UX = new float[HALO_STEPS + 1];
    private static final float[] CIRCLE_UY = new float[HALO_STEPS + 1];
    private static final float[] HARM_SIN2 = new float[HALO_STEPS + 1];
    private static final float[] HARM_COS2 = new float[HALO_STEPS + 1];
    private static final float[] HARM_SIN3 = new float[HALO_STEPS + 1];
    private static final float[] HARM_COS3 = new float[HALO_STEPS + 1];
    private static final float[] HARM_SIN4 = new float[HALO_STEPS + 1];
    private static final float[] HARM_COS4 = new float[HALO_STEPS + 1];
    private static final float[] HARM_SIN5 = new float[HALO_STEPS + 1];
    private static final float[] HARM_COS5 = new float[HALO_STEPS + 1];

    private static final int RIBBON_SEGS = 36;
    private static final float[] RIBBON_U = new float[RIBBON_SEGS + 1];
    private static final float[] RIBBON_ENV1 = new float[RIBBON_SEGS + 1];
    private static final float[] RIBBON_ENV2 = new float[RIBBON_SEGS + 1];
    private static final float[] RIBBON_S45 = new float[RIBBON_SEGS + 1];
    private static final float[] RIBBON_C45 = new float[RIBBON_SEGS + 1];
    private static final float[] RIBBON_S80 = new float[RIBBON_SEGS + 1];
    private static final float[] RIBBON_C80 = new float[RIBBON_SEGS + 1];
    private static final float[] RIBBON_S52 = new float[RIBBON_SEGS + 1];
    private static final float[] RIBBON_C52 = new float[RIBBON_SEGS + 1];

    static {
        final double exp = 2.0 / 4.2;
        for (int i = 0; i <= HALO_STEPS; i++) {
            double theta = i * (2.0 * Math.PI / HALO_STEPS);
            double ct = Math.cos(theta);
            double st = Math.sin(theta);
            SQUIRCLE_UX[i] = (float) (Math.signum(ct) * Math.pow(Math.abs(ct), exp));
            SQUIRCLE_UY[i] = (float) (Math.signum(st) * Math.pow(Math.abs(st), exp));
            CIRCLE_UX[i] = (float) ct;
            CIRCLE_UY[i] = (float) st;
            HARM_SIN2[i] = (float) Math.sin(2.0 * theta);
            HARM_COS2[i] = (float) Math.cos(2.0 * theta);
            HARM_SIN3[i] = (float) Math.sin(3.0 * theta);
            HARM_COS3[i] = (float) Math.cos(3.0 * theta);
            HARM_SIN4[i] = (float) Math.sin(4.0 * theta);
            HARM_COS4[i] = (float) Math.cos(4.0 * theta);
            HARM_SIN5[i] = (float) Math.sin(5.0 * theta);
            HARM_COS5[i] = (float) Math.cos(5.0 * theta);
        }
        for (int i = 0; i <= RIBBON_SEGS; i++) {
            float u = (i / (float) RIBBON_SEGS) * 2f - 1f;
            RIBBON_U[i] = u;
            RIBBON_ENV1[i] = (float) Math.exp(-3.0 * u * u);
            RIBBON_ENV2[i] = (float) Math.exp(-3.2 * u * u) * 0.62f;
            RIBBON_S45[i] = (float) Math.sin(u * 4.5);
            RIBBON_C45[i] = (float) Math.cos(u * 4.5);
            RIBBON_S80[i] = (float) Math.sin(u * 8.0);
            RIBBON_C80[i] = (float) Math.cos(u * 8.0);
            RIBBON_S52[i] = (float) Math.sin(u * 5.2 + 0.9);
            RIBBON_C52[i] = (float) Math.cos(u * 5.2 + 0.9);
        }
    }

    // Paints
    private final Paint eyeCorePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint eyeGlowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint haloPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint haloGlowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint ribbonPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint arcPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint handFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint handStrokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint orbFillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);

    private final Path tempPath = new Path();
    private final Path wavePath = new Path();
    private final Path squircleUnitPath = new Path();
    private float cachedSquircleW = -1f, cachedSquircleH = -1f;
    private final RectF tempRect = new RectF();
    private final Matrix sweepMatrix = new Matrix();
    private SweepGradient cometShader;
    private float cometCx = -1f, cometCy = -1f;
    private Bitmap eyeGlowSprite;
    private Bitmap orbAuraSprite;
    private Bitmap orbCoreSprite;
    private final Paint spritePaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);

    private final Object surfaceLock = new Object();
    private volatile boolean surfaceReady = false;
    private volatile boolean running = false;
    private Thread renderThread;
    private GestureListener gestureListener;

    // External state
    private volatile Mode mode = Mode.USB;
    private volatile boolean connected = false;
    private volatile boolean muted = false;
    private volatile float targetLevel = 0f;
    private volatile float targetBand0 = 0f;
    private volatile float targetBand1 = 0f;
    private volatile float targetBand2 = 0f;
    private volatile float targetBand3 = 0f;

    // Transient HUD (crown volume / gain)
    private volatile String hudLabel = "";
    private volatile float hudProgress = 0f;
    private volatile long hudExpireTime = 0L;

    // Timing
    private long startTimeMs = SystemClock.uptimeMillis();
    private volatile long lastActivityMs = SystemClock.uptimeMillis();
    private long lastFrameMs = SystemClock.uptimeMillis();

    // Full-screen AI liquid audio orb physics (zero white border, edge-to-edge screen presence)
    private static final long AUDIO_HOLD_MS = 780L;
    private float smoothLevel = 0f;
    private float smoothBass = 0f;
    private float smoothLowMid = 0f;
    private float smoothHighMid = 0f;
    private float smoothTreble = 0f;
    private float audioBlend = 0f;
    private long lastAudioSignalMs = 0L;
    private float vizPhase = 0f;

    private float muteBlend = 0f;
    private float sleepBlend = 0f;
    private float connectBlend = 0f;
    private boolean reportedSleeping = false;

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

    // Continuous fluid wave phases
    private float haloPhase = 0f;
    private float ribbonPhase = 0f;

    // Touch anti-accidental-touch state (volatile for safe UI->RenderThread reads)
    private long lastTapUpMs = 0L;
    private float lastTapX = 0f;
    private float lastTapY = 0f;
    private volatile boolean pointerDown = false;
    private volatile long pointerDownMs = 0L;
    private float pointerDownX = 0f;
    private float pointerDownY = 0f;
    private volatile boolean longPressTriggered = false;

    public NomiFaceView(Context context) {
        super(context);
        getHolder().setFormat(PixelFormat.RGBA_8888);
        getHolder().addCallback(this);
        setFocusable(true);

        eyeCorePaint.setStyle(Paint.Style.FILL);
        eyeCorePaint.setColor(COLOR_FG);

        eyeGlowPaint.setStyle(Paint.Style.FILL);
        eyeGlowPaint.setColor(COLOR_FG);

        haloPaint.setStyle(Paint.Style.STROKE);
        haloPaint.setColor(COLOR_FG);
        haloPaint.setStrokeCap(Paint.Cap.ROUND);
        haloPaint.setStrokeJoin(Paint.Join.ROUND);

        haloGlowPaint.setStyle(Paint.Style.STROKE);
        haloGlowPaint.setColor(COLOR_FG);
        haloGlowPaint.setStrokeCap(Paint.Cap.ROUND);
        haloGlowPaint.setStrokeJoin(Paint.Join.ROUND);

        ribbonPaint.setStyle(Paint.Style.STROKE);
        ribbonPaint.setColor(COLOR_FG);
        ribbonPaint.setStrokeCap(Paint.Cap.ROUND);
        ribbonPaint.setStrokeJoin(Paint.Join.ROUND);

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

        orbFillPaint.setStyle(Paint.Style.FILL);

        textPaint.setColor(COLOR_FG);
        textPaint.setTextAlign(Paint.Align.CENTER);
        textPaint.setTextSize(20f);
    }

    public void setGestureListener(GestureListener listener) {
        this.gestureListener = listener;
    }

    public void setMode(Mode mode) {
        this.mode = mode;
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
            }
            wakeUp();
        }
    }

    public void setMuted(boolean muted) {
        if (this.muted != muted) {
            this.muted = muted;
            if (muted) activeExpr = EXPR_NONE;
            wakeUp();
        }
    }

    public void updateAudioSpectrum(float level, float bass, float lowMid, float highMid, float treble) {
        this.targetLevel = Math.max(0f, Math.min(1f, level));
        this.targetBand0 = Math.max(0f, Math.min(1f, bass));
        this.targetBand1 = Math.max(0f, Math.min(1f, lowMid));
        this.targetBand2 = Math.max(0f, Math.min(1f, highMid));
        this.targetBand3 = Math.max(0f, Math.min(1f, treble));
        if (this.targetLevel > 0.032f) {
            lastActivityMs = SystemClock.uptimeMillis();
        }
    }

    public void showCrownHud(String label, float progress01) {
        this.hudLabel = label;
        this.hudProgress = Math.max(0f, Math.min(1f, progress01));
        this.hudExpireTime = SystemClock.uptimeMillis() + HUD_DURATION_MS;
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

    private void renderLoop() {
        int consecutiveLockFails = 0;
        boolean recoveryRequested = false;

        while (running && surfaceReady && !Thread.currentThread().isInterrupted()) {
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
                if (consecutiveLockFails >= 2 && !recoveryRequested) {
                    // Wear 3100 SurfaceFlinger wedged BufferQueueProducer (max dequeued buffer count = 2):
                    // Immediately trigger transparent SurfaceView hot-swap!
                    recoveryRequested = true;
                    GestureListener gl = gestureListener;
                    if (gl != null) {
                        gl.onSurfaceWedged();
                    }
                    break;
                }
            }

            // Adaptive FPS pacing for silky 9-bar spectrum + 24/7 USB dock cooling:
            // Active audio visualizer -> 25 FPS (40ms)
            // Other active expression/connecting -> 20 FPS (48ms)
            // Calm awake idle -> 8 FPS (125ms)
            // Muted or OLED idle sleep -> 1.5 FPS (660ms)
            boolean isVizActive = audioBlend > 0.04f;
            boolean isActiveMotion = isVizActive || waveBlend > 0.05f || connectBlend < 0.95f
                    || exprBlend > 0.05f || blinking || pointerDown
                    || SystemClock.uptimeMillis() < hudExpireTime;
            boolean isDeepRest = (sleepBlend > 0.95f || muteBlend > 0.95f) && !isActiveMotion;
            long targetMs = isVizActive ? 40L : (isActiveMotion ? 48L : (isDeepRest ? 660L : 125L));
            long spent = SystemClock.uptimeMillis() - frameStart;
            long sleepMs = Math.max(8L, targetMs - spent);
            try {
                Thread.sleep(sleepMs);
            } catch (InterruptedException e) {
                break;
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
                    if (dx * dx + dy * dy > 42f * 42f) {
                        pointerDown = false;
                    }
                }
                return true;

            case MotionEvent.ACTION_UP:
                if (pointerDown && !longPressTriggered) {
                    long pressTime = now - pointerDownMs;
                    if (pressTime < 280L) {
                        float dx = event.getX() - lastTapX;
                        float dy = event.getY() - lastTapY;
                        if (now - lastTapUpMs <= DOUBLE_TAP_WINDOW_MS && (dx * dx + dy * dy) < 90f * 90f) {
                            lastTapUpMs = 0L;
                            wakeUp();
                            if (gestureListener != null) {
                                gestureListener.onDoubleTapMute();
                            }
                        } else {
                            lastTapUpMs = now;
                            lastTapX = event.getX();
                            lastTapY = event.getY();
                        }
                    }
                }
                pointerDown = false;
                return true;

            case MotionEvent.ACTION_CANCEL:
                pointerDown = false;
                return true;
        }
        return super.onTouchEvent(event);
    }

    private void stepAnimation() {
        long now = SystemClock.uptimeMillis();
        float dt = Math.min(0.06f, Math.max(0.005f, (now - lastFrameMs) / 1000f));
        lastFrameMs = now;

        // Long-press check
        if (pointerDown && !longPressTriggered && (now - pointerDownMs) >= LONG_PRESS_DURATION_MS) {
            longPressTriggered = true;
            pointerDown = false;
            wakeUp();
            if (gestureListener != null) {
                gestureListener.onLongPressBackToModes();
            }
        }

        // Unified single-state audio visualizer physics (zero speaking/listening state conflict)
        float lvlIn = (connected && !muted) ? targetLevel : 0f;
        float b0 = (connected && !muted) ? targetBand0 : 0f;
        float b1 = (connected && !muted) ? targetBand1 : 0f;
        float b2 = (connected && !muted) ? targetBand2 : 0f;
        float b3 = (connected && !muted) ? targetBand3 : 0f;

        float lvlRate = lvlIn > smoothLevel ? 20f : 5.8f;
        smoothLevel += (lvlIn - smoothLevel) * Math.min(1f, dt * lvlRate);
        smoothBass += (b0 - smoothBass) * Math.min(1f, dt * (b0 > smoothBass ? 22f : 5.5f));
        smoothLowMid += (b1 - smoothLowMid) * Math.min(1f, dt * (b1 > smoothLowMid ? 22f : 6.0f));
        smoothHighMid += (b2 - smoothHighMid) * Math.min(1f, dt * (b2 > smoothHighMid ? 24f : 6.5f));
        smoothTreble += (b3 - smoothTreble) * Math.min(1f, dt * (b3 > smoothTreble ? 26f : 7.5f));

        if (connected && !muted && lvlIn > 0.032f) {
            lastAudioSignalMs = now;
            lastActivityMs = now;
        }
        boolean isAudioActive = connected && !muted && lastAudioSignalMs > 0L
                && (now - lastAudioSignalMs) <= AUDIO_HOLD_MS;
        boolean isWaving = connected && !muted && !isAudioActive && now < waveHelloEndMs;

        if (isAudioActive) {
            activeExpr = EXPR_NONE;
        }

        audioBlend = approach(audioBlend, isAudioActive ? 1f : 0f, dt, isAudioActive ? 6.2f : 2.8f);
        muteBlend = approach(muteBlend, muted ? 1f : 0f, dt, 7.0f);
        connectBlend = approach(connectBlend, connected ? 1f : 0f, dt, 4.5f);
        waveBlend = approach(waveBlend, isWaving ? 1f : 0f, dt, isWaving ? 8.0f : 5.0f);

        // Advance continuous liquid orb phases
        vizPhase += dt * (1.8f + smoothLevel * 4.2f + smoothBass * 1.8f);
        ribbonPhase += dt * (2.6f + smoothHighMid * 4.5f);
        haloPhase += dt * (1.6f + smoothBass * 3.5f);

        boolean shouldSleep = connected && !muted && !isAudioActive && !isWaving
                && (now - lastActivityMs > IDLE_SLEEP_DELAY_MS)
                && (now > hudExpireTime) && !pointerDown;
        sleepBlend = approach(sleepBlend, shouldSleep ? 1f : 0f, dt, shouldSleep ? 1.1f : 6.5f);

        boolean isSleepingNow = sleepBlend > 0.65f;
        if (isSleepingNow != reportedSleeping) {
            reportedSleeping = isSleepingNow;
            if (gestureListener != null) {
                gestureListener.onIdleSleepChanged(isSleepingNow);
            }
        }

        // Idle micro-expression scheduler (only in calm connected idle)
        boolean canExpress = connected && !muted && !isAudioActive && !isWaving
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
        } else if (hudActive) {
            // Subtle glance toward the right crown HUD bar while user turns crown!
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
            targetGazeY = 0f;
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

        // Organic blink with occasional double-blink
        boolean allowBlink = muteBlend < 0.4f && sleepBlend < 0.4f && audioBlend < 0.25f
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

    private void renderFrame(Canvas canvas, int w, int h) {
        if (w <= 0 || h <= 0) return;
        canvas.drawColor(Color.BLACK);

        long now = SystemClock.uptimeMillis();
        double tSec = (now - startTimeMs) / 1000.0;

        // OLED anti-burn-in continuous Lissajous micro-orbit (+/- 9px X, +/- 11px Y)
        float driftX = (float) (Math.sin(tSec * 0.041) * 9.0);
        float driftY = (float) (Math.cos(tSec * 0.029) * 11.0);

        // Gentle organic 0.28Hz breathing float
        float breatheWave = (float) Math.sin(tSec * 1.75);
        float breatheY = breatheWave * (2.6f - sleepBlend * 1.2f);
        float breatheScale = 1.0f + breatheWave * 0.014f;

        float faceCx = w * 0.5f + driftX;
        float faceCy = h * 0.485f + driftY;
        float haloHalfW = w * 0.435f;
        float haloHalfH = h * 0.440f;

        float lum = 1.0f - 0.50f * sleepBlend;
        int baseAlpha = Math.max(85, Math.min(255, Math.round(lum * 255f)));

        // 1. Connecting Comet Only (zero white border once connected!)
        drawNomiHalo(canvas, faceCx, faceCy, haloHalfW, haloHalfH, tSec, breatheWave, baseAlpha);

        // Mutually-exclusive cross-fade: NOMI fades out completely BEFORE AI Liquid Orb blooms edge-to-edge!
        float nomiVis = Math.max(0f, Math.min(1f, 1f - audioBlend * 1.45f));
        float vizVis = Math.max(0f, Math.min(1f, (audioBlend - 0.18f) / 0.82f));

        // 2A. Edge-to-Edge AI Assistant Liquid Audio Orb (zero white border, fills watch screen!)
        if (vizVis > 0.01f) {
            drawAiAudioOrb(canvas, faceCx, faceCy, w, h, vizVis, baseAlpha);
        }

        // 2B. Pure Adorable NIO NOMI Face + Expressions + Non-Audio Gestures (when quiet)
        if (nomiVis > 0.01f) {
            int nomiAlpha = Math.max(1, Math.round(baseAlpha * nomiVis));
            float nomiScale = 0.88f + 0.12f * nomiVis;

            canvas.save();
            canvas.translate(faceCx, faceCy + breatheY);
            canvas.scale(nomiScale, nomiScale);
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

            float openBoost = 1.0f + eyeSquash * 0.06f;
            float widthBoost = 1.0f - eyeSquash * 0.04f;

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

        // 4. Minimal Bottom Mode Hint (fades cleanly to 0 once connected)
        if (connectBlend < 0.98f) {
            float hintAlpha = (1f - connectBlend) * (0.55f + 0.25f * breatheWave);
            textPaint.setAlpha(Math.round(baseAlpha * hintAlpha));
            textPaint.setTextSize(19f);
            canvas.drawText(mode.label + " · 等待连接", w * 0.5f + driftX * 0.3f, h - 32f, textPaint);
        }

        // 5. Long-press Return Progress Ring (rounded-square frame matching 368x448 screen)
        if (pointerDown && !longPressTriggered) {
            long held = now - pointerDownMs;
            if (held > 180L) {
                float p = Math.min(1f, (held - 180f) / (LONG_PRESS_DURATION_MS - 180f));
                arcPaint.setStrokeWidth(4.5f);
                arcPaint.setAlpha(215);
                float pad = 12f;
                tempRect.set(pad, pad, w - pad, h - pad);
                canvas.drawArc(tempRect, -90f, 360f * p, false, arcPaint);
            }
        }

        // 6. Transient Crown Volume / Gain HUD
        if (now < hudExpireTime) {
            float remain = Math.min(1f, (hudExpireTime - now) / 360f);
            int hudAlpha = Math.round(remain * 225f);

            float barX = w - 16f;
            float barTop = h * 0.26f;
            float barBottom = h * 0.74f;
            arcPaint.setStrokeWidth(4.5f);
            arcPaint.setAlpha(Math.round(hudAlpha * 0.20f));
            canvas.drawLine(barX, barTop, barX, barBottom, arcPaint);

            float fillTop = barBottom - (barBottom - barTop) * hudProgress;
            arcPaint.setAlpha(hudAlpha);
            canvas.drawLine(barX, barBottom, barX, fillTop, arcPaint);

            textPaint.setAlpha(hudAlpha);
            textPaint.setTextSize(21f);
            canvas.drawText(hudLabel, w * 0.5f, h - 32f, textPaint);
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
        // Only draw subtle connecting comet while waiting for connection; ZERO white border once connected!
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
    }

    private Bitmap getOrCreateOrbAuraSprite() {
        if (orbAuraSprite == null) {
            int sz = 256;
            Bitmap bmp = Bitmap.createBitmap(sz, sz, Bitmap.Config.ARGB_8888);
            Canvas c = new Canvas(bmp);
            Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            p.setShader(new RadialGradient(
                    sz * 0.5f, sz * 0.5f, sz * 0.5f,
                    new int[]{
                            Color.argb(195, 195, 232, 255),
                            Color.argb(135, 86, 174, 255),
                            Color.argb(65, 58, 108, 245),
                            Color.argb(0, 20, 40, 120)
                    },
                    new float[]{0.0f, 0.36f, 0.68f, 1.0f},
                    Shader.TileMode.CLAMP
            ));
            c.drawCircle(sz * 0.5f, sz * 0.5f, sz * 0.5f, p);
            orbAuraSprite = bmp;
        }
        return orbAuraSprite;
    }

    private Bitmap getOrCreateOrbCoreSprite() {
        if (orbCoreSprite == null) {
            int sz = 192;
            Bitmap bmp = Bitmap.createBitmap(sz, sz, Bitmap.Config.ARGB_8888);
            Canvas c = new Canvas(bmp);
            Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            p.setShader(new RadialGradient(
                    sz * 0.5f, sz * 0.5f, sz * 0.5f,
                    new int[]{
                            Color.argb(245, 255, 255, 255),
                            Color.argb(185, 214, 240, 255),
                            Color.argb(60, 118, 200, 255),
                            Color.argb(0, 72, 145, 255)
                    },
                    new float[]{0.0f, 0.34f, 0.70f, 1.0f},
                    Shader.TileMode.CLAMP
            ));
            c.drawCircle(sz * 0.5f, sz * 0.5f, sz * 0.5f, p);
            orbCoreSprite = bmp;
        }
        return orbCoreSprite;
    }

    /**
     * Builds an organic harmonic-deformed circular liquid plasma lobe using precomputed LUT
     * + angle-addition trig identities (0 Math.sin/cos calls inside the 81-vertex loop!).
     */
    private void buildOrbLobePath(Path out, float cx, float cy, float baseR,
                                  float amp2, float amp3, float amp4, float amp5,
                                  float p2, float p3, float p4, float p5) {
        final float c2 = (float) Math.cos(p2), s2 = (float) Math.sin(p2);
        final float c3 = (float) Math.cos(p3), s3 = (float) Math.sin(p3);
        final float c4 = (float) Math.cos(p4), s4 = (float) Math.sin(p4);
        final float c5 = (float) Math.cos(p5), s5 = (float) Math.sin(p5);

        out.reset();
        for (int i = 0; i <= HALO_STEPS; i++) {
            float h2 = HARM_SIN2[i] * c2 + HARM_COS2[i] * s2;
            float h3 = HARM_SIN3[i] * c3 + HARM_COS3[i] * s3;
            float h4 = HARM_SIN4[i] * c4 + HARM_COS4[i] * s4;
            float h5 = HARM_SIN5[i] * c5 + HARM_COS5[i] * s5;
            float r = baseR + amp2 * h2 + amp3 * h3 + amp4 * h4 + amp5 * h5;
            float px = cx + CIRCLE_UX[i] * r;
            float py = cy + CIRCLE_UY[i] * r;
            if (i == 0) out.moveTo(px, py);
            else out.lineTo(px, py);
        }
        out.close();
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

        // Draw pre-baked silky radial bloom sprite (0 allocations, ultra-fast in pure 2D software canvas!)
        float glowRx = rx * 1.85f;
        float glowRy = ry * 1.80f;
        spritePaint.setAlpha(baseAlpha);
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

    /**
     * Edge-to-edge AI Assistant Liquid Audio Orb (ChatGPT Voice / Gemini Live / Siri inspired).
     * Zero white border, fills ~90% of the 368x448 AMOLED screen with 4 layered volumetric plasma lobes
     * + pre-baked ambient radial aura & 3D drifting specular liquid core. Zero per-frame allocations!
     */
    private void drawAiAudioOrb(Canvas canvas, float cx, float cy, int w, int h, float vis, int baseAlpha) {
        // Smooth bloom-in scale (0.42 -> 1.0)
        float bloom = 0.42f + 0.58f * (1f - (1f - vis) * (1f - vis));
        float maxR = Math.min(w, h) * 0.465f; // ~171px radius (~342px diameter filling 368px width!)
        float energy = Math.min(1f, smoothLevel * 0.65f + smoothBass * 0.50f);
        float baseR = maxR * (0.76f + 0.19f * energy) * bloom;

        // 1. Edge-to-edge soft atmospheric aura filling the entire 368x448 OLED canvas
        float auraR = maxR * (1.18f + 0.20f * smoothBass) * bloom;
        spritePaint.setAlpha(Math.round(baseAlpha * vis * (0.68f + 0.32f * energy)));
        tempRect.set(cx - auraR, cy - auraR, cx + auraR, cy + auraR);
        canvas.drawBitmap(getOrCreateOrbAuraSprite(), null, tempRect, spritePaint);

        // 2. Outer Deep Astral-Blue Liquid Lobe (driven by Bass + Low-Mid)
        float bAmp = (5f + smoothBass * 18f) * bloom;
        float lmAmp = (4f + smoothLowMid * 15f) * bloom;
        float hmAmp = (3f + smoothHighMid * 13f) * bloom;
        float trAmp = (2f + smoothTreble * 11f) * bloom;

        buildOrbLobePath(wavePath, cx, cy, baseR * 0.96f,
                bAmp * 1.15f, lmAmp * 0.70f, hmAmp * 0.35f, trAmp * 0.20f,
                vizPhase * 0.85f, -vizPhase * 1.15f, vizPhase * 1.55f, -vizPhase * 1.95f);
        orbFillPaint.setColor(Color.rgb(48, 128, 255));
        orbFillPaint.setAlpha(Math.round(baseAlpha * vis * 0.46f));
        canvas.drawPath(wavePath, orbFillPaint);

        // 3. Mid Counter-Rotating Iridescent Periwinkle-Violet Liquid Lobe (organic 3D swirl)
        float offX1 = (float) Math.cos(vizPhase * 0.70f) * (8f + smoothLowMid * 12f) * bloom;
        float offY1 = (float) Math.sin(vizPhase * 0.62f) * (8f + smoothLowMid * 12f) * bloom;
        buildOrbLobePath(wavePath, cx + offX1, cy + offY1, baseR * 0.87f,
                lmAmp * 0.90f, bAmp * 0.85f, trAmp * 0.45f, hmAmp * 0.35f,
                -vizPhase * 1.05f + 1.2f, vizPhase * 1.40f + 0.6f, -vizPhase * 1.75f, vizPhase * 2.15f);
        orbFillPaint.setColor(Color.rgb(122, 142, 255));
        orbFillPaint.setAlpha(Math.round(baseAlpha * vis * 0.40f));
        canvas.drawPath(wavePath, orbFillPaint);

        // 4. Luminous Sky-Cyan Liquid Veil (driven by Mid + High-Mid)
        float offX2 = (float) Math.sin(vizPhase * 0.82f + 1.4f) * (7f + smoothHighMid * 11f) * bloom;
        float offY2 = (float) Math.cos(vizPhase * 0.74f + 0.9f) * (7f + smoothHighMid * 11f) * bloom;
        buildOrbLobePath(wavePath, cx + offX2, cy + offY2, baseR * 0.79f,
                hmAmp * 0.85f, lmAmp * 0.85f, bAmp * 0.45f, trAmp * 0.55f,
                vizPhase * 1.25f + 2.1f, -vizPhase * 1.65f + 1.7f, vizPhase * 2.05f, -vizPhase * 2.40f);
        orbFillPaint.setColor(Color.rgb(118, 214, 255));
        orbFillPaint.setAlpha(Math.round(baseAlpha * vis * 0.48f));
        canvas.drawPath(wavePath, orbFillPaint);

        // 5. Crisp Luminous Ice-White Inner Liquid Nucleus (driven by High-Mid + Treble)
        buildOrbLobePath(wavePath, cx - offX1 * 0.35f, cy - offY1 * 0.35f, baseR * 0.62f,
                bAmp * 0.50f, hmAmp * 0.75f, trAmp * 0.70f, trAmp * 0.45f,
                -vizPhase * 1.45f + 0.4f, vizPhase * 1.90f + 2.5f, -vizPhase * 2.35f, vizPhase * 2.80f);
        orbFillPaint.setColor(Color.rgb(228, 245, 255));
        orbFillPaint.setAlpha(Math.round(baseAlpha * vis * (0.58f + 0.25f * energy)));
        canvas.drawPath(wavePath, orbFillPaint);

        // 6. Drifting 3D Spherical Specular Core Sprite (makes the orb feel like glowing liquid light!)
        float specX = cx + (float) Math.sin(vizPhase * 0.58f) * baseR * 0.20f;
        float specY = cy - baseR * 0.14f + (float) Math.cos(vizPhase * 0.49f) * baseR * 0.14f;
        float specR = baseR * (0.72f + 0.16f * smoothTreble);
        spritePaint.setAlpha(Math.round(baseAlpha * vis * (0.76f + 0.22f * energy)));
        tempRect.set(specX - specR, specY - specR, specX + specR, specY + specR);
        canvas.drawBitmap(getOrCreateOrbCoreSprite(), null, tempRect, spritePaint);
    }

    private static float approach(float cur, float target, float dt, float speed) {
        return cur + (target - cur) * Math.min(1f, dt * speed);
    }

    private static float[] stepSpring(float x, float v, float target, float stiffness, float damping, float dt) {
        float acc = (target - x) * stiffness - v * damping;
        v += acc * dt;
        x += v * dt;
        return new float[]{x, v};
    }
}
