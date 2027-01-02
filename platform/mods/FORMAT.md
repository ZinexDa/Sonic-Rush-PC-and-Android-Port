# Sonic Rush Mod Package Format (v1 & v2)

A mod package is a folder (or a ZIP archive with an optional single wrapper folder) containing a UTF-8 `mod.ini` (max 8 KiB, optional UTF-8 BOM) and an optional or required `disc/` directory of port-native resource overrides.

## Package Formats

| `Format` | Allowed `mod.ini` sections | `disc/` requirement |
| --- | --- | --- |
| `1` (or omitted) | `[Mod]` only | Required, at least 1 allowed resource file |
| `2` | `[Mod]`, `[SuperForm]`, `[Moveset]`, `[QoL]`, `[Physics]` | Optional if at least one gameplay rule is active |

Any other `Format` value is rejected with `"Unsupported mod format"`.

A Format 2 package without any files in `disc/` is accepted only when at least one gameplay rule is active (`has_gameplay = 1`), meaning at least one of:
- `SuperForm.Enabled`, `Moveset.AirBoost`, `Moveset.HomingRush`, `Moveset.Stomp`, or `QoL.SpecialStageRetry` is `true`, **or**
- `Physics.TopSpeedMult`, `Physics.AccelMult`, or `Physics.JumpMult` is not `100`.

Otherwise the package is rejected with `"No resources in disc/ or gameplay rules in mod.ini"`.

## Syntax Rules

- UTF-8 text, max 8 KiB, no NUL bytes.
- Comments start with `;` or `#` after trimming leading whitespace.
- Section and key names are ASCII case-insensitive.
- Keys before any section header default to `[Mod]`.
- `Format=2` may appear anywhere inside `[Mod]`; validation that gameplay sections require `Format=2` runs after reading the whole file.
- Repeated keys within a section and unknown sections or keys are rejected.
- Values may not contain `\r` or `\t`.
- Booleans accept `true`, `false`, `1`, `0` (case-insensitive).
- Integers must contain ASCII digits only within the specified inclusive range.
- `Trigger` accepts `any` (`0`), `select` (`1`), or `lr` (`2`) (case-insensitive).

## Sections and Keys

### `[Mod]`

| Key | Type / Limits | Default |
| --- | --- | --- |
| `Format` | `1` or `2` | `1` |
| `Id` | `[a-z0-9][a-z0-9._-]{0,62}`, safe filename (required) | — |
| `Name` | UTF-8 string, max 127 bytes | value of `Id` |
| `Author` | UTF-8 string, max 127 bytes | empty |
| `Version` | UTF-8 string, max 63 bytes | empty |
| `Description` | UTF-8 string, max 511 bytes | empty |

### `[SuperForm]` (Format 2)

| Key | Type / Range | Default | Description |
| --- | --- | --- | --- |
| `Enabled` | bool | `false` | Enable Super transformation |
| `RequireClear` | bool | `true` | Require clearing the story/stage first |
| `RingCost` | int `1..999` | `50` | Minimum rings required to transform |
| `RingDrainFrames` | int `15..600` | `60` | Frames between ring drains while transformed |
| `SpeedMult` | int `100..200` | `135` | Speed multiplier (%) in Super form |
| `JumpMult` | int `100..160` | `115` | Jump multiplier (%) in Super form |
| `AllowBosses` | bool | `true` | Allow transforming in boss stages |
| `Invincible` | bool | `true` | Invincibility while transformed |
| `Trigger` | `any` \| `select` \| `lr` | `any` | `any` = Select or L+R, `select` = Select only, `lr` = L+R chord only |

### `[Moveset]` (Format 2)

| Key | Type | Default |
| --- | --- | --- |
| `AirBoost` | bool | `false` |
| `HomingRush` | bool | `false` |
| `Stomp` | bool | `false` |

### `[QoL]` (Format 2)

| Key | Type | Default |
| --- | --- | --- |
| `SpecialStageRetry` | bool | `false` |

### `[Physics]` (Format 2)

| Key | Type / Range | Default |
| --- | --- | --- |
| `TopSpeedMult` | int `50..200` | `100` |
| `AccelMult` | int `50..200` | `100` |
| `JumpMult` | int `50..200` | `100` |

## Priority Merging

Enabled mods are ordered from highest priority (first line of `enabled.txt`) to lowest. For every gameplay field, the **first** enabled Format 2 mod that explicitly sets that key wins. Unset keys fall through to lower-priority mods and finally to the defaults above. After merging, `active` is `1` if any gameplay rule is active in the merged result.

## Example (Gameplay-Only Format 2 Mod)

```ini
[Mod]
Format=2
Id=super-sonic-rush
Name=Super Sonic in Stages
Author=Example
Version=1.0.0
Description=Enables Super form with a 35 ring requirement and Air Boost.

[SuperForm]
Enabled=true
RequireClear=false
RingCost=35
Trigger=lr

[Moveset]
AirBoost=true
```

## CLI Diagnostics

`srdc_mod_cli`:
- `list-json` includes `"format"` (`1` or `2`) and `"gameplay"` (`true`/`false`) for each entry.
- `gameplay` prints the merged `SrModGameplay` configuration as JSON:
  ```json
  {"active":false,"super_enabled":false,"super_require_clear":true,"super_ring_cost":50,"super_ring_drain":60,"super_speed_mult":135,"super_jump_mult":115,"super_allow_bosses":true,"super_invincible":true,"super_trigger":"any","air_boost":false,"homing_rush":false,"stomp":false,"special_stage_retry":false,"phys_top_mult":100,"phys_accel_mult":100,"phys_jump_mult":100}
  ```
