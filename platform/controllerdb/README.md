# Controllers

Both launchers work with a D-pad or left stick. Android also accepts the center key on a directional remote. The desktop launcher uses SDL2 and can fall back to the browser Gamepad API if the native reader is unavailable. Android launcher navigation uses Android key, stick and hat events. Both games use SDL2 for gameplay.

## Button guide

| Control | Launcher | Game |
| --- | --- | --- |
| D-pad or left stick | Move focus | Move, including diagonals |
| A | Select | Jump, trick or confirm |
| B | Back | Jump, trick or cancel |
| Start | Select | Start or pause |
| X | Move a control in the Android editor | Boost |
| Y | Refresh on Windows | Alternate boost |
| LB / RB | Change an enabled mod's priority on Windows, scroll a card on Android | L / R |
| LT / RT | — | L / R with analog travel when available |
| Select / Back | Back | Hold 1.5 seconds to leave the game |

These are logical button names. On PlayStation-style layouts A/B/X/Y normally correspond to cross/circle/square/triangle. Nintendo-style labels can vary with the controller's operating mode and driver. Switch a multi-mode controller to the mode appropriate for your device before connecting it.

In **Mods**, navigate vertically between rows. Use left and right for actions on the current row. On Android select the mod name to open its details or move right to the enabled switch. The operating system controls file and folder pickers. On Windows keep a mouse or keyboard handy for those dialogs.

On Android, open **Options → Edit Controls**. Use LB/RB to choose a touch button and **X** to move it. Change position with the D-pad or left stick. **A** accepts a move and **B** cancels it. Outside move mode, use up/down to choose a setting and left/right to change it. Select **Done**, then **Save** in Options to keep the layout.

## Connection and recovery

- Connect a USB, Bluetooth or integrated controller before starting or while the app is open. The device must expose gamepad inputs to its operating system.
- The game keeps two independent input slots. Disconnecting the first controller promotes the second. Game modes determine whether the second slot is used.
- If the Android touch overlay is enabled, it hides when SDL opens a controller and returns after the last one disconnects. Allow several seconds for detection. Android's system Back action still exits gameplay.
- A stick near its center is ignored. Releasing past a lower threshold prevents repeated directions at the edge of the dead zone. Release A and Start after switching apps or launching the game.
- Unknown joysticks with suitable axes or a hat and buttons can use a generic layout. Nonstandard hardware may need a custom mapping. Disable duplicate virtual devices if a mapper and the physical controller both register.
- For a bug report, play briefly, disconnect and reconnect the pad, close the game, then choose **Options → Export Logs**. Look for `Controllers:` and `Controller P1` lines. Include the model, USB/Bluetooth mode and the affected button.

## Controller profiles

The bundled [SDL_GameControllerDB revision ad977710](https://github.com/mdqinc/SDL_GameControllerDB/tree/ad9777100860e892d4970b7061e0efddd08f9f8a) is included unmodified under its [zlib license](https://github.com/mdqinc/SDL_GameControllerDB/blob/ad9777100860e892d4970b7061e0efddd08f9f8a/LICENSE). The snapshot has 874 Windows entries and 302 Android entries. A controller can have several connection modes and identifiers. The counts describe profiles. SDL filters by platform, merges duplicates with its own database and can also map some devices automatically.

On Windows put additional SDL2 mappings in `gamecontrollerdb.user.txt` beside the executables. Use one mapping per line with the appropriate GUID and `platform:Windows,` field. Both executables read the bundled file first, followed by the user file. Explicit SDL configuration overrides take precedence. Restart the launcher and game after edits.

The APK carries the same database in its asset root. For development, the native Android game can read an optional `controller_map.txt` in its private files directory. The Android launcher follows the Android key layout. It does not read custom SDL profiles.

To refresh the snapshot, use the same upstream commit for `gamecontrollerdb.txt` and `LICENSE`, update this note, then rebuild both targets. CMake stages the data next to the Windows game. Gradle packages the database and license automatically. No network access is needed at runtime.
