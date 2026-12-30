# Sonic Rush Decompilation

## First launch on Windows

1. Extract the entire Windows ZIP to a folder you can write to. Keep the executables, DLLs, `gamecontrollerdb.txt` and `vs` folder together.
2. Open **sonicrush-launcher.exe**. The launcher requires Microsoft Edge WebView2 Runtime.
3. Choose how to load your game data.
   - **IMPORT .NDS** converts your own unmodified 64 MiB European Sonic Rush ROM (ASCP, revision 0). Each import creates a separate data folder.
   - **GAME DATA → SELECT FOLDER** uses an existing `disc` folder containing `data.pak`, `player/physics.bin` and `music/streams.txt`.
4. Select **PLAY**. To quit, press **Esc** in game or select **CLOSE GAME → CLOSE** in the launcher that started the session.

## Move your progress between PC and Android

1. Close the game on both devices. On the source device, open **OPTIONS → SAVE DATA → EXPORT SAVE**. Choose a new `.sav` file.
2. Copy the exported file to the other device. On that device, open **OPTIONS → SAVE DATA → IMPORT SAVE** and select the copy.
3. Confirm the import and select **PLAY**. Follow the same steps in reverse to bring your progress back.

Transfers are manual. Only the game save moves. Mods and launcher settings stay on each device. The launchers check the 8,012-byte save image, signature, rotating record pairs and checksums before importing it.

**BACKUP SAVE** keeps one local copy. Importing a different save also backs up your previous progress. **RESTORE BACKUP** swaps the backup with your current progress, so you can undo a restore. To keep multiple versions, use **EXPORT SAVE** with different file names.

On Windows the local backup is `sonicrush.sav.bak`. If your current save is damaged, importing or restoring preserves it as `sonicrush-damaged-*.sav` and leaves the backup in place. If a swap is interrupted, look for `sonicrush-previous-*.sav` beside the game save.

While a game or save transfer is active, other Windows launchers show **SAVE IN USE**. This also covers a game opened directly or left running after closing its launcher. A custom `--save` path has its own lock. Windows releases each lock when the process exits. The empty `.lock` files can stay in place.

## Try a mod

Open **MODS → + ZIP** and select `examples/Leaf-Storm.zip`. The launcher extracts it automatically. For an unpacked mod, use **+ FOLDER** and select its folder.

New mods start disabled. Switch **Leaf Storm** to **ON**, leave **PLAY WITHOUT MODS** off, press **Esc**, then choose **PLAY**. The game should start directly in Leaf Storm Act 1. Disable the sample to restore the usual opening.

When two enabled mods replace the same file, **the higher mod wins**. Use the up and down buttons to change priority. Other files still load. Changes apply on the next launch. To update a mod, remove its installed copy with **×**, install the new version and enable it.

If a mod causes trouble, switch **MODS → PLAY WITHOUT MODS** on and return to **PLAY**. While the footer says **MODS OFF**, the game skips all mods on every launch. Switch it off to use your selected mods and load order again. **Both modes share the same save.** Use **OPTIONS → SAVE DATA → BACKUP SAVE** before testing mods and use trusted sources.

## Reporting a problem

After a glitch, close the game and choose **OPTIONS → EXPORT LOGS**. Pick a new .txt file in the save dialog. The launcher saves the latest and previous game logs (when available), platform, launcher version, current mod IDs, versions and load order. The game rotates its logs on startup, so export soon after reproducing the problem.

The launcher saves the report locally. Review the text before sharing it. For graphics issues, include a screenshot and describe the stage and actions leading up to the glitch.

## Controllers

Use the D-pad or left stick to navigate. **A** or **Start** selects. **B** or **Back** returns. In **Mods**, use left and right to select a row action. **LB / RB** changes the priority of the selected enabled mod and **Y** refreshes the list. Windows file dialogs still use their standard controls.

In the game, use the D-pad or left stick to move. By default **A** jumps, **X** boosts, **B** performs tricks and **Start** pauses. The bumpers and triggers operate L and R. Hold **Select / Back** for 1.5 seconds to return to the launcher.

Open **OPTIONS → GAMEPAD** on either device. Choose a physical button, then the action you want. A, B, X and Y refer to the bottom, right, left and top positions. The menu shows a swap when the original action needs another button. You can assign a spare bumper or trigger independently. Use **DEFAULTS** to restore all nine buttons.

This layout applies to both controllers in the game. Movement, the quit shortcut and launcher navigation stay fixed. Use only buttons your controller has. On both Windows and Android, edits save immediately.

