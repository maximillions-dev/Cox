# Cox Tempo

<img src="tempo.png" alt="Cox Tempo at 120 BPM, showing note durations from 500 to 62.5 milliseconds" width="280">

Tap a beat to measure its tempo, then copy the duration of a quarter, eighth, sixteenth or thirty-second note. The app calculates straight, dotted and triplet timings. It uses taps and a monotonic clock. It needs no microphone, network service or account. Values are in milliseconds.

## How it works

- [tempo.cox](engine/tempo.cox) owns tempo measurement, adjustment, interval history, outlier handling and note lengths. It uses integer arithmetic down to tenths of a millisecond.
- [MainActivity.kt](app/src/main/java/dev/cox/pocket/MainActivity.kt) draws the Material 3 controls and handles Android input, haptics, copy and preferences. It calls `Tempo.tap` and `Tempo.adjust` on events and `rememberTempoDelays` from composition.
- [app/build.gradle](app/build.gradle) configures a [reusable Gradle script](../bridge/cox.gradle). The build generates the Kotlin object, record classes and adapters directly from Cox function signatures. The app ships the compiled engine for both 64-bit Android ABIs. [Use this bridge in another project](../docs/kotlin.md).

## Run from source

Use x86-64 Linux, a JDK (17 or 21), Make, a C11 compiler, Python 3.10+, Android SDK platform 35, build-tools 35.0.0 and NDK 28.2.13676358. Set `ANDROID_HOME` to the SDK directory. The wrapper pins Gradle 8.10.2 and verifies its distribution checksum. A first build downloads Android and Kotlin dependencies.

```sh
# From the repository root
make
./cox test compose/engine/tempo.cox
cd compose
./gradlew :app:assembleDebug
# With adb connected to your test device
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

Android 8.0 or newer with arm64-v8a or x86_64 is required. The package is `dev.cox.pocket`. The downloaded demo APK is signed with a separate test key. A locally signed version of this same package needs a matching key for an in-place update. Use a debug application ID suffix to keep both installed. The separate Cox Bench app uses another package ID.

For a minimized build run `./gradlew :app:assembleRelease` and sign the unsigned output with your own key. Signing keys and local SDK paths are excluded from the project. The Gradle wrapper's license and notices are in [gradle/wrapper](gradle/wrapper).

## Try it

1. Use reset. At 120 BPM, Straight should show 500, 250, 125 and 62.5 ms.
2. Choose Dotted. The quarter should change to 750 ms. Triplet should give 333.3 ms. Tap a tile to copy only its number.
3. Tap the dial around twice per second. The first tap starts the count. Each following tap updates the reading. Gaps below 200 ms are ignored. Gaps over two seconds start another sequence. Timing is limited to 30–300 BPM.
4. Use + or − to adjust by one BPM. Reopen the app to check that tempo and rhythm persist. Reset restores 120 BPM and Straight.

History uses up to eight intervals. The calculation drops the longest and shortest once there are at least five. This is a timing utility. It does not play audio or measure application performance.
