# Sonic Rush mod guide

## Install and play

Follow the [setup guide](README.md) to import an unmodified European Sonic Rush cartridge dump (ASCP revision 0) or select an existing converted `disc` directory in **Game Data**. On Windows each import has its own folder under `imports/`. On Android reimporting replaces the converted game resources.

1. Open **Mods** and choose **+ ZIP** for a package or **+ Folder** for a single unpacked mod. On Android use the system picker. The launcher extracts ZIPs automatically and keeps its own copy. Once installation succeeds, you can move or delete the original.
2. Switch the new mod **On**. New installs start disabled. Selecting the name on Android opens its details and priority controls. On PC selecting the name toggles the mod.
3. If two mods change the same file, **the one higher in the list wins**. Move the preferred mod up. The **Overridden** count tells you how many files lose to higher entries. The remaining files still load.
4. Go back and choose **Play**. To run without mods, enable **Mods → Play Without Mods**. The launcher remembers this across sessions and displays **Mods Off**. Turn it off to restore the same selection and order.

On Windows, use the arrows, Enter and Esc to navigate, F5 to refresh, and Shift + ↑ or ↓ to change priority. Changes take effect at the next launch. Close the game before modifying files. All modes use the same save, so use **Options → Save Data → Backup Save** before experimenting.

Removal requires confirmation and only affects copies installed by the manager. To update a mod with the same ID, remove the installed copy, install the new one and enable it again. Remove manually copied folders yourself. The `mods/` directory sits beside `launcher.json` on Windows or beside `disc` in Android app storage.

## Report a problem

After a crash or slowdown, open **Options → Export Logs** and save a new `.txt` file. Review it before sharing. The launcher sends nothing automatically. For rendering problems, include a screenshot, stage name and reproduction steps.

Reports include platform details, mod settings and up to two recent game sessions of up to 512 KiB each. Starting another session rotates out the oldest log. Android also includes touch settings, display parameters and the last available exit reason. The report excludes ROMs, saves and the phone's system log.

Game logs include scene names, graphics and audio settings, shader failures and periodic OpenGL checks. Roughly every 300 frames the game reports average FPS, frame times in milliseconds (p50, p95, p99 and maximum), counts over 25 and 50 ms, and mean buffer swap time. Background pauses are excluded. Android adds peak resident memory and accumulated CPU time. These measurements cover the game loop and cannot measure display latency.

## Compatible downloads

