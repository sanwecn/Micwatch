package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.PixelFormat;
import android.view.Surface;
import android.view.SurfaceHolder;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Concurrency and lifecycle regression tests for NomiFaceView:
 * - Offscreen software rendering runs completely outside surfaceLock.
 * - stopAnimation() is non-blocking (< 1ms) even during slow renderFrame() or wedged lockCanvas().
 * - surfaceDestroyed() clears surfaceReady, increments generation, interrupts thread, recycles
 *   the offscreen Bitmap, and bounds join wait to SURFACE_DESTROY_JOIN_TIMEOUT_MS (100ms).
 * - Offscreen Bitmap is reused across frames and resized only on surfaceChanged().
 * - Rapid stopAnimation()/startAnimation() cycles never post stale frames or leak threads.
 * - onSurfaceWedged() still triggers after 2 consecutive lockCanvas() failures.
 */
public class NomiFaceViewConcurrencyTest {

    private static final class FakeSurface extends Surface {
        volatile boolean valid = true;

        @Override
        public boolean isValid() {
            return valid;
        }
    }

    private interface LockCanvasAction {
        Canvas onLockCanvas(NomiFaceView view);
    }

    private interface UnlockCanvasAction {
        void onUnlockCanvas(NomiFaceView view, Canvas canvas);
    }

    private static final class FakeSurfaceHolder implements SurfaceHolder {
        final FakeSurface surface = new FakeSurface();
        volatile LockCanvasAction lockAction;
        volatile UnlockCanvasAction unlockAction;
        volatile NomiFaceView owner;

        @Override
        public void addCallback(Callback callback) {}

        @Override
        public void setFormat(int format) {}

        @Override
        public Surface getSurface() {
            return surface;
        }

        @Override
        public Canvas lockCanvas() {
            LockCanvasAction action = lockAction;
            if (action != null) {
                return action.onLockCanvas(owner);
            }
            return new Canvas();
        }

        @Override
        public void unlockCanvasAndPost(Canvas canvas) {
            UnlockCanvasAction action = unlockAction;
            if (action != null) {
                action.onUnlockCanvas(owner, canvas);
            }
        }
    }

    private interface RenderFrameHook {
        void onRenderFrame(NomiFaceView view, Canvas canvas, int w, int h);
    }

    private interface StepHook {
        void onStep(NomiFaceView view);
    }

    private static final class TestableNomiFaceView extends NomiFaceView {
        final FakeSurfaceHolder fakeHolder;
        volatile RenderFrameHook renderFrameHook;
        volatile StepHook stepHook;

        TestableNomiFaceView(Context context, FakeSurfaceHolder holder) {
            super(context);
            this.fakeHolder = holder;
            holder.owner = this;
        }

        @Override
        public SurfaceHolder getHolder() {
            return (fakeHolder != null) ? fakeHolder : super.getHolder();
        }

        @Override
        void stepAnimation() {
            StepHook hook = stepHook;
            if (hook != null) {
                hook.onStep(this);
            }
            super.stepAnimation();
        }

        @Override
        void renderFrame(Canvas canvas, int w, int h) {
            RenderFrameHook hook = renderFrameHook;
            if (hook != null) {
                hook.onRenderFrame(this, canvas, w, h);
            }
            // Keep test fast and deterministic while still drawing to offscreen canvas
            canvas.drawColor(0xFF000000);
        }

        void triggerDetachedFromWindow() {
            onDetachedFromWindow();
        }
    }

    public static void main(String[] args) throws Exception {
        testRenderFrameAndStepRunOutsideSurfaceLock();
        testStopAnimationNonBlockingDuringSlowRenderFrame();
        testStopAnimationNonBlockingWhenLockCanvasWedged();
        testSurfaceDestroyedBoundsWaitTo100msAndRecyclesBuffer();
        testOffscreenBitmapReusedAndResizedOnlyOnSurfaceChanged();
        testRapidStopStartNeverPostsStaleFramesOrLeaksThreads();
        testOnSurfaceWedgedTriggersAfterTwoLockFailures();
        System.out.println("NomiFaceViewConcurrencyTest: ALL TESTS PASSED");
    }

