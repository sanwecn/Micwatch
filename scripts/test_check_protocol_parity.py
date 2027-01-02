"""Unit tests for scripts/check_protocol_parity.py."""

from __future__ import annotations

import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import check_protocol_parity  # noqa: E402


def _cpp_protocol_fixture(
    *,
    type_sensor_live: str = "0x0B",
    header_len: str = "10",
    baro_base_hpa: str | None = "800.0",
    extra_const: str = "",
) -> str:
    baro_line = (
        f"constexpr double SENSOR_LIVE_BARO_BASE_HPA = {baro_base_hpa};\n"
        if baro_base_hpa is not None
        else ""
    )
    return (
        "#pragma once\n"
        "#include <cstddef>\n"
        "#include <cstdint>\n"
        "namespace nomi {\n"
        'constexpr const char* USB_SOCKET_NAME = "nomi_watchmic_usb";\n'
        "constexpr uint16_t ADB_SERVER_PORT = 5037;\n"
        "constexpr uint8_t TYPE_MIC_AUDIO = 0x01;\n"
        f"constexpr uint8_t TYPE_SENSOR_LIVE = {type_sensor_live};\n"
        f"{baro_line}"
        f"constexpr size_t WIFI_CRYPTO_HEADER_LEN = {header_len};\n"
        "constexpr size_t WIFI_CRYPTO_INNER_HEADER_LEN = 5;\n"
        "constexpr size_t WIFI_CRYPTO_TAG_LEN = 16;\n"
        "constexpr size_t WIFI_CRYPTO_MIN_PACKET_LEN =\n"
        "    WIFI_CRYPTO_HEADER_LEN + WIFI_CRYPTO_INNER_HEADER_LEN + WIFI_CRYPTO_TAG_LEN;\n"
        "constexpr uint64_t WIFI_CRYPTO_MAX_COUNTER = 0xFFFFFF00ULL;\n"
        f"{extra_const}"
        "constexpr float kMicClipThreshold = 0.99f;\n"
        "inline void helper() { constexpr int LOCAL_IGNORED = 42; (void)LOCAL_IGNORED; }\n"
        "} // namespace nomi\n"
    )


def _java_protocol_fixture(
    *,
    type_sensor_live: str = "0x0B",
    header_len: str = "10",
    baro_base_hpa: str | None = "800.0",
    extra_const: str = "",
) -> str:
    baro_line = (
        f"    public static final double SENSOR_LIVE_BARO_BASE_HPA = {baro_base_hpa};\n"
        if baro_base_hpa is not None
        else ""
    )
    return (
        "package com.nomi.watchmic;\n"
        "import java.util.UUID;\n"
        "public final class Protocol {\n"
        '    public static final String USB_SOCKET_NAME = "nomi_watchmic_usb";\n'
        "    public static final int USB_SHELL_UID = 2000;\n"
        '    public static final UUID BT_SPP_UUID = UUID.fromString("00001101-0000-1000-8000-00805F9B34FB");\n'
        "    public static final byte TYPE_MIC_AUDIO = 0x01;\n"
        f"    public static final byte TYPE_SENSOR_LIVE = {type_sensor_live};\n"
        f"{baro_line}"
        f"    public static final int WIFI_CRYPTO_HEADER_LEN = {header_len};\n"
        "    public static final int WIFI_CRYPTO_INNER_HEADER_LEN = 5;\n"
        "    public static final int WIFI_CRYPTO_TAG_LEN = 16;\n"
        "    public static final int WIFI_CRYPTO_MIN_PACKET_LEN =\n"
        "            WIFI_CRYPTO_HEADER_LEN + WIFI_CRYPTO_INNER_HEADER_LEN + WIFI_CRYPTO_TAG_LEN;\n"
        "    public static final long WIFI_CRYPTO_MAX_COUNTER = 0xFFFFFF00L;\n"
        "    public static final int SR_USB = 48000;\n"
        "    public static final int SR_WIFI = 16000;\n"
        "    public static final int SR_BT = 16000;\n"
        "    public static final int USB_FRAME_MS = 10;\n"
        "    public static final int WIRELESS_FRAME_MS = 20;\n"
        f"{extra_const}"
        "    public static final class Nested { public final int x = 1; }\n"
        "}\n"
    )


