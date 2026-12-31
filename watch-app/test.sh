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

MANIFEST_FILE="$SCRIPT_DIR/test/test-manifest.txt"
if [[ ! -f "$MANIFEST_FILE" ]]; then
    echo "Error: Watch-app test manifest not found: $MANIFEST_FILE" >&2
    exit 1
fi

SERVICE_SRC_FILES=()
SERVICE_TESTS=()
UI_SRC_FILES=()
UI_TESTS=()

CURRENT_SECTION=""
while IFS= read -r line || [ -n "$line" ]; do
    line="${line%$'\r'}"
    line="${line#"${line%%[![:space:]]*}"}"
    line="${line%"${line##*[![:space:]]}"}"
    if [[ -z "$line" || "$line" == \#* ]]; then
        continue
    fi
    if [[ "$line" == \[*\] ]]; then
        section="${line#[}"
        section="${section%]}"
        section="${section#"${section%%[![:space:]]*}"}"
        section="${section%"${section##*[![:space:]]}"}"
        case "$section" in
            service_sources|service_tests|ui_sources|ui_tests)
                CURRENT_SECTION="$section"
                ;;
            *)
                echo "Error: Unknown section '[$section]' in watch-app test manifest: $MANIFEST_FILE" >&2
                exit 1
                ;;
        esac
        continue
    fi
    case "$CURRENT_SECTION" in
        service_sources)
            SERVICE_SRC_FILES+=("$SCRIPT_DIR/$line")
            ;;
        service_tests)
            SERVICE_TESTS+=("$line")
            ;;
        ui_sources)
            UI_SRC_FILES+=("$SCRIPT_DIR/$line")
            ;;
        ui_tests)
            UI_TESTS+=("$line")
            ;;
        *)
            echo "Error: Manifest entry '$line' appears before any section header in: $MANIFEST_FILE" >&2
            exit 1
            ;;
    esac
done < "$MANIFEST_FILE"

if [[ ${#SERVICE_SRC_FILES[@]} -eq 0 ]]; then
    echo "Error: Required section '[service_sources]' is missing or empty in: $MANIFEST_FILE" >&2
    exit 1
fi
if [[ ${#SERVICE_TESTS[@]} -eq 0 ]]; then
    echo "Error: Required section '[service_tests]' is missing or empty in: $MANIFEST_FILE" >&2
    exit 1
fi
if [[ ${#UI_SRC_FILES[@]} -eq 0 ]]; then
    echo "Error: Required section '[ui_sources]' is missing or empty in: $MANIFEST_FILE" >&2
    exit 1
fi
if [[ ${#UI_TESTS[@]} -eq 0 ]]; then
    echo "Error: Required section '[ui_tests]' is missing or empty in: $MANIFEST_FILE" >&2
    exit 1
fi

TOTAL_SUITES=$(( ${#SERVICE_TESTS[@]} + ${#UI_TESTS[@]} ))
TOTAL_STEPS=$(( TOTAL_SUITES + 2 ))

# ==================== PHASE 1: Service & Policy JVM Tests ====================
SERVICE_FILES=()
while IFS= read -r file; do
    SERVICE_FILES+=("$file")
done < <(find "$SCRIPT_DIR/test/stubs" -type f -name '*.java' | sort)

SERVICE_FILES+=(
    "${SERVICE_SRC_FILES[@]}"
    "$SCRIPT_DIR/test/com/nomi/watchmic/TestSupport.java"
    "$SCRIPT_DIR/test/com/nomi/watchmic/ServiceTestSupport.java"
)

for test_name in "${SERVICE_TESTS[@]}"; do
    SERVICE_FILES+=("$SCRIPT_DIR/test/com/nomi/watchmic/${test_name}.java")
done

echo "[1/${TOTAL_STEPS}] Compiling watch-app service & policy JVM tests (JDK --release 8)..."
javac "${JAVAC_FLAGS[@]}" -d "$SERVICE_OUT_DIR" "${SERVICE_FILES[@]}"

STEP=2
for test_name in "${SERVICE_TESTS[@]}"; do
    echo "[${STEP}/${TOTAL_STEPS}] Running ${test_name}..."
    java -cp "$SERVICE_OUT_DIR" "com.nomi.watchmic.${test_name}"
    STEP=$((STEP + 1))
done

# ==================== PHASE 2: UI, Renderer & Geometry JVM Tests ====================
UI_FILES=()
while IFS= read -r file; do
    UI_FILES+=("$file")
done < <(find "$SCRIPT_DIR/test/stubs_ui" -type f -name '*.java' | sort)

UI_FILES+=(
    "${UI_SRC_FILES[@]}"
    "$SCRIPT_DIR/test/com/nomi/watchmic/TestSupport.java"
)

for test_name in "${UI_TESTS[@]}"; do
    UI_FILES+=("$SCRIPT_DIR/test/com/nomi/watchmic/${test_name}.java")
done

echo "[${STEP}/${TOTAL_STEPS}] Compiling watch-app UI & geometry JVM tests (JDK --release 8)..."
javac "${JAVAC_FLAGS[@]}" -d "$UI_OUT_DIR" "${UI_FILES[@]}"
STEP=$((STEP + 1))

for test_name in "${UI_TESTS[@]}"; do
    echo "[${STEP}/${TOTAL_STEPS}] Running ${test_name}..."
    java -cp "$UI_OUT_DIR" "com.nomi.watchmic.${test_name}"
    STEP=$((STEP + 1))
done

echo "ALL ${TOTAL_SUITES} WATCH-APP JVM TEST SUITES PASSED!"
