# Display and controller checks for 1.1.0 development

## Controls

Use **Options → Display** in either launcher. Choose **Off**, **Side by side** or **Stacked**. The left view represents the upper DS screen in the side-by-side layout. Both views keep a 4:3 aspect ratio. Fill Screen applies to the single view. On Android, rotating to portrait during regular stages switches seamlessly to the continuous `2:3` portrait view. The game uses the stage camera pair during ordinary play and keeps the existing presentation for menus, title cards, cutscenes, bosses, special stages and Battle Play.

**120 FPS** requests an additional render pass. The simulation, collision detection, sound scheduling, stage clock and input sampling keep their 60 Hz cadence. The renderer interpolates compatible geometry, then draws the exact current pose. New geometry, changes of sprite and camera jumps can remain at 60 Hz. This mode is experimental. Sessions on displays reporting less than 115 Hz skip the second pass. Under sustained GPU or compositor pressure the game can retry after five seconds.

In **Options → Gamepad**, try swapping A and B, then reassigning LT. Verify that a spare binding can duplicate an action while each action retains at least one button. Restore Defaults and check analog triggers, reconnect and both Battle Play ports. Launcher navigation, stick movement, D-pad directions and the exit shortcut stay fixed. Both Windows and Android save changes immediately.

## Windows regression test

Use a private local copy of the game's converted data. Leave the controller untouched while the test replays the same inputs.

```powershell
python platform/tests/test_display.py build/pc/sonicrush.exe build/disc
```

This test opens a temporary save and a small selector mod, then checks the final image at simulation tick 606 with both frame rates and all three layouts. It requires working GL. Run it on a high refresh display to exercise interpolation. The standard CTest suite covers the SDL virtual gamepad.

## Android checks

Use an isolated debug package with its own files. Inspect the game log for the reported display mode, interpolation counter, presentation FPS, p95 and slow frames. Verify the active display mode separately through ADB while the game is visible. A request for 120 Hz can be restricted by system refresh settings, per-app preferences or battery saving. Do not change global device settings from the port.

Try Leaf Storm and Water Palace, including a screen change, pause, resume and switching apps. Check water, parallax, HUD placement, touch targets and a connected controller. Compare real elapsed time with the stage timer. Review a slow device and at least one physical USB or Bluetooth controller before treating the high refresh mode and remapping as release-tested.

## Native interface

| Environment variable | Values |
| --- | --- |
| `RUSH_120FPS` | `0` or `1` |
| `RUSH_DUAL_SCREEN` | `0` single, `1` side by side, `2` stacked |
| `RUSH_GAMEPAD` | Physical A, B, X, Y, LB, RB, LT, RT, Start. Default CSV `0,1,2,3,4,5,4,5,6` represents actions A, B, X, Y, L, R and Start by index. |

The game log's frame index counts simulation ticks. FPS and interval percentiles count presentations. A midpoint counter confirms interpolation was attempted and reports how many submitted vertices moved.
