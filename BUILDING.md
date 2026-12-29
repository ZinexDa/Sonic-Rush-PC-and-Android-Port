# Building the PC and Android ports

Run these commands in PowerShell from the repository root. A clean checkout contains the code, controller profiles, Battle Play input recordings and the open launcher font. No ROM is needed to compile. The source builds use a generic icon until you run the optional export.

## Optional DS icon

If you have a verified European ASCP revision 0 cartridge dump, use Python 3 before configuring CMake and building either launcher.

```powershell
python platform/launcher/tools/prepare-icon.py "D:/games/Sonic Rush.nds"
```

The script checks the ROM and converts the 32×32 DS banner to a multi-resolution Windows ICO, an Android legacy icon and an adaptive icon. The same icon appears in the first-launch menu. The generated files are ignored by Git. The ROM is read only.

The initial screen uses original artwork in `platform/launcher/web/intro`. Run `node platform/launcher/tools/intro.mjs` with Node 22.2 or newer to regenerate these nine images. After import both launchers use `platform/importer/launcher_art.c` to read menu sprites directly from `data.pak` and the bitmap font from `menus/font8.bin`. The Windows launcher calls the packaged importer in the selected folder. Android uses the same code through JNI.

## Windows x64

Install MSYS2 UCRT64 GCC, SDL2 and zlib, CMake 3.18 or later, Ninja, stable Rust with the x64 MSVC toolchain, Visual Studio C++ build tools and WebView2. Install Python 3 for the tests and packaging. In the UCRT64 shell, the native dependencies can be installed with `pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-SDL2 mingw-w64-ucrt-x86_64-zlib`.

```powershell
$env:Path = "C:\msys64\ucrt64\bin;" + $env:Path
cmake -S . -B build/pc -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_EXE_LINKER_FLAGS_RELEASE=-s
cmake --build build/pc --parallel 6
cmake --build build/pc --target sonicrush_launcher --parallel 6
ctest --test-dir build/pc --output-on-failure
cargo test --locked --manifest-path platform/launcher/src-tauri/Cargo.toml --target-dir build/launcher
```

Open `build/pc/sonicrush-launcher.exe`. For the optional game tests, first import a cartridge dump, then configure CMake again with `-DSR_TEST_DISC="D:/path/to/disc"`, rebuild and run CTest. With Node.js and Chrome installed, run `node platform/launcher/tests/controller.mjs` for the launcher navigation tests.

For a public build, set the following before the launcher build to keep local paths out of Rust diagnostics. Adjust the profile prefix if you use a custom Cargo directory.

```powershell
$env:CARGO_ENCODED_RUSTFLAGS = @(
  "--remap-path-prefix=$env:USERPROFILE=/home/builder"
  "--remap-path-prefix=$($env:USERPROFILE.Replace('\','/'))=/home/builder"
  "--remap-path-prefix=$PWD=/src"
  "--remap-path-prefix=$($PWD.Path.Replace('\','/'))=/src"
) -join [char]31
$env:CARGO_PROFILE_RELEASE_STRIP = 'symbols'
cmake --build build/pc --target sonicrush_launcher --parallel 6
```

## Android

Use JDK 17 or 21, Android SDK 35 with Build Tools 35.0.0, NDK 28.2.13676358 and Android CMake 3.22.1. Set `ANDROID_HOME` to your SDK. Extract the [SDL2 2.32.10 source archive](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10) into `build/third_party/SDL2` so that it contains `CMakeLists.txt` and `android-project`. Alternatively pass `-Psdl2SrcDir=D:/path/to/SDL2` to Gradle.

```powershell
Push-Location platform/android
.\gradlew.bat :app:testReleaseUnitTest :app:assembleRelease :app:lintRelease
Pop-Location
```

Gradle stages SDL's Java sources under the app build directory. For SDL 2.32.10 it registers the USB receiver through AndroidX with `RECEIVER_NOT_EXPORTED`. The external SDL checkout stays unchanged. The app uses system gamepad input and audio playback. The lint exceptions in `app/lint.xml` cover only SDL's optional recording, haptics, direct Steam Controller BLE support and API 26 handlers. Review those exceptions when changing SDL or enabling these features.

Gradle outputs an unsigned APK. Keep the release keystore and all credentials outside the checkout. Use the same signing key for updates and increment `versionCode` for each new release. The examples assume that `RUSH_KEYSTORE` and `RUSH_ALIAS` identify your private keystore and alias. Let the signing tool prompt for passwords.

```powershell
$tools = Join-Path $env:ANDROID_HOME 'build-tools/35.0.0'
$apk = 'platform/android/app/build/outputs/apk/release/app-release-unsigned.apk'
& "$tools/zipalign.exe" -f -P 16 4 $apk build/aligned.apk
& "$tools/apksigner.bat" sign --ks $env:RUSH_KEYSTORE --ks-key-alias $env:RUSH_ALIAS --out build/signed.apk build/aligned.apk
& "$tools/apksigner.bat" verify --verbose --print-certs build/signed.apk
& "$tools/zipalign.exe" -c -P 16 4 build/signed.apk
```

## Package a release

Build from a fresh checkout. Git ignores local art exports, but Tauri embeds its frontend directory and Gradle copies local launcher resources. Run the optional DS icon export **only** if you intend to include the banner. The launchers load menu backgrounds and the logo from the player's imported data. The separate `launcher_art` target exports extra images and a font for private development and is unnecessary for release builds.

```powershell
python tools/package_release.py --apk build/signed.apk
```

The script stages the two packages and `SHA256SUMS.txt` in `build/release`. It expects SDL2 and zlib license files under `C:/msys64/ucrt64/share/licenses`. Use `--licenses` to select another location. The Windows package uses a fixed list of executables and data files. Keep Cargo and the Windows build cache available. The packager reads the locked runtime dependencies offline to generate `licenses/ThirdPartyNotices.txt`. The Android build includes its library notices under `assets/licenses/`. The APK is checked and copied without changes. Verify the certificate against a trusted previous build and test both packages on clean installs before publishing. Keep the whole build tree, personal saves, logs and ROMs out of source distributions.