def _cpp_wifi_crypto_fixture(
    *,
    hs_version: str = "v2",
    hs_w2p: str = "NOMI_HS_W2P_V1",
    info_w2p_key: str = "nomi-wifi-aes256gcm-w2p-key-v1",
    iterations: str = "100000u",
    pair_code_min_len: str = "6",
    replay_window_size: str = "64ULL",
    duplicate_w2p_literal: bool = False,
    scattered_v2_snippet: str = "",
    both_expr: str = "type == TYPE_MIC_AUDIO || type == TYPE_SPK_AUDIO || type == TYPE_CTRL || type == TYPE_HEARTBEAT",
    p2w_expr: str = "type == TYPE_DESK_ALERT || type == TYPE_ACOUSTIC_CMD",
    w2p_expr: str = "type == TYPE_TELEMETRY || type == TYPE_PRESENCE_WAKE || type == TYPE_DOOR_EVENT || type == TYPE_SENSOR_LIVE",
) -> str:
    dup = (
        'inline void dup() { static constexpr char kDup[] = "NOMI_HS_W2P_V1"; (void)kDup; }\n'
        if duplicate_w2p_literal
        else ""
    )
    return (
        "namespace nomi {\n"
        "inline bool isValidWifiPacketType(uint8_t type, bool watchToPc) {\n"
        f"    if ({both_expr}) {{\n"
        "        return true;\n"
        "    }\n"
        f"    if (!watchToPc) return {p2w_expr};\n"
        f"    return {w2p_expr};\n"
        "}\n"
        f'inline constexpr char WIFI_HANDSHAKE_VERSION[] = "{hs_version}";\n'
        f'inline constexpr char WIFI_HS_LABEL_W2P[] = "{hs_w2p}";\n'
        'inline constexpr char WIFI_HS_LABEL_P2W[] = "NOMI_HS_P2W_V1";\n'
        'inline constexpr char WIFI_HS_LABEL_PAIR[] = "NOMI_HS_PAIR_V1";\n'
        f'inline constexpr char WIFI_INFO_W2P_KEY[] = "{info_w2p_key}";\n'
        'inline constexpr char WIFI_INFO_P2W_KEY[] = "nomi-wifi-aes256gcm-p2w-key-v1";\n'
        'inline constexpr char WIFI_INFO_W2P_IV[] = "nomi-wifi-aes256gcm-w2p-iv-v1";\n'
        'inline constexpr char WIFI_INFO_P2W_IV[] = "nomi-wifi-aes256gcm-p2w-iv-v1";\n'
        'inline constexpr char WIFI_PAIR_CODE_SALT[] = "NomiWatchMic-WiFi-PairCode-v1";\n'
        f"inline constexpr uint32_t WIFI_PAIR_CODE_ITERATIONS = {iterations};\n"
        f"inline constexpr size_t WIFI_PAIR_CODE_MIN_LEN = {pair_code_min_len};\n"
        f"inline constexpr uint64_t WIFI_REPLAY_WINDOW_SIZE = {replay_window_size};\n"
        f"{dup}"
        f"{scattered_v2_snippet}"
        "} // namespace nomi\n"
    )


def _java_wifi_crypto_fixture(
    *,
    hs_version: str = "v2",
    hs_w2p: str = "NOMI_HS_W2P_V1",
    info_w2p_key: str = "nomi-wifi-aes256gcm-w2p-key-v1",
    iterations: str = "100_000",
    pair_code_min_len: str = "6",
    replay_window_size: str = "64L",
    both_expr: str = "type == Protocol.TYPE_MIC_AUDIO || type == Protocol.TYPE_SPK_AUDIO || type == Protocol.TYPE_CTRL || type == Protocol.TYPE_HEARTBEAT",
    p2w_expr: str = "type == Protocol.TYPE_DESK_ALERT || type == Protocol.TYPE_ACOUSTIC_CMD",
    w2p_expr: str = "type == Protocol.TYPE_TELEMETRY || type == Protocol.TYPE_PRESENCE_WAKE || type == Protocol.TYPE_DOOR_EVENT || type == Protocol.TYPE_SENSOR_LIVE",
) -> str:
    return (
        "package com.nomi.watchmic;\n"
        "public final class WifiCrypto {\n"
        f'    private static final String HANDSHAKE_VERSION = "{hs_version}";\n'
        f'    private static final byte[] HS_LABEL_W2P = "{hs_w2p}".getBytes(StandardCharsets.US_ASCII);\n'
        '    private static final byte[] HS_LABEL_P2W = "NOMI_HS_P2W_V1".getBytes(StandardCharsets.US_ASCII);\n'
        '    private static final byte[] HS_LABEL_PAIR = "NOMI_HS_PAIR_V1".getBytes(StandardCharsets.US_ASCII);\n'
        f'    private static final byte[] INFO_W2P_KEY = "{info_w2p_key}".getBytes(StandardCharsets.US_ASCII);\n'
        '    private static final byte[] INFO_P2W_KEY = "nomi-wifi-aes256gcm-p2w-key-v1".getBytes(StandardCharsets.US_ASCII);\n'
        '    private static final byte[] INFO_W2P_IV = "nomi-wifi-aes256gcm-w2p-iv-v1".getBytes(StandardCharsets.US_ASCII);\n'
        '    private static final byte[] INFO_P2W_IV = "nomi-wifi-aes256gcm-p2w-iv-v1".getBytes(StandardCharsets.US_ASCII);\n'
        '    private static final byte[] PAIR_CODE_SALT = "NomiWatchMic-WiFi-PairCode-v1".getBytes(StandardCharsets.US_ASCII);\n'
        f"    private static final int PAIR_CODE_ITERATIONS = {iterations};\n"
        f"    private static final int PAIR_CODE_MIN_LEN = {pair_code_min_len};\n"
        f"    private static final long REPLAY_WINDOW_SIZE = {replay_window_size};\n"
        "    private static boolean isValidWifiPacketType(byte type, boolean watchToPc) {\n"
        f"        if ({both_expr}) {{\n"
        "            return true;\n"
        "        }\n"
        f"        if (!watchToPc) return {p2w_expr};\n"
        f"        return {w2p_expr};\n"
        "    }\n"
        "}\n"
    )


