# L001 Token Lab

Created by RavenFrostStudios. This Android demo runs the repository's tiny
transformer offline with its L001 tokenizer and CPU forward pass. It predicts one
token from up to six space-separated words. The app supports ARM64 phones on
Android 8.0 (API 26) or later. There is also an x86-64 build option for emulators.

## Build

Install JDK 17 or 21 and, using the Android SDK Manager, install Platform 35,
Build Tools 34.0.0, platform-tools, NDK 27.0.12077973 and CMake 3.22.1. The
wrapper pins Gradle 8.9 and its SHA-256. The project uses Android Gradle Plugin
8.7.3 and Kotlin 2.0.21. Point `ANDROID_HOME` at the SDK. The host-side commands
use Bash, GNU coreutils, GCC and the C++20 compiler used by the L001 tests.

From the repository root:

```bash
mkdir -p build/android-demo
run_dir="$(mktemp -d "$PWD/build/android-demo/run-XXXXXXXX")"
env -u L001_TEST_COMPILER bash tests/build_compiler.sh "$run_dir/l001c"
"$run_dir/l001c" build examples/tiny_transformer --cc gcc --release \
    --tensor-backend cpu -o "$run_dir/transformer"
"$run_dir/transformer" train "$run_dir/weights.json" > "$run_dir/training.log"
bash examples/android_token_demo/host-test.sh "$run_dir/l001c" \
    "$run_dir/transformer" "$run_dir/weights.json" "$run_dir/bridge"
cd examples/android_token_demo
bash ./gradlew -Pl001ModelInput="$run_dir/bridge" :app:assembleDebug :app:assembleDebugAndroidTest
```

The host check emits and tests the same C that goes into Android. Gradle reads the
generated C and frozen checkpoint from `l001ModelInput`. It does not train weights.
On a separate Windows build host, copy the `bridge/generated` and `bridge/assets`
directories, verify their hashes, and use `gradlew.bat` with the absolute path to
the transferred model input. For an x86-64 emulator, include `-Pl001Abi=x86_64`.
Each build uses one ABI.

## Try it on a phone

1. Copy `app/build/outputs/apk/debug/app-debug.apk` to the phone and install it.
   With USB debugging and adb available, you can use `adb install path/to/app-debug.apk`.
2. With a fresh install, switch on airplane mode and turn off Wi-Fi before opening
   **L001 Token Lab**. On first use the app checks and installs the bundled checkpoint
   in its private directory.
3. Enter each prompt and tap **Predict**.

| Prompt | Expected result |
| --- | --- |
| `the` | cat (ID 2) |
| `the cat the` | mat (ID 4) |
| `the cat the mat and took` | nap (ID 7) |
| Empty or spaces only | Enter a prompt to get a prediction. |
| `the cat the mat and took nap` | Use six words or fewer. |

Test a valid prompt again after the errors. With one selected device attached,
run the JNI instrumentation tests with
`bash ./gradlew -Pl001ModelInput="$run_dir/bridge" :app:connectedDebugAndroidTest`.
Use the same ABI setting as the APK build. Record the handset model, Android API,
APK/checkpoint SHA-256 and the results you see.

The generated L001 entry adapter is private to this demo. The bridge serializes
calls because the generated adapter uses process-wide argument state. Native code
copies the scoped result before the L001 callback returns. Kotlin handles the
screen, asset copy and worker thread.
