# Use Cox in a Kotlin app

The Kotlin bridge is experimental. Use a Cox library for pure calculations. Keep controls, state, coroutines, files and Android services in Kotlin. The same library runs in a plain Linux JVM or an Android app. Jetpack Compose support is optional.

## Write a library

Save this module as `beat.cox`. The entry points are ordinary Cox functions, usable from other Cox code and tests. There is no `main` requirement.

```cox
struct Beat { period: float, fast: bool, label: str }

export fn beat(bpm: float) -> Beat {
    assert(bpm >= 30.0 && bpm <= 300.0)
    return Beat(60000.0 / bpm, bpm > 140.0, text(bpm) + " BPM")
}

test "fractional and whole tempos" {
    assert(beat(120.0).period == 500.0)
    assert(beat(62.5).period == 960.0)
}
```

```sh
make
./cox test beat.cox
./cox exports beat.cox
./cox build --target arm64 --export beat beat.cox -o build/beat.o
```

`cox exports` prints the checked JSON interface, including ordered arguments and record fields. The last command emits a relocatable ELF object with the global symbol `cox_export_beat`. The Kotlin generator runs these steps for each target.

## Add it to an Android app

Start with an Android application module that already compiles Kotlin. For Compose helpers, enable the Compose compiler and add the Compose runtime. Build on x86-64 Linux with GNU Make, a C11 compiler, Python 3.10+, Android SDK and the Linux NDK. The [sample app](../compose/README.md) pins working versions.

For example, place the Cox checkout at `tools/cox` relative to your Android project and the module above in `app/src/main/cox/beat.cox`. Append this block to `app/build.gradle`.

```groovy
ext.coxModule = [
    root: rootProject.file('tools/cox'),
    source: file('src/main/cox/beat.cox'),
    packageName: 'example.music',
    module: 'ClockEngine',
    library: 'clockengine',
    compose: true
]
apply from: rootProject.file('tools/cox/bridge/cox.gradle')
```

For Kotlin DSL use the same Gradle script from `app/build.gradle.kts`.

```kotlin
extra["coxModule"] = mapOf(
    "root" to rootProject.file("tools/cox"),
    "source" to file("src/main/cox/beat.cox"),
    "packageName" to "example.music",
    "module" to "ClockEngine",
    "library" to "clockengine",
    "compose" to true
)
apply(from = rootProject.file("tools/cox/bridge/cox.gradle"))
```

Set `android.ndkVersion` or export `ANDROID_NDK_HOME`. The sample uses NDK 28.2.13676358. Use `minSdk` 26 or above. Restrict the application to `arm64-v8a` and `x86_64` with `ndk.abiFilters`. Packaging 32-bit dependencies can otherwise advertise an unsupported ABI. This first Gradle script supports one library per app module, shared between variants. Use `use` inside the Cox entry file to group related sources. By default the script regenerates bindings on each build so that edits to imported files are picked up. For incremental builds set `sourceRoot` to the common ancestor of the entry file and every imported source, as in the sample.

Run `./gradlew :app:generateCoxBindings` to inspect the files under `app/build/generated/cox`. An ordinary `assembleDebug` or `assembleRelease` includes this step, the Kotlin sources, the shared libraries and R8 rules. Use a unique package, module name and native library name for each app dependency.

## Call it from Kotlin

```kotlin
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import example.music.ClockEngine
import example.music.rememberClockEngineBeat

fun beatLabel(bpm: Double): String = ClockEngine.beat(bpm).label

@Composable
fun BeatReadout(bpm: Double) {
    val result = rememberClockEngineBeat(bpm)
    Text(result.label + " · " + result.period + " ms")
}
```

`ClockEngine.beat(120.0)` returns a `ClockEngine.Beat` data class. Its `period` property is a Kotlin `Double` in milliseconds. Cox `float` uses the same 64-bit representation, so the bridge preserves fractional tempos such as `62.5`. The generated `rememberClockEngineBeat` caches the call by its parameters within the current composition. Changing the BPM recalculates the value. This avoids repeating the calculation on unrelated recompositions. Use the ordinary function in event handlers and for background work. Keep these calls short on the UI thread. They are synchronous and have no cancellation or time limit. For expensive calculations use a worker such as `Dispatchers.Default` and expose the result as state.

A Cox module cannot import a Kotlin package, invoke an arbitrary Kotlin callback, subclass an Android class or declare a composable UI directly. The bridge lets Kotlin libraries consume native Cox results. See [MainActivity.kt](../compose/app/src/main/java/dev/cox/pocket/MainActivity.kt) for a working screen with Material 3, local state, copy actions and tap input.