    private static void testRenderFrameAndStepRunOutsideSurfaceLock() throws Exception {
        FakeSurfaceHolder holder = new FakeSurfaceHolder();
        TestableNomiFaceView view = new TestableNomiFaceView(new Context(), holder);

        AtomicBoolean stepHeldLock = new AtomicBoolean(false);
        AtomicBoolean renderHeldLock = new AtomicBoolean(false);
        AtomicBoolean lockCanvasHeldLock = new AtomicBoolean(false);
        AtomicBoolean unlockHeldLock = new AtomicBoolean(false);
        AtomicReference<Canvas> renderCanvasRef = new AtomicReference<>();
        AtomicReference<Canvas> surfaceCanvasRef = new AtomicReference<>();
        CountDownLatch framePosted = new CountDownLatch(1);

        view.stepHook = v -> {
            if (Thread.holdsLock(v.surfaceLock)) {
                stepHeldLock.set(true);
            }
        };
        view.renderFrameHook = (v, canvas, w, h) -> {
            if (Thread.holdsLock(v.surfaceLock)) {
                renderHeldLock.set(true);
            }
            renderCanvasRef.set(canvas);
        };
        holder.lockAction = v -> {
            lockCanvasHeldLock.set(Thread.holdsLock(v.surfaceLock));
            Canvas c = new Canvas();
            c.width = 368;
            c.height = 448;
            surfaceCanvasRef.set(c);
            return c;
        };
        holder.unlockAction = (v, canvas) -> {
            unlockHeldLock.set(Thread.holdsLock(v.surfaceLock));
            framePosted.countDown();
        };

        view.surfaceCreated(holder);
        view.surfaceChanged(holder, PixelFormat.RGBA_8888, 368, 448);
        view.startAnimation();

        assertTrue(framePosted.await(2, TimeUnit.SECONDS), "Frame should be posted within 2s");
        view.stopAnimation();
        view.surfaceDestroyed(holder);

        assertTrue(!stepHeldLock.get(), "stepAnimation() must run outside surfaceLock");
        assertTrue(!renderHeldLock.get(), "renderFrame() must run outside surfaceLock");
        assertTrue(lockCanvasHeldLock.get(), "holder.lockCanvas() must run inside surfaceLock");
        assertTrue(unlockHeldLock.get(), "holder.unlockCanvasAndPost() must run inside surfaceLock");
        assertTrue(renderCanvasRef.get() != null && renderCanvasRef.get() != surfaceCanvasRef.get(),
                "renderFrame() must draw into offscreen Canvas, not surface Canvas");
        Canvas surfaceCanvas = surfaceCanvasRef.get();
        assertTrue(surfaceCanvas != null && surfaceCanvas.ops.size() == 1
                        && "bitmap".equals(surfaceCanvas.ops.get(0).kind)
                        && surfaceCanvas.ops.get(0).bitmap != null
                        && surfaceCanvas.ops.get(0).bitmap.getWidth() == 368
                        && surfaceCanvas.ops.get(0).bitmap.getHeight() == 448,
                "Surface Canvas must receive single 368x448 Bitmap blit");

        System.out.println("PASS testRenderFrameAndStepRunOutsideSurfaceLock");
    }