def _java_mode_fixture(wifi_code: int = 2) -> str:
    return (
        "package com.nomi.watchmic;\n"
        "public enum Mode {\n"
        '    NONE(0, "None", "None"),\n'
        '    USB(1, "USB", "USB"),\n'
        f'    WIFI({wifi_code}, "Wi-Fi", "Wi-Fi"),\n'
        '    WIFI_MIC(3, "Wi-Fi Mic", "Wi-Fi Mic"),\n'
        '    BLUETOOTH(4, "BT", "BT");\n'
        "    public final int wireCode;\n"
        "    Mode(int wireCode, String a, String b) { this.wireCode = wireCode; }\n"
        "}\n"
    )


def _java_bridge_error_fixture(audio_init_code: int = 3) -> str:
    return (
        "package com.nomi.watchmic;\n"
        "public enum BridgeError {\n"
        "    MIC_PERMISSION_DENIED(0, true),\n"
        "    BLUETOOTH_UNAVAILABLE(1, false),\n"
        "    BLUETOOTH_DISABLED(2, true),\n"
        f"    AUDIO_INIT_FAILED({audio_init_code}, true),\n"
        "    NETWORK_BIND_FAILED(4, true);\n"
        "    public final int wireCode;\n"
        "    BridgeError(int wireCode, boolean recoverable) { this.wireCode = wireCode; }\n"
        "}\n"
    )


def _cpp_telemetry_fixture() -> str:
    return (
        "namespace nomi {\n"
        "inline const char* watchModeTelemetryName(uint8_t modeCode) {\n"
        "    switch (modeCode) {\n"
        '    case 1: return "usb";\n'
        '    case 2: return "wifi";\n'
        '    case 3: return "wifi_mic";\n'
        '    case 4: return "bluetooth";\n'
        '    default: return "none";\n'
        "    }\n"
        "}\n"
        "inline const char* watchBridgeErrorName(uint8_t ordinal) {\n"
        "    switch (ordinal) {\n"
        '    case 0: return "MIC_PERMISSION_DENIED";\n'
        '    case 1: return "BLUETOOTH_UNAVAILABLE";\n'
        '    case 2: return "BLUETOOTH_DISABLED";\n'
        '    case 3: return "AUDIO_INIT_FAILED";\n'
        '    case 4: return "NETWORK_BIND_FAILED";\n'
        '    default: return "NONE";\n'
        "    }\n"
        "}\n"
        "} // namespace nomi\n"
    )


def _cpp_room_eq_fixture(
    *,
    marker_hz: str = "4000.0",
    sweep_end_hz: str = "12000.0",
) -> str:
    return (
        "namespace nomi {\n"
        "class RoomSweepCalibrator {\n"
        "public:\n"
        f"    static constexpr double kMarkerHz = {marker_hz};\n"
        "    static constexpr double kMarkerSec = 0.060;\n"
        "    static constexpr double kGapSec = 0.040;\n"
        "    static constexpr double kSweepSec = 0.600;\n"
        "    static constexpr double kSweepStartHz = 250.0;\n"
        f"    static constexpr double kSweepEndHz = {sweep_end_hz};\n"
        "    static constexpr uint64_t kWaitTimeoutMs = 2800ULL;\n"
        "};\n"
        "} // namespace nomi\n"
    )


def _cpp_door_sentinel_fixture(
    *,
    low_pa: str = "5.0f",
    medium_pa: str = "3.2f",
    high_pa: str = "2.0f",
) -> str:
    return (
        "namespace nomi {\n"
        f"constexpr float DOOR_SENSITIVITY_LOW_THRESHOLD_PA = {low_pa};\n"
        f"constexpr float DOOR_SENSITIVITY_MEDIUM_THRESHOLD_PA = {medium_pa};\n"
        f"constexpr float DOOR_SENSITIVITY_HIGH_THRESHOLD_PA = {high_pa};\n"
        "} // namespace nomi\n"
    )


def _java_barometer_door_detector_fixture(
    *,
    low_pa: str = "5.0",
    medium_pa: str = "3.2",
    high_pa: str = "2.0",
) -> str:
    return (
        "package com.nomi.watchmic;\n"
        "public final class BarometerDoorDetector {\n"
        f"    public static final double THRESHOLD_LOW_SENSITIVITY_PA = {low_pa};\n"
        f"    public static final double THRESHOLD_MEDIUM_SENSITIVITY_PA = {medium_pa};\n"
        f"    public static final double THRESHOLD_HIGH_SENSITIVITY_PA = {high_pa};\n"
        "}\n"
    )


