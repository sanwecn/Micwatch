# AGENTS.md

## Watch App JVM Unit Tests

The watch app includes standalone JVM unit tests (`BatteryPercentTest` and `AudioBridgeServiceTeardownTest`) under `watch-app/test/`. They compile against minimal Android stubs in `watch-app/test/stubs/` using `javac --release 8 -encoding UTF-8` and require only a JDK (no Android SDK or `android.jar`).

### Linux / macOS

```bash
./watch-app/test.sh
```

### Windows (PowerShell)

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/test.ps1
```

Both scripts clean `watch-app/build/test-classes`, compile the stubs, `Mode.java`, `Protocol.java`, `AudioBridgeService.java`, and test classes, and run `com.nomi.watchmic.BatteryPercentTest` and `com.nomi.watchmic.AudioBridgeServiceTeardownTest` in strict mode.