    private static void testStopAnimationNonBlockingDuringSlowRenderFrame() throws Exception {
        // Warm up JIT/classloading so stopAnimation() benchmark reflects steady-state latency
        {
            FakeSurfaceHolder warmHolder = new FakeSurfaceHolder();
            TestableNomiFaceView warmView = new TestableNomiFaceView(new Context(), warmHolder);
            CountDownLatch warmPosted = new CountDownLatch(1);
            warmHolder.unlockAction = (v, c) -> warmPosted.countDown();
            warmView.surfaceCreated(warmHolder);
            warmView.surfaceChanged(warmHolder, PixelFormat.RGBA_8888, 368, 448);
            warmView.startAnimation();
            assertTrue(warmPosted.await(2, TimeUnit.SECONDS), "Warmup frame should post");
            warmView.stopAnimation();
            warmView.surfaceDestroyed(warmHolder);
        }

        FakeSurfaceHolder holder = new FakeSurfaceHolder();
        TestableNomiFaceView view = new TestableNomiFaceView(new Context(), holder);

        CountDownLatch enteredRenderFrame = new CountDownLatch(1);
        CountDownLatch releaseRenderFrame = new CountDownLatch(1);
        AtomicInteger postsAfterStop = new AtomicInteger(0);
        AtomicBoolean stopped = new AtomicBoolean(false);
        AtomicReference<Thread> renderThreadRef = new AtomicReference<>();

        view.renderFrameHook = (v, canvas, w, h) -> {
            renderThreadRef.set(Thread.currentThread());
            enteredRenderFrame.countDown();
            // Simulate slow 400ms+ software Skia renderFrame ignoring interrupt
            long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(1500);
            while (releaseRenderFrame.getCount() > 0 && System.nanoTime() < deadline) {
                try {
                    releaseRenderFrame.await(50, TimeUnit.MILLISECONDS);
                } catch (InterruptedException ignored) {
                    // Software Skia drawing is CPU-bound and does not respond to Thread.interrupt()
                }
            }
        };
        holder.unlockAction = (v, canvas) -> {
            if (stopped.get()) {
                postsAfterStop.incrementAndGet();
            }
        };

        view.surfaceCreated(holder);
        view.surfaceChanged(holder, PixelFormat.RGBA_8888, 368, 448);
        view.startAnimation();
        assertTrue(enteredRenderFrame.await(2, TimeUnit.SECONDS), "Render thread should enter renderFrame()");

        long genBefore = view.getRenderGeneration();
        stopped.set(true);
        long startNs = System.nanoTime();
        view.stopAnimation();
        long elapsedNs = System.nanoTime() - startNs;
        long genAfter = view.getRenderGeneration();

        assertTrue(genAfter == genBefore + 1, "stopAnimation() must increment renderGeneration");
        assertTrue(elapsedNs < TimeUnit.MILLISECONDS.toNanos(1),
                "stopAnimation() must complete in < 1ms even while renderFrame() is blocked, took "
                        + (elapsedNs / 1_000.0) + " us");

        // Release blocked renderFrame and ensure stale thread exits without posting
        releaseRenderFrame.countDown();
        Thread t = renderThreadRef.get();
        if (t != null) {
            t.join(2000);
            assertTrue(!t.isAlive(), "Detached render thread should exit cleanly after renderFrame() finishes");
        }
        assertTrue(postsAfterStop.get() == 0,
                "Stale render thread must not post frame after stopAnimation(), got " + postsAfterStop.get());

        view.surfaceDestroyed(holder);
        System.out.println("PASS testStopAnimationNonBlockingDuringSlowRenderFrame (stopAnimation="
                + String.format("%.3f", elapsedNs / 1_000_000.0) + " ms)");
    }