def _cpp_door_music_fixture(
    *,
    filename: str | None = "door-alert.audio",
    device_dir: str = "/sdcard/Android/data/com.nomi.watchmic/files",
    device_path_override: str | None = None,
    include_device_path: bool = True,
    use_string_view: bool = False,
    newline: str = "\n",
) -> str:
    lines = ["namespace nomi {"]
    if use_string_view:
        if filename is not None:
            lines.append(
                f'inline constexpr std::string_view kDoorMusicFileName = "{filename}";'
            )
        if include_device_path:
            path_val = (
                device_path_override
                if device_path_override is not None
                else f"{device_dir}/{filename or 'door-alert.audio'}"
            )
            lines.append(
                f'inline constexpr std::string_view kDoorMusicDevicePath = "{path_val}";'
            )
    else:
        lines.append(f'#define NOMI_DOOR_MUSIC_DEVICE_DIR "{device_dir}"')
        if filename is not None:
            lines.append(f'#define NOMI_DOOR_MUSIC_FILE_NAME "{filename}"')
            lines.append(
                "inline constexpr char kDoorMusicFileName[] = NOMI_DOOR_MUSIC_FILE_NAME;"
            )
        if include_device_path:
            if device_path_override is not None:
                lines.append(
                    f'inline constexpr char kDoorMusicDevicePath[] = "{device_path_override}";'
                )
            else:
                lines.append(
                    '#define NOMI_DOOR_MUSIC_DEVICE_PATH NOMI_DOOR_MUSIC_DEVICE_DIR "/" NOMI_DOOR_MUSIC_FILE_NAME'
                )
                lines.append(
                    "inline constexpr char kDoorMusicDevicePath[] = NOMI_DOOR_MUSIC_DEVICE_PATH;"
                )
                lines.append("#undef NOMI_DOOR_MUSIC_DEVICE_PATH")
        if filename is not None:
            lines.append("#undef NOMI_DOOR_MUSIC_FILE_NAME")
        lines.append("#undef NOMI_DOOR_MUSIC_DEVICE_DIR")
    lines.append("} // namespace nomi")
    return newline.join(lines) + newline


def _java_strong_alert_sound_fixture(
    *,
    filename: str | None = "door-alert.audio",
    newline: str = "\n",
) -> str:
    lines = [
        "package com.nomi.watchmic;",
        "final class StrongAlertSound {",
    ]
    if filename is not None:
        lines.append(
            f'    static final String DOOR_ALERT_AUDIO_FILENAME = "{filename}";'
        )
    lines.append("}")
    return newline.join(lines) + newline


def _java_audio_bridge_fixture(
    *,
    use_ordinal: bool = False,
    marker_hz: str = "4000.0",
    sweep_end_hz: str = "12000.0",
) -> str:
    code_line = (
        "        int modeCode = (mode != null) ? mode.ordinal() : 0;\n"
        if use_ordinal
        else "        int modeCode = (mode != null) ? mode.wireCode : Mode.NONE.wireCode;\n"
    )
    return (
        "package com.nomi.watchmic;\n"
        "public class AudioBridgeService {\n"
        "    // Previously used mode.ordinal() and error.ordinal() in comments only\n"
        '    private static final String NOTE = "do not call .ordinal()";\n'
        "    int encode(Mode mode, BridgeError error) {\n"
        f"{code_line}"
        "        return modeCode + error.wireCode;\n"
        "    }\n"
        f"    static final double RIR_SWEEP_MARKER_HZ = {marker_hz};\n"
        "    static final double RIR_SWEEP_MARKER_SEC = 0.060;\n"
        "    static final double RIR_SWEEP_GAP_SEC = 0.040;\n"
        "    static final double RIR_SWEEP_DURATION_SEC = 0.600;\n"
        "    static final double RIR_SWEEP_START_HZ = 250.0;\n"
        f"    static final double RIR_SWEEP_END_HZ = {sweep_end_hz};\n"
        "}\n"
    )


