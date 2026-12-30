#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SERVICE_OUT_DIR="$SCRIPT_DIR/build/test-classes-service"
UI_OUT_DIR="$SCRIPT_DIR/build/test-classes-ui"

rm -rf "$SERVICE_OUT_DIR" "$UI_OUT_DIR"
mkdir -p "$SERVICE_OUT_DIR" "$UI_OUT_DIR"

JAVAC_XLINT="-Xlint:all,-options"
JAVAC_LINT_HELP="$(javac --help-lint 2>&1 || true)"
if [[ "$JAVAC_LINT_HELP" == *"this-escape"* ]]; then
    JAVAC_XLINT="${JAVAC_XLINT},-this-escape"
fi
JAVAC_FLAGS=(--release 8 -encoding UTF-8 "$JAVAC_XLINT" -Werror)

# ==================== PHASE 1: Service & Policy JVM Tests ====================
SERVICE_FILES=()
while IFS= read -r file; do
    SERVICE_FILES+=("$file")
done < <(find "$SCRIPT_DIR/test/stubs" -type f -name '*.java' | sort)

SERVICE_FILES+=(
    "$SCRIPT_DIR/src/com/nomi/watchmic/WatchStrings.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/Mode.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/Skin.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/Protocol.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/BridgeError.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/WatchPolicy.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/MicGainDebouncer.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/WifiCrypto.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/WifiKeyStore.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/PresenceLightDetector.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/BarometerDoorDetector.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/AudioBridgeService.java"
    "$SCRIPT_DIR/test/com/nomi/watchmic/TestSupport.java"
)

SERVICE_TESTS=(
    WatchStringsTest
    BatteryPercentTest
    AudioBridgeServiceTeardownTest
    PowerAndUsbGuardTest
    AdaptiveTimeoutRegressionTest
    AudioBridgeServiceErrorTest
    WifiPairingTest
    UsbPeerUidAuthTest
    WifiCryptoTest
    AudioBridgeNotificationTest
    WatchTelemetryTest
    PresenceLightDetectorTest
    BarometerDoorDetectorTest
    AudioBridgeDspTest
    CrownControllerTest
)

for test_name in "${SERVICE_TESTS[@]}"; do
    SERVICE_FILES+=("$SCRIPT_DIR/test/com/nomi/watchmic/${test_name}.java")
done

echo "[1/23] Compiling watch-app service & policy JVM tests (JDK --release 8)..."
javac "${JAVAC_FLAGS[@]}" -d "$SERVICE_OUT_DIR" "${SERVICE_FILES[@]}"

STEP=2
for test_name in "${SERVICE_TESTS[@]}"; do
    echo "[$STEP/23] Running ${test_name}..."
    java -cp "$SERVICE_OUT_DIR" "com.nomi.watchmic.${test_name}"
    STEP=$((STEP + 1))
done

# ==================== PHASE 2: UI, Renderer & Geometry JVM Tests ====================
UI_FILES=()
while IFS= read -r file; do
    UI_FILES+=("$file")
done < <(find "$SCRIPT_DIR/test/stubs_ui" -type f -name '*.java' | sort)

UI_FILES+=(
    "$SCRIPT_DIR/src/com/nomi/watchmic/WatchStrings.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/Mode.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/Skin.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/Protocol.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/BridgeError.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/BloubCloudRenderer.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/WatchOverlayView.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/ModePickerView.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/WifiPairingView.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/RecoveryOverlayView.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/NomiFaceView.java"
    "$SCRIPT_DIR/test/com/nomi/watchmic/TestSupport.java"
)

UI_TESTS=(
    WatchLayoutGeometryTest
    GestureHintLogicTest
    BloubCloudRendererTest
    ModePickerViewTest
    WifiPairingViewTest
    AdaptiveFrameRateTest
)

for test_name in "${UI_TESTS[@]}"; do
    UI_FILES+=("$SCRIPT_DIR/test/com/nomi/watchmic/${test_name}.java")
done

echo "[$STEP/23] Compiling watch-app UI & geometry JVM tests (JDK --release 8)..."
javac "${JAVAC_FLAGS[@]}" -d "$UI_OUT_DIR" "${UI_FILES[@]}"
STEP=$((STEP + 1))

for test_name in "${UI_TESTS[@]}"; do
    echo "[$STEP/23] Running ${test_name}..."
    java -cp "$UI_OUT_DIR" "com.nomi.watchmic.${test_name}"
    STEP=$((STEP + 1))
done

echo "ALL 21 WATCH-APP JVM TEST SUITES PASSED!"