    private static void testStopAnimationNonBlockingWhenLockCanvasWedged() throws Exception {
        FakeSurfaceHolder holder = new FakeSurfaceHolder();
        TestableNomiFaceView view = new TestableNomiFaceView(new Context(), holder);

        CountDownLatch enteredLockCanvas = new CountDownLatch(1);
        CountDownLatch releaseLockCanvas = new CountDownLatch(1);
        AtomicReference<Thread> renderThreadRef = new AtomicReference<>();

        holder.lockAction = v -> {
            renderThreadRef.set(Thread.currentThread());
            enteredLockCanvas.countDown();
            long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(1500);
            while (releaseLockCanvas.getCount() > 0 && System.nanoTime() < deadline) {
                try {
                    releaseLockCanvas.await(50, TimeUnit.MILLISECONDS);
                } catch (InterruptedException ignored) {
                    // Simulate wedged native BufferQueueProducer ignoring interrupt
                }
            }
            return null;
        };

        view.surfaceCreated(holder);
        view.surfaceChanged(holder, PixelFormat.RGBA_8888, 368, 448);
        view.startAnimation();
        assertTrue(enteredLockCanvas.await(2, TimeUnit.SECONDS), "Render thread should enter lockCanvas()");

        long startNs = System.nanoTime();
        view.stopAnimation();
        long elapsedNs = System.nanoTime() - startNs;

        assertTrue(elapsedNs < TimeUnit.MILLISECONDS.toNanos(1),
                "stopAnimation() must complete in < 1ms even when lockCanvas() is wedged holding surfaceLock, took "
                        + (elapsedNs / 1_000.0) + " us");

        releaseLockCanvas.countDown();
        Thread t = renderThreadRef.get();
        if (t != null) {
            t.join(2000);
            assertTrue(!t.isAlive(), "Wedged thread should exit once lockCanvas() unblocks");
        }
        view.surfaceDestroyed(holder);
        System.out.println("PASS testStopAnimationNonBlockingWhenLockCanvasWedged (stopAnimation="
                + String.format("%.3f", elapsedNs / 1_000_000.0) + " ms)");
    }

    private static void testSurfaceDestroyedBoundsWaitTo100msAndRecyclesBuffer() throws Exception {
        FakeSurfaceHolder holder = new FakeSurfaceHolder();
        TestableNomiFaceView view = new TestableNomiFaceView(new Context(), holder);

        CountDownLatch enteredRender = new CountDownLatch(1);
        CountDownLatch releaseRender = new CountDownLatch(1);
        AtomicBoolean sawInterrupt = new AtomicBoolean(false);
        AtomicReference<Bitmap> inFlightBitmap = new AtomicReference<>();
        AtomicReference<Thread> renderThreadRef = new AtomicReference<>();

        view.renderFrameHook = (v, canvas, w, h) -> {
            renderThreadRef.set(Thread.currentThread());
            enteredRender.countDown();
            long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(1200);
            while (releaseRender.getCount() > 0 && System.nanoTime() < deadline) {
                try {
                    releaseRender.await(25, TimeUnit.MILLISECONDS);
                } catch (InterruptedException e) {
                    sawInterrupt.set(true);
                }
            }
        };
        holder.unlockAction = (v, canvas) -> {
            if (!canvas.ops.isEmpty()) {
                inFlightBitmap.set(canvas.ops.get(0).bitmap);
            }
        };

        view.surfaceCreated(holder);
        view.surfaceChanged(holder, PixelFormat.RGBA_8888, 368, 448);
        view.startAnimation();
        assertTrue(enteredRender.await(2, TimeUnit.SECONDS), "Render thread should enter renderFrame()");

        long genBefore = view.getRenderGeneration();
        long startNs = System.nanoTime();
        view.surfaceDestroyed(holder);
        long elapsedMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        long genAfter = view.getRenderGeneration();

        assertTrue(genAfter == genBefore + 1, "surfaceDestroyed() must increment renderGeneration");
        assertTrue(sawInterrupt.get(), "surfaceDestroyed() must interrupt the render thread");
        assertTrue(elapsedMs >= 80 && elapsedMs < 250,
                "surfaceDestroyed() must bound join wait to ~100ms (SURFACE_DESTROY_JOIN_TIMEOUT_MS="
                        + NomiFaceView.SURFACE_DESTROY_JOIN_TIMEOUT_MS + "), took " + elapsedMs + " ms");

        releaseRender.countDown();
        Thread t = renderThreadRef.get();
        if (t != null) {
            t.join(2000);
            assertTrue(!t.isAlive(), "Render thread should exit after release");
        }
        assertTrue(inFlightBitmap.get() == null, "No frame should be posted after surfaceDestroyed()");

        System.out.println("PASS testSurfaceDestroyedBoundsWaitTo100msAndRecyclesBuffer (surfaceDestroyed="
                + elapsedMs + " ms)");
    }