class CheckProtocolParityTests(unittest.TestCase):
    def _write_fixture(
        self,
        tmpdir: str,
        *,
        cpp_protocol: str | None = None,
        java_protocol: str | None = None,
        cpp_wifi_crypto: str | None = None,
        java_wifi_crypto: str | None = None,
        java_mode: str | None = None,
        java_bridge_error: str | None = None,
        cpp_telemetry: str | None = None,
        java_audio_bridge: str | None = None,
        cpp_room_eq: str | None = None,
        cpp_door_sentinel: str | None = None,
        java_barometer_door_detector: str | None = None,
        cpp_door_music: str | None = None,
        java_strong_alert_sound: str | None = None,
    ) -> dict[str, Path]:
        root = Path(tmpdir)
        files = {
            "cpp_protocol": (
                root / "protocol.hpp",
                cpp_protocol or _cpp_protocol_fixture(),
            ),
            "java_protocol": (
                root / "Protocol.java",
                java_protocol or _java_protocol_fixture(),
            ),
            "cpp_wifi_crypto": (
                root / "wifi_crypto.hpp",
                cpp_wifi_crypto or _cpp_wifi_crypto_fixture(),
            ),
            "java_wifi_crypto": (
                root / "WifiCrypto.java",
                java_wifi_crypto or _java_wifi_crypto_fixture(),
            ),
            "java_mode": (root / "Mode.java", java_mode or _java_mode_fixture()),
            "java_bridge_error": (
                root / "BridgeError.java",
                java_bridge_error or _java_bridge_error_fixture(),
            ),
            "cpp_telemetry": (
                root / "telemetry.hpp",
                cpp_telemetry or _cpp_telemetry_fixture(),
            ),
            "java_audio_bridge_service": (
                root / "AudioBridgeService.java",
                java_audio_bridge or _java_audio_bridge_fixture(),
            ),
            "cpp_room_eq": (
                root / "room_eq.hpp",
                cpp_room_eq or _cpp_room_eq_fixture(),
            ),
            "cpp_door_sentinel": (
                root / "door_sentinel.hpp",
                cpp_door_sentinel or _cpp_door_sentinel_fixture(),
            ),
            "java_barometer_door_detector": (
                root / "BarometerDoorDetector.java",
                java_barometer_door_detector or _java_barometer_door_detector_fixture(),
            ),
            "cpp_door_music": (
                root / "door_music.hpp",
                cpp_door_music or _cpp_door_music_fixture(),
            ),
            "java_strong_alert_sound": (
                root / "StrongAlertSound.java",
                java_strong_alert_sound or _java_strong_alert_sound_fixture(),
            ),
        }
        paths: dict[str, Path] = {}
        for key, (path, content) in files.items():
            path.write_text(content, encoding="utf-8")
            paths[key] = path
        return paths

    def _run_cli(self, paths: dict[str, Path]) -> tuple[int, str, str]:
        stdout = io.StringIO()
        stderr = io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = check_protocol_parity.main(
                [
                    "--cpp-protocol",
                    str(paths["cpp_protocol"]),
                    "--java-protocol",
                    str(paths["java_protocol"]),
                    "--cpp-wifi-crypto",
                    str(paths["cpp_wifi_crypto"]),
                    "--java-wifi-crypto",
                    str(paths["java_wifi_crypto"]),
                    "--java-mode",
                    str(paths["java_mode"]),
                    "--java-bridge-error",
                    str(paths["java_bridge_error"]),
                    "--cpp-telemetry",
                    str(paths["cpp_telemetry"]),
                    "--java-audio-bridge-service",
                    str(paths["java_audio_bridge_service"]),
                    "--cpp-room-eq",
                    str(paths["cpp_room_eq"]),
                    "--cpp-door-sentinel",
                    str(paths["cpp_door_sentinel"]),
                    "--java-barometer-door-detector",
                    str(paths["java_barometer_door_detector"]),
                    "--cpp-door-music",
                    str(paths["cpp_door_music"]),
                    "--java-strong-alert-sound",
                    str(paths["java_strong_alert_sound"]),
                ]
            )
        return code, stdout.getvalue(), stderr.getvalue()

    def test_matching_fixture_passes_cli(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(tmpdir)
            code, stdout, stderr = self._run_cli(paths)
            self.assertEqual(code, 0, msg=stderr)
            self.assertIn("Protocol parity OK", stdout)
            self.assertIn("12 Wi-Fi crypto params", stdout)
            self.assertIn("10 packet types across 3 direction rules", stdout)
            self.assertIn("6 RIR sweep params", stdout)
            self.assertIn("3 door sentinel thresholds", stdout)
            self.assertIn("1 door alert audio filename contract", stdout)
            self.assertEqual(stderr, "")

    def test_single_side_protocol_constant_drift_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir, java_protocol=_java_protocol_fixture(type_sensor_live="0x0C")
            )
            _, errors = check_protocol_parity.check_protocol_parity(**paths)
            self.assertEqual(len(errors), 1)
            self.assertIn("TYPE_SENSOR_LIVE", errors[0])
            self.assertIn("11", errors[0])
            self.assertIn("12", errors[0])

    def test_computed_protocol_constant_drift_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir, cpp_protocol=_cpp_protocol_fixture(header_len="12")
            )
            _, errors = check_protocol_parity.check_protocol_parity(**paths)
            joined = "\n".join(errors)
            self.assertIn("WIFI_CRYPTO_HEADER_LEN", joined)
            self.assertIn("WIFI_CRYPTO_MIN_PACKET_LEN", joined)

    def test_unregistered_cpp_orphan_constant_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                cpp_protocol=_cpp_protocol_fixture(
                    extra_const="constexpr uint8_t TYPE_ROGUE = 0x7F;\n"
                ),
            )
            _, errors = check_protocol_parity.check_protocol_parity(**paths)
            self.assertEqual(len(errors), 1)
            self.assertIn(
                "Unregistered C++-only protocol constant 'TYPE_ROGUE'", errors[0]
            )

    def test_unregistered_java_orphan_constant_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                java_protocol=_java_protocol_fixture(
                    extra_const="    public static final byte TYPE_ROGUE = 0x7F;\n"
                ),
            )
            _, errors = check_protocol_parity.check_protocol_parity(**paths)
            self.assertEqual(len(errors), 1)
            self.assertIn(
                "Unregistered Java-only protocol constant 'TYPE_ROGUE'", errors[0]
            )

    def test_wifi_crypto_parameter_mismatch_fails(self) -> None:
        cases = [
            (
                "HS_LABEL_W2P",
                {"cpp_wifi_crypto": _cpp_wifi_crypto_fixture(hs_w2p="NOMI_HS_W2P_V2")},
            ),
            (
                "INFO_W2P_KEY",
                {
                    "java_wifi_crypto": _java_wifi_crypto_fixture(
                        info_w2p_key="nomi-wifi-aes256gcm-w2p-key-v2"
                    )
                },
            ),
            (
                "PAIR_CODE_ITERATIONS",
                {"java_wifi_crypto": _java_wifi_crypto_fixture(iterations="50_000")},
            ),
        ]
        for label, overrides in cases:
            with (
                self.subTest(param=label),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(tmpdir, **overrides)
                _, errors = check_protocol_parity.check_protocol_parity(**paths)
                self.assertTrue(any(label in err for err in errors), msg=errors)

    def test_duplicate_w2p_label_literal_in_cpp_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                cpp_wifi_crypto=_cpp_wifi_crypto_fixture(duplicate_w2p_literal=True),
            )
            _, errors = check_protocol_parity.check_protocol_parity(**paths)
            self.assertEqual(len(errors), 1)
            self.assertIn("NOMI_HS_W2P_V1", errors[0])
            self.assertIn("found 2 occurrences", errors[0])

    def test_wifi_packet_type_whitelist_drift_fails(self) -> None:
        cases = [
            (
                "bidirectional",
                {
                    "java_wifi_crypto": _java_wifi_crypto_fixture(
                        both_expr="type == Protocol.TYPE_MIC_AUDIO || type == Protocol.TYPE_CTRL"
                    )
                },
            ),
            (
                "PC->Watch",
                {
                    "cpp_wifi_crypto": _cpp_wifi_crypto_fixture(
                        p2w_expr="type == TYPE_DESK_ALERT"
                    )
                },
            ),
            (
                "Watch->PC",
                {
                    "java_wifi_crypto": _java_wifi_crypto_fixture(
                        w2p_expr="type == Protocol.TYPE_TELEMETRY"
                    )
                },
            ),
        ]
        for branch_name, overrides in cases:
            with (
                self.subTest(branch=branch_name),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(tmpdir, **overrides)
                _, errors = check_protocol_parity.check_protocol_parity(**paths)
                self.assertEqual(len(errors), 1)
                self.assertIn(branch_name, errors[0])

    def test_wifi_packet_type_unsupported_condition_fails(self) -> None:
        cases = [
            (
                "java_p2w_and_instead_of_or",
                {
                    "java_wifi_crypto": _java_wifi_crypto_fixture(
                        p2w_expr="type == Protocol.TYPE_DESK_ALERT && type == Protocol.TYPE_ACOUSTIC_CMD"
                    )
                },
                "unsupported condition",
            ),
            (
                "cpp_both_and_instead_of_or",
                {
                    "cpp_wifi_crypto": _cpp_wifi_crypto_fixture(
                        both_expr="type == TYPE_MIC_AUDIO && type == TYPE_SPK_AUDIO || type == TYPE_CTRL || type == TYPE_HEARTBEAT"
                    )
                },
                "unsupported condition",
            ),
            (
                "java_w2p_not_equal",
                {
                    "java_wifi_crypto": _java_wifi_crypto_fixture(
                        w2p_expr="type != Protocol.TYPE_TELEMETRY || type == Protocol.TYPE_PRESENCE_WAKE || type == Protocol.TYPE_DOOR_EVENT || type == Protocol.TYPE_SENSOR_LIVE"
                    )
                },
                "unsupported condition",
            ),
            (
                "java_p2w_negated_disjunction",
                {
                    "java_wifi_crypto": _java_wifi_crypto_fixture(
                        p2w_expr="!(type == Protocol.TYPE_DESK_ALERT || type == Protocol.TYPE_ACOUSTIC_CMD)"
                    )
                },
                "unsupported condition",
            ),
            (
                "java_flipped_watch_to_pc_guard",
                {
                    "java_wifi_crypto": _java_wifi_crypto_fixture().replace(
                        "if (!watchToPc)",
                        "if (watchToPc)",
                    )
                },
                "must be '!watchToPc'",
            ),
        ]
        for label, overrides, expected_msg in cases:
            with (
                self.subTest(case=label),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(tmpdir, **overrides)
                with self.assertRaises(ValueError) as ctx:
                    check_protocol_parity.check_protocol_parity(**paths)
                self.assertIn(expected_msg, str(ctx.exception))
                code, stdout, stderr = self._run_cli(paths)
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn(expected_msg, stderr)

    def test_telemetry_mode_wire_code_mismatch_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir, java_mode=_java_mode_fixture(wifi_code=9)
            )
            _, errors = check_protocol_parity.check_protocol_parity(**paths)
            self.assertEqual(len(errors), 1)
            self.assertIn("Telemetry Mode wireCode drift", errors[0])

    def test_telemetry_bridge_error_wire_code_mismatch_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir, java_bridge_error=_java_bridge_error_fixture(audio_init_code=8)
            )
            _, errors = check_protocol_parity.check_protocol_parity(**paths)
            self.assertEqual(len(errors), 1)
            self.assertIn("Telemetry BridgeError wireCode drift", errors[0])

    def test_ordinal_regression_in_audio_bridge_service_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir, java_audio_bridge=_java_audio_bridge_fixture(use_ordinal=True)
            )
            _, errors = check_protocol_parity.check_protocol_parity(**paths)
            self.assertEqual(len(errors), 1)
            self.assertIn("Enum.ordinal()", errors[0])
            self.assertIn("L6", errors[0])

    def test_multiline_ordinal_regression_in_audio_bridge_service_fails(self) -> None:
        cases = [
            (
                "dot_then_newline_ordinal",
                (
                    "package com.nomi.watchmic;\n"
                    "public class AudioBridgeService {\n"
                    "    // comment with mode.ordinal()\n"
                    '    private static final String NOTE = "mode.\\nordinal()";\n'
                    "    int encode(Mode mode, BridgeError error) {\n"
                    "        int modeCode = (mode != null) ? mode.\n"
                    "                ordinal() : 0;\n"
                    "        return modeCode + error.wireCode;\n"
                    "    }\n"
                    "}\n"
                ),
                "L7",
            ),
            (
                "dot_comment_newline_ordinal",
                (
                    "package com.nomi.watchmic;\n"
                    "public class AudioBridgeService {\n"
                    "    // comment\n"
                    '    private static final String NOTE = "safe";\n'
                    "    int encode(Mode mode, BridgeError error) {\n"
                    "        int modeCode = (mode != null) ? mode. // split across comment\n"
                    "                /* block comment */\n"
                    "                ordinal() : 0;\n"
                    "        return modeCode + error.wireCode;\n"
                    "    }\n"
                    "}\n"
                ),
                "L8",
            ),
            (
                "newline_before_dot_ordinal",
                (
                    "package com.nomi.watchmic;\n"
                    "public class AudioBridgeService {\n"
                    "    // comment\n"
                    '    private static final String NOTE = "safe";\n'
                    "    int encode(Mode mode, BridgeError error) {\n"
                    "        int modeCode = (mode != null) ? mode\n"
                    "                .ordinal() : 0;\n"
                    "        return modeCode + error.wireCode;\n"
                    "    }\n"
                    "}\n"
                ),
                "L7",
            ),
        ]
        for label, java_src, expected_line in cases:
            with (
                self.subTest(case=label),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(tmpdir, java_audio_bridge=java_src)
                code, stdout, stderr = self._run_cli(paths)
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn("Enum.ordinal()", stderr)
                self.assertIn(expected_line, stderr)

    def test_rir_sweep_parameter_drift_fails(self) -> None:
        cases = [
            (
                "cpp_marker_hz",
                "RIR_SWEEP_MARKER_HZ",
                {"cpp_room_eq": _cpp_room_eq_fixture(marker_hz="4500.0")},
            ),
            (
                "java_sweep_end_hz",
                "RIR_SWEEP_END_HZ",
                {
                    "java_audio_bridge": _java_audio_bridge_fixture(
                        sweep_end_hz="10000.0"
                    )
                },
            ),
        ]
        for label, expected_name, overrides in cases:
            with (
                self.subTest(case=label),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(tmpdir, **overrides)
                code, stdout, stderr = self._run_cli(paths)
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn(expected_name, stderr)

    def test_door_sentinel_threshold_drift_fails(self) -> None:
        cases = [
            (
                "cpp_medium_pa",
                "MEDIUM_SENSITIVITY_PA",
                {"cpp_door_sentinel": _cpp_door_sentinel_fixture(medium_pa="3.5f")},
            ),
            (
                "java_high_pa",
                "HIGH_SENSITIVITY_PA",
                {
                    "java_barometer_door_detector": _java_barometer_door_detector_fixture(
                        high_pa="1.8"
                    )
                },
            ),
        ]
        for label, expected_name, overrides in cases:
            with (
                self.subTest(case=label),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(tmpdir, **overrides)
                code, stdout, stderr = self._run_cli(paths)
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn(expected_name, stderr)

    def test_baro_base_hpa_offset_drift_and_missing_fails(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir, java_protocol=_java_protocol_fixture(baro_base_hpa="850.0")
            )
            code, stdout, stderr = self._run_cli(paths)
            self.assertEqual(code, 1)
            self.assertEqual(stdout, "")
            self.assertIn("SENSOR_LIVE_BARO_BASE_HPA", stderr)
            self.assertIn("800.0", stderr)
            self.assertIn("850.0", stderr)

        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                cpp_protocol=_cpp_protocol_fixture(baro_base_hpa=None),
                java_protocol=_java_protocol_fixture(baro_base_hpa=None),
            )
            code, stdout, stderr = self._run_cli(paths)
            self.assertEqual(code, 1)
            self.assertEqual(stdout, "")
            self.assertIn(
                "Missing barometer base offset constant 'SENSOR_LIVE_BARO_BASE_HPA'",
                stderr,
            )

    def test_wifi_handshake_version_and_window_drift_fails(self) -> None:
        cases = [
            (
                "HANDSHAKE_VERSION",
                {"cpp_wifi_crypto": _cpp_wifi_crypto_fixture(hs_version="v3")},
            ),
            (
                "PAIR_CODE_MIN_LEN",
                {"java_wifi_crypto": _java_wifi_crypto_fixture(pair_code_min_len="8")},
            ),
            (
                "REPLAY_WINDOW_SIZE",
                {
                    "cpp_wifi_crypto": _cpp_wifi_crypto_fixture(
                        replay_window_size="128ULL"
                    )
                },
            ),
        ]
        for label, overrides in cases:
            with (
                self.subTest(param=label),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(tmpdir, **overrides)
                code, stdout, stderr = self._run_cli(paths)
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn(label, stderr)

    def test_scattered_v2_literal_in_cpp_wifi_crypto_fails(self) -> None:
        cases = [
            (
                "quoted_v2",
                'inline bool bad(const char* p) { return p == std::string("v2"); }\n',
            ),
            ("colon_v2", 'inline const char* bad2() { return ":16:v2:"; }\n'),
        ]
        for label, snippet in cases:
            with (
                self.subTest(case=label),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(
                    tmpdir,
                    cpp_wifi_crypto=_cpp_wifi_crypto_fixture(
                        scattered_v2_snippet=snippet
                    ),
                )
                code, stdout, stderr = self._run_cli(paths)
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn("WIFI_HANDSHAKE_VERSION", stderr)
                self.assertIn("found 2 occurrences", stderr)

    def test_door_music_audio_filename_parity_variants_pass(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            paths = self._write_fixture(
                tmpdir,
                cpp_door_music=_cpp_door_music_fixture(
                    use_string_view=True, newline="\r\n"
                ),
                java_strong_alert_sound=_java_strong_alert_sound_fixture(
                    newline="\r\n"
                ),
            )
            code, stdout, stderr = self._run_cli(paths)
            self.assertEqual(code, 0, msg=stderr)
            self.assertIn("1 door alert audio filename contract", stdout)
            self.assertEqual(stderr, "")

    def test_door_music_audio_filename_drift_fails(self) -> None:
        cases = [
            (
                "cpp_drift",
                {"cpp_door_music": _cpp_door_music_fixture(filename="door-v2.audio")},
                "Door alert audio filename drift",
            ),
            (
                "java_drift",
                {
                    "java_strong_alert_sound": _java_strong_alert_sound_fixture(
                        filename="door-v2.audio"
                    )
                },
                "Door alert audio filename drift",
            ),
            (
                "cpp_path_mismatch",
                {
                    "cpp_door_music": _cpp_door_music_fixture(
                        device_path_override="/sdcard/Android/data/com.nomi.watchmic/files/other.audio"
                    )
                },
                "kDoorMusicDevicePath",
            ),
        ]
        for label, overrides, expected_msg in cases:
            with (
                self.subTest(case=label),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(tmpdir, **overrides)
                code, stdout, stderr = self._run_cli(paths)
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn(expected_msg, stderr)

    def test_door_music_audio_filename_missing_constant_fails(self) -> None:
        cases = [
            (
                "missing_cpp_filename",
                {
                    "cpp_door_music": _cpp_door_music_fixture(
                        filename=None,
                        device_path_override="/sdcard/Android/data/com.nomi.watchmic/files/door-alert.audio",
                    )
                },
                "Missing door music filename constant 'kDoorMusicFileName'",
            ),
            (
                "missing_cpp_device_path",
                {"cpp_door_music": _cpp_door_music_fixture(include_device_path=False)},
                "Missing door music device path constant 'kDoorMusicDevicePath'",
            ),
            (
                "missing_java_filename",
                {
                    "java_strong_alert_sound": _java_strong_alert_sound_fixture(
                        filename=None
                    )
                },
                "Missing door alert audio filename constant 'DOOR_ALERT_AUDIO_FILENAME'",
            ),
        ]
        for label, overrides, expected_msg in cases:
            with (
                self.subTest(case=label),
                tempfile.TemporaryDirectory() as tmpdir,
            ):
                paths = self._write_fixture(tmpdir, **overrides)
                code, stdout, stderr = self._run_cli(paths)
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn(expected_msg, stderr)

    def test_repository_files_are_in_sync(self) -> None:
        stdout = io.StringIO()
        stderr = io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = check_protocol_parity.main([])
        self.assertEqual(code, 0, msg=stderr.getvalue())
        output = stdout.getvalue()
        self.assertIn("Protocol parity OK", output)
        self.assertIn("12 Wi-Fi crypto params", output)
        self.assertIn("6 RIR sweep params", output)
        self.assertIn("3 door sentinel thresholds", output)
        self.assertIn("1 door alert audio filename contract", output)


if __name__ == "__main__":
    unittest.main()
