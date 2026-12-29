# Repository Guidelines

## Watch App JVM Unit Tests

The watch app includes standalone JVM unit tests under `watch-app/test/` (`BatteryPercentTest` and `AudioBridgeServiceTeardownTest`) backed by minimal Android stubs in `watch-app/test/stubs/`. They compile and run on any JDK (8+) without `android.jar` or `aapt2`.

### Linux / macOS

```bash
bash watch-app/test.sh
```

(Or `./watch-app/test.sh` directly.)

### Windows (PowerShell)

```powershell
powershell -ExecutionPolicy Bypass -File watch-app/test.ps1
```

### Notes

- Both runners clean and compile into `watch-app/build/test-classes` (gitignored) using `javac --release 8 -encoding UTF-8`, then execute `com.nomi.watchmic.BatteryPercentTest` and `com.nomi.watchmic.AudioBridgeServiceTeardownTest`.
- Production APK builds (`watch-app/build.ps1`) compile only `watch-app/src/` and `watch-app/build/gen/`, so `watch-app/test/stubs/` never enters `classes.dex` or `NomiWatchMic.apk`.
