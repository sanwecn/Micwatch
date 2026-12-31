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

for section_count in \
    "service_sources:${#SERVICE_SRC_FILES[@]}" \
    "service_tests:${#SERVICE_TESTS[@]}" \
    "ui_sources:${#UI_SRC_FILES[@]}" \
    "ui_tests:${#UI_TESTS[@]}"; do
    section="${section_count%%:*}"
    count="${section_count#*:}"
    if [[ "$count" -eq 0 ]]; then
        echo "Error: Required section '[$section]' is missing or empty in: $MANIFEST_FILE" >&2
        exit 1
    fi
done

TEST_DIR="$SCRIPT_DIR/test"
DISCOVERED_TEST_FILES=()
while IFS= read -r file; do
    [[ -n "$file" ]] && DISCOVERED_TEST_FILES+=("${file#"$TEST_DIR/"}")
done < <(
    find "$TEST_DIR" \
        \( -path "$TEST_DIR/stubs" -o -path "$TEST_DIR/stubs_ui" \) -prune \
        -o -type f -name '*Test.java' -print \
        | LC_ALL=C sort
)

MANIFEST_TEST_FILES=()
for test_name in "${SERVICE_TESTS[@]}" "${UI_TESTS[@]}"; do
    normalized_name="${test_name//\\//}"
    MANIFEST_TEST_FILES+=("com/nomi/watchmic/${normalized_name}.java")
done

DUPLICATE_TESTS=()
while IFS= read -r dup; do
    [[ -n "$dup" ]] && DUPLICATE_TESTS+=("$dup")
done < <(printf '%s\n' "${MANIFEST_TEST_FILES[@]}" | LC_ALL=C sort | LC_ALL=C uniq -d)

MISSING_TESTS=()
while IFS= read -r rel_path; do
    if [[ -n "$rel_path" && ! -f "$TEST_DIR/$rel_path" ]]; then
        MISSING_TESTS+=("$rel_path")
    fi
done < <(printf '%s\n' "${MANIFEST_TEST_FILES[@]}" | LC_ALL=C sort -u)

UNREGISTERED_TESTS=()
if [[ "${#DISCOVERED_TEST_FILES[@]}" -gt 0 ]]; then
    while IFS= read -r rel_path; do
        [[ -n "$rel_path" ]] && UNREGISTERED_TESTS+=("$rel_path")
    done < <(
        LC_ALL=C comm -23 \
            <(printf '%s\n' "${DISCOVERED_TEST_FILES[@]}" | LC_ALL=C sort -u) \
            <(printf '%s\n' "${MANIFEST_TEST_FILES[@]}" | LC_ALL=C sort -u)
    )
fi

if [[ "${#UNREGISTERED_TESTS[@]}" -gt 0 || "${#DUPLICATE_TESTS[@]}" -gt 0 || "${#MISSING_TESTS[@]}" -gt 0 ]]; then
    echo "Error: Watch-app test manifest completeness check failed ($MANIFEST_FILE):" >&2
    if [[ "${#UNREGISTERED_TESTS[@]}" -gt 0 ]]; then
        echo "  Unregistered *Test.java file(s) not listed in test-manifest.txt:" >&2
        for rel_path in "${UNREGISTERED_TESTS[@]}"; do
            echo "    - test/${rel_path}" >&2
        done
    fi
    if [[ "${#DUPLICATE_TESTS[@]}" -gt 0 ]]; then
        echo "  Duplicate test entries in test-manifest.txt:" >&2
        for rel_path in "${DUPLICATE_TESTS[@]}"; do
            echo "    - test/${rel_path}" >&2
        done
    fi
    if [[ "${#MISSING_TESTS[@]}" -gt 0 ]]; then
        echo "  Missing test file(s) listed in test-manifest.txt:" >&2
        for rel_path in "${MISSING_TESTS[@]}"; do
            echo "    - test/${rel_path}" >&2
        done
    fi
    exit 1
fi

TOTAL_SUITES=$(( ${#SERVICE_TESTS[@]} + ${#UI_TESTS[@]} ))
TOTAL_STEPS=$(( TOTAL_SUITES + 2 ))

run_test_phase() {
    local stub_dir="$1"
    local out_dir="$2"
    local phase_label="$3"
    local src_count="$4"
    shift 4

    local src_files=("${@:1:$src_count}")
    shift "$src_count"
    local test_names=("$@")

    local java_files=()
    local file
    while IFS= read -r file; do
        java_files+=("$file")
    done < <(find "$stub_dir" -type f -name '*.java' | sort)

    java_files+=(
        "${src_files[@]}"
        "$SCRIPT_DIR/test/com/nomi/watchmic/TestSupport.java"
    )

    local test_name
    for test_name in "${test_names[@]}"; do
        java_files+=("$SCRIPT_DIR/test/com/nomi/watchmic/${test_name}.java")
    done

    echo "[${STEP}/${TOTAL_STEPS}] Compiling ${phase_label} (JDK --release 8)..."
    javac "${JAVAC_FLAGS[@]}" -d "$out_dir" "${java_files[@]}"
    STEP=$((STEP + 1))

    for test_name in "${test_names[@]}"; do
        echo "[${STEP}/${TOTAL_STEPS}] Running ${test_name}..."
        java -cp "$out_dir" "com.nomi.watchmic.${test_name}"
        STEP=$((STEP + 1))
    done
}

STEP=1

# ==================== PHASE 1: Service & Policy JVM Tests ====================
run_test_phase \
    "$SCRIPT_DIR/test/stubs" \
    "$SERVICE_OUT_DIR" \
    "watch-app service & policy JVM tests" \
    "${#SERVICE_SRC_FILES[@]}" \
    "${SERVICE_SRC_FILES[@]}" \
    "${SERVICE_TESTS[@]}"

# ==================== PHASE 2: UI, Renderer & Geometry JVM Tests ====================
run_test_phase \
    "$SCRIPT_DIR/test/stubs_ui" \
    "$UI_OUT_DIR" \
    "watch-app UI & geometry JVM tests" \
    "${#UI_SRC_FILES[@]}" \
    "${UI_SRC_FILES[@]}" \
    "${UI_TESTS[@]}"

echo "ALL ${TOTAL_SUITES} WATCH-APP JVM TEST SUITES PASSED!"
