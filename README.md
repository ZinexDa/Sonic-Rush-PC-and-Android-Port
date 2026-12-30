# Sonic Rush Decompilation

An unofficial native port of **Sonic Rush** for Windows x64 and Android. The game runs the decompiled game logic with a combined view of the two DS screens. No emulator is required.

This project is built on **[Wangblows2000's Nintendo DS decompilation](https://github.com/Wangblows2000/Sonic-Rush-Decomp)** and **[Wangblows2000's native Dreamcast port](https://github.com/Wangblows2000/Sonic-Rush-Decomp/tree/dreamcast-port)**.

## Get started

Download the package for your device from [Releases](https://github.com/ZinexDa/Sonic-Rush-PC-and-Android-Port/releases/latest). The GitHub source archive is for developers.

| Platform | Package | Setup |
| --- | --- | --- |
| Windows x64 | `SonicRush-Windows-x64.zip` | Extract the entire ZIP to a writable folder. Open `sonicrush-launcher.exe`. Keep the supporting files and `vs` folder beside it. The launcher uses the [WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/). |
| Android 5.0+ on ARM | `SonicRush-Android.apk` | Install the APK and open Sonic Rush. The package includes both arm64-v8a and armeabi-v7a. OpenGL ES 2.0 is required. |

**Bring your own game.** The packages do not include a ROM or a playable copy of the game. Import an unmodified dump of your European Nintendo DS cartridge. US, Japanese and patched ROMs are not supported.

| Supported ROM | Expected value |
| --- | --- |
| Game code and revision | `ASCP`, revision 0 |
| Size | 67,108,864 bytes (64 MiB) |
| SHA-1 | `52e5024efcf7617a820fa23789b37e5168c3c4fc` |

1. Choose **Import .NDS** and select the file. Leave the launcher open while it converts the data locally. The first import can take several minutes.
2. If you already have a converted `disc` directory, use **Game Data → Select Folder** instead. Select the directory containing `data.pak`, `player` and `music`.
3. Choose **Play**. Both release packages include the original menu artwork and font from the first launch. Importing your game unlocks **Play**. Existing converted folders work without a new import.

**Upgrading from a development APK?** Export your save before uninstalling. Android may require you to remove a debug build before installing a release signed with a different key. Uninstalling removes the app's private saves and imported data. Keep your exported save and ROM outside the app's folders.

## Controls and audio

On Windows, open **Options → Keyboard**. Select a slot and press a physical key. Assign up to three keys to each game action. Changes save automatically. Choose **Defaults** to restore the original layout. Launcher navigation and controller bindings stay fixed. While the game is running, select **Close Game → Close** in the launcher to exit that session.

| Action | Default keyboard | Controller |
| --- | --- | --- |
| Navigate the launcher | Arrow keys | D-pad or left stick |
| Select / go back in launcher | Enter / Esc | A or Start / B or Back |
| Move in game | Arrow keys or WASD | D-pad or left stick |
| Jump, trick or confirm | Z, Space, J | A |
| Jump, trick or cancel | C, L | B |
| Boost | X, Left Shift, K | X |
| Alternate boost | V, I | Y |
| Left shoulder | Q, U | LB or LT |
| Air action or grind trick | E, O | RB or RT |
| Start / pause | Enter | Start |
| Return to launcher | Esc (fixed) | Hold Select / Back for 1.5 seconds |

Both launchers support controller navigation. System file pickers follow the operating system's controls. See the [controller guide](platform/controllerdb/README.md) for button layouts, custom SDL mappings and troubleshooting.

On Android, open **Options → Edit Controls** to move the D-pad and buttons, adjust size and change opacity (with separate layouts for landscape and portrait). Changes save automatically. When a controller is detected, the enabled touch overlay hides until the last controller disconnects.

On both platforms, open **Options → Audio** to set **Music** and **SFX** independently from 0% (mute) to 100% (original volume). Choose **Apply** on Windows; Android saves changes automatically. The new levels take effect the next time you launch the game. In-game volume settings still apply.

## Move a save between devices

Close the game on both devices. Open **Options → Save Data → Export Save** on the source device, copy the `.sav` to the other device, then choose **Import Save**. Repeat in the opposite direction to bring progress back. Transfer is manual. Settings, mods and game data stay on each device.

Use a save exported by this port. The launchers validate the 8,012-byte format before importing. **Backup Save** keeps one local backup. Importing different progress backs up a valid current save. **Restore Backup** swaps the two copies. Export separate files for additional backups.

## Mods

Choose **Mods → + ZIP** or **+ Folder**. The launcher extracts ZIPs automatically. Turn the new mod **On** and start the game. Higher entries take priority when two mods replace the same file. **Play Without Mods** bypasses the list until you switch it off. Both modes share the same save.

The Windows ZIP includes `examples/Leaf-Storm.zip`, a small stage-start example. The [example source](platform/mods/example) and [mod format guide](MODS.md) describe file replacements. Use mods built for this port. DS ROM patches are a different format.

## Roadmap

### Released in v1.1.0

- [x] **Widescreen, camera & HUD options** — Expand regular stages to Auto, 16:9, 16:10 or 21:9, choose Adaptive/DS/Center camera modes with independent Stage and Boss Zoom, and customize HUD scale, placement (`Classic` / `Edges`) and visibility (`Full` / `Minimal` / `Hidden`).
- [x] **Dual-screen mode** — Choose **Side by Side** or **Stacked** in **Options → Display** for ordinary stages.
- [x] **Seamless Portrait Mode (Android)** — Rotate your device to portrait during gameplay for a single continuous `2:3` zero-gap vertical view with its own portrait touch layout and live orientation switching without restarting.
- [x] **Up to 120 FPS & accurate 60 Hz pacing** — Smooth 120 FPS geometry interpolation on high-refresh displays while keeping simulation, audio and the stage timer locked to exact 60 Hz cadence.
- [x] **Gamepad remapping** — Reassign controller buttons on Windows and Android in **Options → Gamepad**.
- [x] **Bug fixes & quality of life** — Auto-saving Android options, Dead Line widescreen background seam fix, and `StageRestart` camera/water state resets fixing Mirage Road exploding platforms and Water Palace drowning camera lock.

### Planned for future releases

- [ ] **Graphics settings** — Adjust internal resolution, texture filtering and VSync.
- [ ] **Mod profiles** — Save and switch between sets of enabled mods and their load orders.
- [ ] **Further performance and compatibility** — Continue improving compatibility and reducing memory use on older Android devices.

Plans may change as development progresses and players share feedback.

## Reporting issues

After reproducing the problem, exit the game and use **Options → Export Logs**. Review the text before sharing it. Include the port version, OS, device or GPU, stage, enabled mods and steps to reproduce. For timing issues include the display refresh rate. For rendering issues include a screenshot. Please leave ROMs, extracted data, signing files and personal saves out of reports.

## Building from source

See [BUILDING.md](BUILDING.md) for dependencies, clean builds, icon generation, tests and release packaging. The repository includes the native runtime used by this port. The complete DS and Dreamcast development trees are available upstream.

## Credits

- **Wangblows2000 and contributors** — [Sonic Rush DS decompilation](https://github.com/Wangblows2000/Sonic-Rush-Decomp) and [Dreamcast port](https://github.com/Wangblows2000/Sonic-Rush-Decomp/tree/dreamcast-port). The PC and Android ports use the native game runtime and conversion work from the Dreamcast branch.
- **Sonic Team and Dimps** — original Nintendo DS game, published by SEGA in 2005. The optional launcher icon is the DS banner icon from the game.
- [SDL2](https://github.com/libsdl-org/SDL/tree/SDL2), [SDL GameControllerDB](platform/controllerdb/LICENSE), [zlib](https://zlib.net/), [Tauri](https://tauri.app/) and [Press Start 2P](platform/launcher/web/launcher/OFL.txt) — platform libraries, controller profiles and launcher typeface.

This independent fan project is unaffiliated with SEGA, Sonic Team and Dimps. Sonic Rush and its original artwork, characters and music belong to their respective owners.