Use **version 1 resource mods** with replacements in the converted formats under `disc/`. See the [GameBanana and GitHub examples](MODDING_SOURCES.md) to identify DS patches, save files and tools. The manager uses a directory, `mod.ini` and load order similar to the [RSDK setup](https://github.com/RSDKModding/RSDK-Modding-Wiki/blob/master/docs/Guides/RSDKv5/Decompilation/ModSetup.md). It cannot load RSDK mods, raw DS assets, emulator scripts, DLLs, IPS/BPS/xdelta ROM patches or saves. Extract RAR or 7z archives with a separate tool, then select the compatible mod folder. The launcher installs local packages only and does not run mod code.

## Create a mod

Start with the [Leaf Storm example](platform/mods/example). It takes the player directly to Act 1 and contains no ROM data. Place `mod.ini` and `disc/` directly at the archive root or together in one enclosing folder.

```text
leaf-storm/
  mod.ini
  disc/
    debug/
      start.txt
```

```ini
[Mod]
Format=1
Id=leaf-storm
Name=Leaf Storm
Version=1.0
Author=Example
Description=Start directly in Leaf Storm Act 1.
```

For a 3D replacement, [Relay](platform/mods/examples/relay/README.md) changes both of Sonic's forms while preserving the original animations. Run `python platform/mods/examples/relay/relay.py` from the repository root to generate `build/dist/Relay.zip`. The same ZIP works on Windows and Android. It includes no ROM, animations, executable code or stage override.

### Manifest and paths

Save `mod.ini` as UTF-8, up to 8 KiB. Give the mod a stable unique `Id` of up to 63 lowercase ASCII letters, digits, periods, hyphens or underscores, starting with a letter or digit. Windows device names and `enabled.txt` are reserved. Use a single line per value. Name and Author each allow 127 bytes, Version 63 bytes and Description 511 bytes. The root also accepts a TXT or Markdown README, a LICENSE and PNG/JPEG images. Put the replacement files inside `disc/`.

| Mod file | Purpose |
| --- | --- |
| `disc/debug/start.txt` | Stage number from 0 to 25 followed by a newline |
| `disc/debug/chara.txt` | Character for direct start, 0 or 1 followed by a newline |
| `disc/player/physics.bin` | Two physics tables, exactly 96 bytes |
| `disc/player/son.dcm` | Sonic's main model, 36 joints |
| `disc/player/son_ball.dcm` | Sonic's rolling model, 21 joints |
| `disc/player/blz.dcm`, `disc/player/blz_spin.dcm` | Blaze's two models |
| `disc/stages/z11/level.bin` | Converted level |
| `disc/sprites/act__ac_itm_ring/palettes.bin` | Ring palettes, overriding the key in both data.pak and the stage package |
| `disc/ui/res/…` | Individual UI resources |
| `disc/music/streams.txt` | Audio stream table |

Reuse the internal paths exactly. SPAK archives store hashed names. Find the original paths in `platform/importer/conv_*.c` and game loader calls. Replace individual keys. The loader cannot mount entire `.pak` files. Check `resource_allowed` in [mod_package.c](platform/mods/mod_package.c) for allowed directories and extensions. Both platforms compare resource paths without ASCII case sensitivity. Spell `mod.ini` and `disc` in lowercase.

### Limits

Use one unencrypted ZIP32 archive with stored or deflated entries. The compressed archive and extracted data each have a 512 MiB limit. Each file can be up to 128 MiB. A package can have up to 8,192 entries including directories and 32 levels of nesting. Installation uses a temporary folder and checks CRCs, paths and duplicate names. Links, absolute paths and traversal via `..` are rejected. The catalog allows 256 mods and 65,536 indexed files. Only install mods from sources you trust. Package checks cannot guarantee that every binary asset is valid.

## Runtime and command line

At startup the engine builds a read-only index. It resolves `/cd/…` requests before checking `data.pak`, `objects/stageNN.pak` or loose files. Base data stays intact. The file `mods/enabled.txt` lists one ID per line in descending priority. A corrupt order file makes the game fall back to base data. The catalog flags invalid packages and duplicate IDs. Reset the order to disable all mods.

- The [C API](platform/mods/mods.h) handles the catalog, installation, priority, removal and path lookup.
- The [Android bridge](platform/android/app/src/main/kotlin/com/sonicrush/port/ModManagerBridge.kt) uses JNI and the Storage Access Framework. File operations run on a background thread.
- The [Rust backend](platform/launcher/src-tauri/src/backend.rs) calls the same C operations through `srdc_mod_cli`. The `list-json` command returns the catalog for the launcher. The WebView receives metadata through IPC.

```powershell
.\build\pc\srdc_mod_cli.exe install platform/mods/example
.\build\pc\srdc_mod_cli.exe enable leaf-storm
.\build\pc\srdc_mod_cli.exe list
.\build\pc\srdc_mod_cli.exe resolve /cd/debug/start.txt
.\build\pc\sonicrush.exe --data build/disc --mods mods --trace-mods
.\build\pc\srdc_mod_cli.exe disable leaf-storm
.\build\pc\srdc_mod_cli.exe remove leaf-storm
```

Use `order first second` to replace the entire enabled list. An empty `order` disables all mods. Specify `--mods PATH` before a command to select a different catalog. A directly launched game uses `mods` under its working directory by default. Use `--no-mods` to bypass it.

See [BUILDING.md](BUILDING.md) for dependencies, clean builds and packaging. Configure CMake with `-DSR_TEST_DISC=...` to run game tests with imported data and isolated saves. Always package from a clean checkout, as local art exports can be embedded by the build even when Git ignores them.
