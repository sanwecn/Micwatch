#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MANIFEST_FILE="$SCRIPT_DIR/rnnoise-sources.txt"

if [[ ! -f "$MANIFEST_FILE" ]]; then
    echo "Error: RNNoise source manifest not found: $MANIFEST_FILE" >&2
    exit 1
fi

RNNOISE_FILES=()
while IFS= read -r line || [[ -n "$line" ]]; do
    line="${line%$'\r'}"
    line="${line#"${line%%[![:space:]]*}"}"
    line="${line%"${line##*[![:space:]]}"}"
    if [[ -z "$line" || "$line" == \#* ]]; then
        continue
    fi
    RNNOISE_FILES+=("$line")
done < "$MANIFEST_FILE"

if [[ ${#RNNOISE_FILES[@]} -eq 0 ]]; then
    echo "Error: RNNoise source manifest is empty: $MANIFEST_FILE" >&2
    exit 1
fi

TMP_BASE="${TMPDIR:-/tmp}"
TMP_DIR="$(mktemp -d "${TMP_BASE%/}/micwatch-native-tests.XXXXXX")"
cleanup() {
    rm -rf "$TMP_DIR"
}
trap cleanup EXIT

RN_DIR="$SCRIPT_DIR/third_party/rnnoise"
RN_INC="$RN_DIR/include"
RN_SRC="$RN_DIR/src"
RN_OBJ_DIR="$TMP_DIR/rnnoise_objs"
RN_LIB="$TMP_DIR/librnnoise.a"
mkdir -p "$RN_OBJ_DIR"

RN_OBJS=()
for csrc in "${RNNOISE_FILES[@]}"; do
    src_path="$RN_SRC/$csrc"
    if [[ ! -f "$src_path" ]]; then
        echo "Error: RNNoise source file not found: $src_path" >&2
        exit 1
    fi
    obj_path="$RN_OBJ_DIR/${csrc%.c}.o"
    gcc -std=gnu99 -O2 -D_USE_MATH_DEFINES \
        -I"$RN_INC" -I"$RN_SRC" \
        -c "$src_path" -o "$obj_path"
    RN_OBJS+=("$obj_path")
done

ar rcs "$RN_LIB" "${RN_OBJS[@]}"

TEST_FILES=()
while IFS= read -r test_file; do
    TEST_FILES+=("$test_file")
done < <(find "$SCRIPT_DIR/tests" -maxdepth 1 -type f -name '*_test.cpp' | LC_ALL=C sort)

if [[ ${#TEST_FILES[@]} -eq 0 ]]; then
    echo "Error: No native C++20 unit tests found in: $SCRIPT_DIR/tests" >&2
    exit 1
fi

for src in "${TEST_FILES[@]}"; do
    name="$(basename "$src" .cpp)"
    out_bin="$TMP_DIR/$name"
    echo "=== Building and running $name ==="
    g++ -std=c++20 -O2 -Wall -Wextra -Werror -pthread \
        -I"$RN_INC" "$src" "$RN_LIB" -o "$out_bin"
    "$out_bin"
done

echo "ALL ${#TEST_FILES[@]} NATIVE C++20 UNIT TEST SUITES PASSED!"