    private static void testOffscreenBitmapReusedAndResizedOnlyOnSurfaceChanged() throws Exception {
        FakeSurfaceHolder holder = new FakeSurfaceHolder();
        TestableNomiFaceView view = new TestableNomiFaceView(new Context(), holder);

        List<Bitmap> blitted = Collections.synchronizedList(new ArrayList<>());
        CountDownLatch threeFrames = new CountDownLatch(3);
        AtomicReference<CountDownLatch> resizedLatch = new AtomicReference<>(null);

        holder.unlockAction = (v, canvas) -> {
            if (!canvas.ops.isEmpty() && canvas.ops.get(0).bitmap != null) {
                Bitmap bmp = canvas.ops.get(0).bitmap;
                blitted.add(bmp);
                threeFrames.countDown();
                CountDownLatch rl = resizedLatch.get();
                if (rl != null && bmp.getWidth() == 400 && bmp.getHeight() == 400) {
                    rl.countDown();
                }
            }
        };

        view.surfaceCreated(holder);
        view.surfaceChanged(holder, PixelFormat.RGBA_8888, 368, 448);
        view.startAnimation();

        assertTrue(threeFrames.await(3, TimeUnit.SECONDS), "Should render at least 3 frames");
        Bitmap first = blitted.get(0);
        Bitmap second = blitted.get(1);
        Bitmap third = blitted.get(2);
        assertTrue(first == second && second == third,
                "Offscreen Bitmap must be reused across frames when size is unchanged");
        assertTrue(first.getWidth() == 368 && first.getHeight() == 448,
                "Initial offscreen Bitmap must match 368x448");

        CountDownLatch afterResize = new CountDownLatch(1);
        resizedLatch.set(afterResize);
        view.surfaceChanged(holder, PixelFormat.RGBA_8888, 400, 400);
        assertTrue(afterResize.await(3, TimeUnit.SECONDS), "Should render resized 400x400 frame");

        Bitmap resized = blitted.get(blitted.size() - 1);
        assertTrue(resized != first && resized.getWidth() == 400 && resized.getHeight() == 400,
                "Resized offscreen Bitmap must be 400x400");
        assertTrue(first.isRecycled(), "Previous 368x448 offscreen Bitmap must be recycled after resize");

        view.surfaceDestroyed(holder);
        assertTrue(resized.isRecycled(), "Active offscreen Bitmap must be recycled on surfaceDestroyed()");

        // Also verify recycling on onDetachedFromWindow()
        blitted.clear();
        CountDownLatch oneFrame = new CountDownLatch(1);
        holder.unlockAction = (v, canvas) -> {
            if (!canvas.ops.isEmpty() && canvas.ops.get(0).bitmap != null) {
                blitted.add(canvas.ops.get(0).bitmap);
                oneFrame.countDown();
            }
        };
        view.surfaceCreated(holder);
        view.surfaceChanged(holder, PixelFormat.RGBA_8888, 320, 320);
        view.startAnimation();
        assertTrue(oneFrame.await(3, TimeUnit.SECONDS), "Should render frame before detach");
        Bitmap beforeDetach = blitted.get(0);
        view.triggerDetachedFromWindow();
        // Wait briefly for detached render thread to exit and release/recycle buffer
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(2);
        while (!beforeDetach.isRecycled() && System.nanoTime() < deadline) {
            Thread.sleep(5);
        }
        assertTrue(beforeDetach.isRecycled(), "Offscreen Bitmap must be recycled on onDetachedFromWindow()");

        System.out.println("PASS testOffscreenBitmapReusedAndResizedOnlyOnSurfaceChanged");
    }

