# Relay · 3D model replacement

Relay is a courier robot with an amber helmet, a dark visor, turquoise lights and a wheel with moving rim segments. The mod replaces both of Sonic's 3D forms. Portraits, labels, life icons, audio, physics, animations and Blaze's models stay unchanged.

[Mod guide](../../../../MODS.md) · [DS compatibility](../../../../MODDING_SOURCES.md) · [Generator](relay.py) · [DCM writer](dcm.py) · [Pose test](check_poses.c)

## Build and install

Run this command from the repository root with Python 3.10 or newer. The generator uses only the standard library. It reads no ROM, original models or animations. Generate a new ZIP after cloning, as Git ignores the build directory.

```powershell
python platform/mods/examples/relay/relay.py
```

Install `build/dist/Relay.zip` with **Mods → + ZIP**, enable **Relay - Courier Robot**, and turn off **Play Without Mods**. Select Sonic in Leaf Storm. To update an installed copy, first remove it from the mod manager. The [mod guide](../../../../MODS.md) explains priority.

The ZIP contains exactly three files.

```text
mod.ini
disc/player/son.dcm
disc/player/son_ball.dcm
```

The game still uses your imported `disc` folder. Relay leaves the starting stage unchanged. For quick tests enable [Leaf Storm](../../example) separately, then disable it afterward.

## How the example works

- [relay.py](relay.py) defines the joint hierarchy, bind pose and geometry. `body` creates the standing form and `wheel` builds the rolling form. `pod` takes the center and half-extents along local axes. `shell` builds a surface from cross sections. Edit the color constants near the top of the file to change the palette.
- [dcm.py](dcm.py) writes a subset of DCM1 v2 using one opaque material, vertex colors, baked highlights and double-sided faces. There are no textures or blended weights. Each joint has one matrix palette entry and each vertex follows one joint. Use slightly overlapping pieces around hinges.
- [model_format.h](../../../../dreamcast/dreamcast/game/model/model_format.h) defines the little-endian binary structures. The header takes 148 bytes, each joint 64 bytes and each vertex 32 bytes. Offsets start at the beginning of the file. The engine uses row vectors, so multiply the local matrix by the parent's model-space matrix to compute a joint's model-space matrix.
- [dcp_model.c](../../../../dreamcast/dreamcast/game/player/dcp_model.c) maps player states to clip indices and switches models. In these game data, `son.dca` addresses transforms by joint index. Changing the hierarchy or numbering can break animation. The bind pose also affects clips that use BIND channels.
- The base game supplies `son.dcv` and `animtab.bin`. Relay keeps geometry visible with `vis_node = 0xFFFF`. It omits the original visibility masks for eye and hand variants. The pose test covers skeletal animation.
- The loader requests `/cd/player/son.dcm` and `/cd/player/son_ball.dcm`. Replace the `/cd/` prefix with `disc/` inside a mod. Check both paths using `--trace-mods` on PC. The message `player model: ok` alone cannot confirm that the optional rolling form loaded.

### Joints and local axes

| Form | Indices | Role |
| --- | --- | --- |
| Body, 36 joints | 11, 23, 27 | Pelvis, torso, helmet. The head faces −X with +Y up |
| Body | 12–14, 16–18 | Thigh, shin and foot on each side. Limbs extend along +X and toes point along the foot's +Z |
| Body | 24–26, 28–30 | Upper arm, forearm and hand. Hand axes mirror each other |
| Wheel, 21 joints | 4 | Hub |
| Wheel | 5–20 | Moving rim segments |

Keep unused indices so the original clips still address the right joints. Joint names do not affect matching.

## Test the mod

Follow the [build guide](../../../../BUILDING.md) and import game data into `build/disc`. For a different folder pass its absolute path as `-DSR_TEST_DISC=...`. CTest uses a temporary directory, an isolated installation and a separate save.

```powershell
cmake -S . -B build/pc -DBUILD_TESTING=ON
cmake --build build/pc --target sonicrush srdc_mod_cli relay_poses
ctest --test-dir build/pc -R mod_relay -V
```

The [mod_relay test](../../tests/test_relay.py) builds the ZIP, checks entries and CRCs, installs through the CLI, compares extracted bytes, runs the pose test and toggles the mod. It checks both resource paths in the trace and compares frame 85. On Android, import the same ZIP, toggle it, reopen the menu, then run and jump with A. Disable Relay and start the game again. If something goes wrong, choose **Options → Export Logs**.

Test one unpacked installation directly with the following command.

```powershell
.\build\pc\relay_poses.exe build/disc/player mods/relay/disc/player
```

Use trusted local files only. The pose test compares parent indices, samples clips on both models, checks joint matrices within 0.00001, verifies finite vertex coordinates and looks for motion in each clip. A custom bind pose is allowed. Check clipping and shading visually.

## Reference results

The original Relay 1.0.0 test ZIP was 42,875 bytes with SHA-256 `718913a96a826cac20dcdc610890871026f657d7f4e2259935c2bce8aaff37e8`. Other zlib versions can produce different compressed bytes.

| Check | Result |
| --- | --- |
| Body | 75 clips and 4,569 frames with matching joint matrices |
| Wheel | 5 clips and 212 frames with matching joint matrices |
| Excluded clip | `blz_screw` targets a different seven-joint Blaze model |
| Windows x64, RTX 4060 | Installed with `srdc_mod_cli` and traced both paths. Ran Relay alone to frame 1,840 in a window. Separate `--auto-pad` runs covered running and jumping |
| Xiaomi 14, Adreno 750 | Imported through the Android ZIP picker and launched normally. Two files with no conflicts. Switched off, on, launched, then switched off |
| Frame comparison | Frames 85, 170 and 420 without input. Movement was checked separately. The Android test used the same ZIP and a stage selection mod |
| Xiaomi save | Checksum unchanged |

Visual checks covered the Leaf Storm opening and part of the demo. The automated pose test covered all 80 applicable clips.
