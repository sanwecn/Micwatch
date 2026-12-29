#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="$SCRIPT_DIR/build/test-classes"

rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR"

JAVA_FILES=()
while IFS= read -r file; do
    JAVA_FILES+=("$file")
done < <(find "$SCRIPT_DIR/test/stubs" -type f -name '*.java' | sort)

JAVA_FILES+=(
    "$SCRIPT_DIR/src/com/nomi/watchmic/Mode.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/Skin.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/Protocol.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/AudioBridgeService.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/BloubCloudRenderer.java"
    "$SCRIPT_DIR/src/com/nomi/watchmic/ModePickerView.java"
)

while IFS= read -r file; do
    JAVA_FILES+=("$file")
done < <(find "$SCRIPT_DIR/test/com" -type f -name '*.java' | sort)

echo "[1/5] Compiling watch-app JVM tests (JDK --release 8)..."
javac --release 8 -encoding UTF-8 -d "$OUT_DIR" "${JAVA_FILES[@]}"

echo "[2/5] Running BatteryPercentTest..."
java -cp "$OUT_DIR" com.nomi.watchmic.BatteryPercentTest

echo "[3/5] Running AudioBridgeServiceTeardownTest..."
java -cp "$OUT_DIR" com.nomi.watchmic.AudioBridgeServiceTeardownTest

echo "[4/5] Running BloubCloudRendererTest..."
java -cp "$OUT_DIR" com.nomi.watchmic.BloubCloudRendererTest

echo "[5/5] Running ModePickerViewTest..."
java -cp "$OUT_DIR" com.nomi.watchmic.ModePickerViewTest