    private static void testRapidStopStartNeverPostsStaleFramesOrLeaksThreads() throws Exception {
        FakeSurfaceHolder holder = new FakeSurfaceHolder();
        TestableNomiFaceView view = new TestableNomiFaceView(new Context(), holder);

        List<Thread> spawnedThreads = Collections.synchronizedList(new ArrayList<>());
        ThreadLocal<Long> frameStartGen = new ThreadLocal<>();
        AtomicInteger stalePosts = new AtomicInteger(0);
        AtomicInteger validPosts = new AtomicInteger(0);

        view.renderFrameHook = (v, canvas, w, h) -> {
            Thread self = Thread.currentThread();
            synchronized (spawnedThreads) {
                if (!spawnedThreads.contains(self)) {
                    spawnedThreads.add(self);
                }
            }
            frameStartGen.set(v.getRenderGeneration());
            // Small CPU spin/sleep to force overlap across rapid stop/start cycles
            long end = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(8);
            while (System.nanoTime() < end) {
                Thread.yield();
            }
        };
        holder.lockAction = v -> {
            Long startedGen = frameStartGen.get();
            if (startedGen != null && startedGen != v.getRenderGeneration()) {
                stalePosts.incrementAndGet();
            }
            return new Canvas();
        };
        holder.unlockAction = (v, canvas) -> validPosts.incrementAndGet();

        view.surfaceCreated(holder);
        view.surfaceChanged(holder, PixelFormat.RGBA_8888, 368, 448);

        for (int i = 0; i < 10; i++) {
            view.startAnimation();
            Thread.sleep(4);
            view.stopAnimation();
        }
        // Final active run to verify normal rendering still works after rapid cycling
        CountDownLatch finalFrame = new CountDownLatch(1);
        holder.unlockAction = (v, canvas) -> {
            validPosts.incrementAndGet();
            finalFrame.countDown();
        };
        view.startAnimation();
        assertTrue(finalFrame.await(2, TimeUnit.SECONDS), "Final generation should post a frame");
        view.stopAnimation();
        view.surfaceDestroyed(holder);

        for (Thread t : spawnedThreads) {
            t.join(2000);
            assertTrue(!t.isAlive(), "No render thread may leak after stop/destroy: " + t.getName());
        }
        assertTrue(stalePosts.get() == 0,
                "Rapid stop/start must never post stale frames, got " + stalePosts.get());

        System.out.println("PASS testRapidStopStartNeverPostsStaleFramesOrLeaksThreads (threads="
                + spawnedThreads.size() + ", validPosts=" + validPosts.get() + ")");
    }

    private static void testOnSurfaceWedgedTriggersAfterTwoLockFailures() throws Exception {
        FakeSurfaceHolder holder = new FakeSurfaceHolder();
        TestableNomiFaceView view = new TestableNomiFaceView(new Context(), holder);

        AtomicInteger lockAttempts = new AtomicInteger(0);
        CountDownLatch wedgedLatch = new CountDownLatch(1);

        holder.lockAction = v -> {
            lockAttempts.incrementAndGet();
            return null;
        };
        view.setGestureListener(new NomiFaceView.GestureListener() {
            @Override public void onDoubleTapMute() {}
            @Override public void onLongPressBackToModes() {}
            @Override public void onSurfaceWedged() {
                wedgedLatch.countDown();
            }
        });

        view.surfaceCreated(holder);
        view.surfaceChanged(holder, PixelFormat.RGBA_8888, 368, 448);
        view.startAnimation();

        assertTrue(wedgedLatch.await(2, TimeUnit.SECONDS),
                "onSurfaceWedged() must trigger after 2 consecutive lockCanvas() failures");
        assertTrue(lockAttempts.get() == 2,
                "Expected exactly 2 lockCanvas() attempts before onSurfaceWedged(), got " + lockAttempts.get());

        view.stopAnimation();
        view.surfaceDestroyed(holder);
        System.out.println("PASS testOnSurfaceWedgedTriggersAfterTwoLockFailures");
    }

    private static void assertTrue(boolean cond, String message) {
        if (!cond) {
            throw new AssertionError("Assertion failed: " + message);
        }
    }
}
