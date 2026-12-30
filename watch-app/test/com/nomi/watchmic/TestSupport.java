package com.nomi.watchmic;

import java.lang.reflect.Field;
import java.util.Arrays;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Shared package-private assertion, reflection, and polling helpers for watch-app JVM tests.
 */
final class TestSupport {

    private static final char[] HEX_CHARS = "0123456789abcdef".toCharArray();
    private static final AtomicInteger PASSED = new AtomicInteger(0);

    interface Condition {
        boolean check();
    }

    private TestSupport() {
    }

    static void resetPassed() {
        PASSED.set(0);
    }

    static int passedCount() {
        return PASSED.get();
    }

    static void waitUntil(Condition cond, long timeoutMs, String message) throws InterruptedException {
        long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeoutMs);
        while (!cond.check()) {
            if (System.nanoTime() >= deadline) {
                throw new AssertionError("Timed out waiting: " + message);
            }
            Thread.sleep(10);
        }
    }

    static void setField(Object target, String name, Object value) {
        Class<?> cls = target.getClass();
        while (cls != null) {
            try {
                Field f = cls.getDeclaredField(name);
                f.setAccessible(true);
                f.set(target, value);
                return;
            } catch (NoSuchFieldException ignored) {
                cls = cls.getSuperclass();
            } catch (IllegalAccessException e) {
                throw new RuntimeException("Failed to set field: " + name, e);
            }
        }
        throw new RuntimeException(new NoSuchFieldException(name));
    }

    static Object getField(Object target, String name) {
        Class<?> cls = target.getClass();
        while (cls != null) {
            try {
                Field f = cls.getDeclaredField(name);
                f.setAccessible(true);
                return f.get(target);
            } catch (NoSuchFieldException ignored) {
                cls = cls.getSuperclass();
            } catch (IllegalAccessException e) {
                throw new RuntimeException("Failed to get field: " + name, e);
            }
        }
        throw new RuntimeException(new NoSuchFieldException(name));
    }

    static void assertTrue(String message, boolean condition) {
        if (!condition) {
            throw new AssertionError("Assertion failed: " + message);
        }
        PASSED.incrementAndGet();
    }

    static void assertEquals(String message, int expected, int actual) {
        if (expected != actual) {
            throw new AssertionError(message + ": expected " + expected + ", got " + actual);
        }
        PASSED.incrementAndGet();
    }

    static void assertEquals(String message, long expected, long actual) {
        if (expected != actual) {
            throw new AssertionError(message + ": expected " + expected + ", got " + actual);
        }
        PASSED.incrementAndGet();
    }

    static void assertEquals(String message, boolean expected, boolean actual) {
        if (expected != actual) {
            throw new AssertionError(message + ": expected " + expected + ", got " + actual);
        }
        PASSED.incrementAndGet();
    }

    static void assertEquals(String message, String expected, String actual) {
        if (expected == null ? actual != null : !expected.equals(actual)) {
            throw new AssertionError(message + ": expected '" + expected + "', got '" + actual + "'");
        }
        PASSED.incrementAndGet();
    }

    static void assertEquals(String message, Object expected, Object actual) {
        if (expected == null ? actual != null : !expected.equals(actual)) {
            throw new AssertionError(message + ": expected [" + expected + "], got [" + actual + "]");
        }
        PASSED.incrementAndGet();
    }

    static void assertSame(String message, Object expected, Object actual) {
        if (expected != actual) {
            throw new AssertionError(message + ": expected exact same object reference");
        }
        PASSED.incrementAndGet();
    }

    static void assertFloatNear(String message, float expected, float actual, float eps) {
        if (!(Math.abs(expected - actual) <= eps)) {
            throw new AssertionError(message + ": expected " + expected + " (+/- " + eps + "), got " + actual);
        }
        PASSED.incrementAndGet();
    }

    static void assertBytesEquals(String message, byte[] expected, byte[] actual) {
        if (!Arrays.equals(expected, actual)) {
            throw new AssertionError(message + ": expected "
                    + (expected == null ? "null" : toHex(expected))
                    + ", got " + (actual == null ? "null" : toHex(actual)));
        }
        PASSED.incrementAndGet();
    }

    private static String toHex(byte[] bytes) {
        char[] out = new char[bytes.length * 2];
        for (int i = 0; i < bytes.length; i++) {
            int v = bytes[i] & 0xFF;
            out[i * 2] = HEX_CHARS[v >>> 4];
            out[i * 2 + 1] = HEX_CHARS[v & 0x0F];
        }
        return new String(out);
    }
}