The game and launcher load the included [SDL GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) and then the optional `gamecontrollerdb.user.txt` next to the executables. Place your own SDL2 mappings with the `platform:Windows,` field in the user file and restart both programs. If a controller triggers two actions, check for a second virtual controller from a remapping utility. For troubleshooting choose **Options → Export Logs** after playing.

## Display

Open **OPTIONS → DISPLAY**. On Windows, use Left and Right to adjust a setting, or select a row to cycle forward. Changes save automatically and apply the next time you start the game. **DEFAULTS** resets the screen layout, frame rate, camera and HUD, keeping your controls and audio.

- **WIDESCREEN** shows more of a regular stage. Choose **AUTO** to follow the window up to 21:9, or choose **16:9**, **16:10** or **21:9**. **OFF** keeps the original 4:3 layout.
- **DUAL SCREEN** shows both DS views **SIDE BY SIDE** or **STACKED** in regular stages. It takes priority over Widescreen. Set Dual Screen to **OFF** to return to the saved single-screen layout. Both settings start off.
- **CAMERA** offers **ADAPTIVE**, **DS** and **CENTER** modes. Higher **STAGE ZOOM** values show more of the level (1.00× to 2.00×, default 1.25×). **BOSS ZOOM** has a separate range of 1.00× to 1.25× for supported fights.
- **HUD** adjusts the size and placement of stage counters independently of the camera. **CLASSIC** keeps counters in the central 4:3 area and **EDGES** moves them to the sides. Choose **FULL**, **MINIMAL** for rings and boost, or **HIDDEN**. Required prompts and boss health remain visible.
- **120 FPS** enables experimental high frame rate rendering while game logic stays at 60 Hz. Actual frame rate depends on the device and display. It starts off.

On Android, **FILL SCREEN** stretches the classic single view, and rotating your device to portrait during regular stages switches seamlessly to a single continuous `2:3` vertical view with its own portrait touch layout. Changes in Android Options save automatically.

## Keyboard and audio

Open **OPTIONS → KEYBOARD** and select a slot to assign a physical key. Each action has room for three keys and needs at least one. Press Esc to cancel, use **CLEAR** to free an extra slot, or choose **DEFAULTS** to restore the layout. The launcher offers to swap or move an assigned key when possible. Changes save automatically and apply to the next session. Esc always exits gameplay. Keyboard edits leave launcher and gamepad controls unchanged.

Use **OPTIONS → AUDIO** to set **MUSIC** and **SFX** from 0% to 100% independently. Select **APPLY** to save for the next game. At 100% the original in-game levels apply.

| Where | Controls |
| --- | --- |
| Launcher | Arrow keys to navigate, Enter to select, Esc to go back or exit |
| Mods | Shift + ↑ or ↓ to move an enabled mod, F5 to refresh |
| Move | Arrows or WASD |
| A · Jump / trick / confirm | Z, Space, J |
| B · Jump / trick / cancel | C, L |
| X · Boost | X, Left Shift, K |
| Y · Alternate boost | V, I |
| L · Left shoulder | Q, U |
| R · Air action / grind trick | E, O |
| Start / pause | Enter |
| Quit game | Esc |

## Files and compatibility

The launcher keeps `launcher.json` (game data folder, keyboard and gamepad bindings, display settings, audio levels and **PLAY WITHOUT MODS** setting), `imports/`, `sonicrush.sav` and `mods/` beside the launcher. Enabled IDs are listed in `mods/enabled.txt`, highest priority first.

Each mod needs a UTF-8 `mod.ini` and a `disc/` folder with replacements in the port's converted formats. Put both at the ZIP root or inside one enclosing folder. The sample's `disc/debug/start.txt` contains `0` followed by a newline.

```ini
[Mod]
Format=1
Id=leaf-storm
Name=Leaf Storm
Version=1.0
Description=Start directly in Leaf Storm Act 1.
```

Use a unique ID of up to 63 lowercase English letters, digits, dots, hyphens or underscores, starting with a letter or digit. Mod packages cannot include ROM patches, saves, DLLs or raw DS assets.

Use one unencrypted ZIP32 per mod, stored or deflated. Limits are 512 MiB each for the archive and extracted contents, 128 MiB per file, 8,192 entries including folders and 32 levels deep. The launcher supports up to 256 mods and 65,536 indexed files.

## Credits

Based on the [Sonic Rush decompilation](https://github.com/Wangblows2000/Sonic-Rush-Decomp) and [Dreamcast port](https://github.com/Wangblows2000/Sonic-Rush-Decomp/tree/dreamcast-port) by Wangblows2000 and contributors. Original game and banner artwork by Sonic Team, Dimps and SEGA. This is an unofficial fan project.
