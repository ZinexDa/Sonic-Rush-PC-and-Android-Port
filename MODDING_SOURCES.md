# Sonic Rush mod compatibility

The launcher installs [port mods](MODS.md) from a folder or a ZIP. Look for `mod.ini` next to a `disc/` directory of converted resources, optionally inside a single outer folder. Choose **Mods → + ZIP** to extract the mod automatically. Repacking a ROM patch or a save file as a ZIP will not convert it to a port mod.

## GameBanana

These examples come from the [Nintendo DS section](https://gamebanana.com/games/8715). The file links expose the archive listings under `_aArchiveFileTree`. This comparison uses public descriptions and file listings only. The third-party downloads were never run.

| Submission | Files | How it works |
| --- | --- | --- |
| [Sonic Rush EX](https://gamebanana.com/mods/761164) | [ZIP with README.txt and Sonic Rush EX.bps](https://gamebanana.com/apiv11/File/1954378) | The new character and moves come as a DS ROM hack. The package lacks a standalone model for this port. |
| [Russian translation](https://gamebanana.com/mods/441313) | RAR archives containing `.xdelta` patches for [v1](https://gamebanana.com/apiv11/File/1041803) and [v2](https://gamebanana.com/apiv11/File/1041804) | Both versions patch the DS image. The resource loader does not apply binary patches. |
| [82% Save file](https://gamebanana.com/mods/426580) | [RAR with a .dsv save](https://gamebanana.com/apiv11/File/933048) | The mod manager cannot install saves. |
| [Stomp](https://gamebanana.com/scripts/13625), [Air Boost](https://gamebanana.com/scripts/13623), [Transformable Super Sonic & Burning Blaze](https://gamebanana.com/scripts/13603), [Single Screen](https://gamebanana.com/scripts/13530) | Action Replay codes | The native game has no Action Replay interpreter. |

Check the **Game** field on each submission. For instance, [Sonic Rush Model](https://gamebanana.com/mods/583505) targets Unleashed Recompiled.

## GitHub

- [SonicRushAP 0.2.3](https://github.com/BlastSlimey/SonicRushAP/releases/tag/0.2.3) ships `sonic_rush.apworld` for Archipelago and requires that environment.
- [sonic-rush-tools](https://github.com/BLiNXthetimesweeperGOD/sonic-rush-tools) helps inspect DS maps and NARC containers.
- [apicula](https://github.com/scurest/apicula#compatibility) documents Nintendo DS formats including `.nsbmd` models, `.nsbtx` textures and `.nsbca` joint animations. The [Sonic Rush discussion](https://github.com/scurest/apicula/issues/31) covers files with multiple animation clips. A glTF or COLLADA export still needs conversion for this port.

## Model replacements

The [model converter](platform/importer/conv_models.c) produces DCM1 v2 models and DCA1 v1 animations. The [binary format](dreamcast/dreamcast/game/model/model_format.h) defines matrix order and joint indices. Keep the same indices and hierarchy to reuse the original animation clips. Matching bone names alone is insufficient.

The [player loader](dreamcast/dreamcast/game/player/dcp_model.c) switches between two forms for each character. Sonic uses `disc/player/son.dcm` and `disc/player/son_ball.dcm`. Blaze uses `disc/player/blz.dcm` and `disc/player/blz_spin.dcm`. Replacing only the main model leaves the original alternate form visible. Keep the shared `son.dca`, `son.dcv` and `animtab.bin` in the base game when testing skeletal compatibility. See [Relay](platform/mods/examples/relay/README.md) for a working example.