## Use the generator without Gradle

Run from the Cox checkout. Provide a dedicated output directory per library. Start with an empty directory after renaming a library or changing a target. The generator also emits `consumer-rules.pro`, the binding C file and `exports.json`.

```sh
make
python3 bridge/kotlin.py compose/engine/tempo.cox --package dev.cox.pocket \
    --module Tempo --library tempo --compose --out build/android-tempo

# Linux JVM. JAVA_HOME must point to a JDK with JNI headers.
python3 bridge/kotlin.py compose/engine/tempo.cox --package dev.cox.pocket \
    --module Tempo --library tempo --target host --out build/jvm-tempo
```

For `--target host`, the generator uses `cc` by default. Set `CC` to select a compiler or a wrapper with arguments, such as `CC='ccache clang -Wall'`. Quote paths containing spaces within the command. The generator passes arguments directly to the compiler without shell expansion.

For manual Android builds, add the generated `kotlin` and `jniLibs` source directories and include `consumer-rules.pro` in your shrinking configuration. For desktop, compile the generated Kotlin with your code and add `-Djava.library.path=build/jvm-tempo/jniLibs/host` when launching Java. Pass `--target sources` to inspect generated code without an NDK, JDK or linker. Omit `--compose` for a plain Kotlin API.

## Contract and limits

| Cox | Kotlin | Directions |
| --- | --- | --- |
| `int` | `Long` | Input and output, signed 64-bit |
| `float` | `Double` | Input and output, finite IEEE 754 binary64 |
| `bool` | `Boolean` | Input and output |
| `str` | `String` | Input and output, UTF-8, embedded zeros allowed |
| Flat `struct` | Nested `data class` | Output only, 1–63 fields of the four scalar types |

- Export up to 100 arguments per function. Arrays, maps, options and enums may be used inside a function. Convert them to one of the supported public types before returning. The generator checks names that would clash with the generated API. Use conventional Kotlin identifiers and distinct class and method names.
- Kotlin `Double.NaN` and both infinities raise `IllegalArgumentException` before calling the Cox function. This error uses line zero because it occurs at the host boundary. Finite values, including signed zero and subnormals, cross without rounding.
- Cox indexes strings by byte. Kotlin decodes malformed UTF-8 with replacement characters. A split multibyte character or an unpaired surrogate will not round-trip as binary data.
- Each call gets a checked 8,192-slot value stack (64 KiB) plus its argument, result and temporary storage. Standalone executables retain their original stack limit. Independent calls can run on multiple threads. Nested entry from the same thread is unsupported.
- The embedded runtime disables command-line I/O. Checked faults, such as arithmetic overflow and invalid indexing, surface as `IllegalArgumentException` with the Cox line number. Handle expected invalid input before calling or return a status field. The runtime neither validates arbitrary machine code nor isolates untrusted programs.
- Cox emits its own ARM64 and x86-64 instructions. The NDK compiles the JNI adapter and C runtime and links the objects into a native library. Each export gets its own object, so shared private helpers may be duplicated. Use a matching compiler, generator and runtime from the same release. The JSON format stays at ABI 1. A module exporting `float` requires the 0.5 generator and runtime.
- For the lower-level C API, see [embed.h](../src/embed.h) and the [multi-threaded test](../tests/bridge/host.c). Build a `float` argument with `cx_float_arg(62.5)`. Read a scalar result with `cx_float_value(result.value)` or a record field with `cx_float_value(cx_field(result.value, 0))`. Always pass the exact checked signature and call `cx_dispose` after consuming a result. Pass the entry point to `cx_invoke` to set up the value stack and error boundary.

## Verify the boundary

```sh
make test
# Also needs kotlinc on PATH and JAVA_HOME set
sh tests/bridge/run.sh
```

The first suite checks malformed signatures, both ELF machines, native calls and the sample engine. The JVM suite compiles a library and its Kotlin consumers, enables `-Xcheck:jni`, and covers binary64 values and rejected inputs, nested data classes, UTF-8, embedded zeros, checked faults, thread reuse and concurrent calls. An example of a Linux ARM64 cross-check with Zig and QEMU follows.

```sh
COX_ARCH=arm64 COX_RUNNER=qemu-aarch64 \
    CC='zig cc -target aarch64-linux-musl -static' python3 tests/bridge/host.py ./cox
```
