use super::Result;
use serde::{Deserialize, Deserializer, Serialize};
use std::process::Command;

// Physical SDL scancodes in platform/input_sdl.c order. Zero is an empty slot.
pub(super) type Keys = [[u8; 3]; 11];
pub(super) const DEFAULT_KEYS: Keys = [
    [80, 4, 0],    // Left
    [79, 7, 0],    // Right
    [82, 26, 0],   // Up
    [81, 22, 0],   // Down
    [29, 44, 13],  // A
    [27, 225, 14], // X
    [6, 15, 0],    // B
    [25, 12, 0],   // Y
    [40, 0, 0],    // Start
    [20, 24, 0],   // L
    [8, 18, 0],    // R
];

// A, B, X, Y, LB, RB, LT, RT, Start. See RUSH_GAMEPAD in input_sdl.c.
fn default_gamepad() -> [u8; 9] {
    [0, 1, 2, 3, 4, 5, 4, 5, 6]
}

#[derive(Clone, Copy, Debug, Deserialize, Serialize, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct GameOptions {
    keys: Keys,
    music: u8,
    sfx: u8,
    #[serde(default = "default_gamepad")]
    gamepad: [u8; 9],
    // Keep the existing 1.1 display keys at the top level of gameOptions.
    #[serde(flatten)]
    display: DisplaySettings,
}

#[derive(Clone, Copy, Debug, Deserialize, Serialize, PartialEq)]
#[serde(default, rename_all = "camelCase")]
pub(super) struct DisplaySettings {
    fullscreen: bool,
    fps120: bool,
    dual_screen: bool,
    stacked_screens: bool,
    wide: u8,
    camera: u8,
    zoom: u8,
    boss_zoom: u8,
    hud_scale: u8,
    hud_position: u8,
    hud_mode: u8,
}

impl Default for GameOptions {
    fn default() -> Self {
        Self {
            keys: DEFAULT_KEYS,
            music: 100,
            sfx: 100,
            gamepad: default_gamepad(),
            display: DisplaySettings::default(),
        }
    }
}

impl Default for DisplaySettings {
    fn default() -> Self {
        Self {
            fullscreen: false,
            fps120: false,
            dual_screen: false,
            stacked_screens: false,
            wide: 0,
            camera: 0,
            zoom: 125,
            boss_zoom: 100,
            hud_scale: 100,
            hud_position: 0,
            hud_mode: 0,
        }
    }
}

impl DisplaySettings {
    fn validate(&self) -> Result<()> {
        if self.wide > 4
            || self.camera > 2
            || !matches!(self.zoom, 100 | 125 | 150 | 175 | 200)
            || !matches!(self.boss_zoom, 100 | 110 | 125)
            || !matches!(self.hud_scale, 75 | 100 | 125 | 150 | 175 | 200)
            || self.hud_position > 1
            || self.hud_mode > 2
        {
            return Err("Choose a supported display setting.".into());
        }
        Ok(())
    }

    fn configure(&self, game: &mut Command) {
        let dual_mode = match (self.dual_screen, self.stacked_screens) {
            (false, _) => "0",
            (true, false) => "1",
            (true, true) => "2",
        };
        game.env("RUSH_FULLSCREEN", if self.fullscreen { "1" } else { "0" })
            .env("RUSH_120FPS", if self.fps120 { "1" } else { "0" })
            .env("RUSH_DUAL_SCREEN", dual_mode)
            .env(
                "RUSH_WIDE",
                if self.dual_screen { 0 } else { self.wide }.to_string(),
            )
            .env("RUSH_CAMERA", self.camera.to_string())
            .env("RUSH_ZOOM", self.zoom.to_string())
            .env("RUSH_BOSS_ZOOM", self.boss_zoom.to_string())
            .env("RUSH_HUD_SCALE", self.hud_scale.to_string())
            .env("RUSH_HUD_POSITION", self.hud_position.to_string())
            .env("RUSH_HUD_MODE", self.hud_mode.to_string());
    }
}

// Invalid edits to the controls should not reset the user's disc path.
pub(super) fn load<'de, D: Deserializer<'de>>(
    deserializer: D,
) -> std::result::Result<GameOptions, D::Error> {
    let value = serde_json::Value::deserialize(deserializer)?;
    Ok(serde_json::from_value::<GameOptions>(value)
        .ok()
        .filter(|options| options.validate().is_ok())
        .unwrap_or_default())
}

impl GameOptions {
    pub(super) fn validate(&self) -> Result<()> {
        self.display.validate()?;
        if self.gamepad.iter().any(|&a| a >= 7) || !(0..7).all(|a| self.gamepad.contains(&a)) {
            return Err("Keep a gamepad button assigned to each action.".into());
        }
        if self.music > 100 || self.sfx > 100 {
            return Err("Choose a volume between 0 and 100%.".into());
        }
        let mut used = [false; 256];
        for row in self.keys {
            if row == [0; 3] {
                return Err("Keep at least one key for each action.".into());
            }
            for code in row.into_iter().filter(|&k| k != 0) {
                // The same keys are offered by web/options.js. Reserve Escape
                // for quitting even when bindings come from a hand-edited file.
                if !matches!(code, 4..=40 | 43..=49 | 51..=69 | 73..=82 | 84..=100 | 224..=226 | 228..=230)
                {
                    return Err("Choose another key. Esc always quits the game.".into());
                }
                if std::mem::replace(&mut used[code as usize], true) {
                    return Err("Each key can only be assigned once.".into());
                }
            }
        }
        Ok(())
    }

    pub(super) fn configure(&self, game: &mut Command) {
        let gamepad = self
            .gamepad
            .iter()
            .map(u8::to_string)
            .collect::<Vec<_>>()
            .join(",");
        let keys = self
            .keys
            .iter()
            .flatten()
            .map(u8::to_string)
            .collect::<Vec<_>>()
            .join(",");
        self.display.configure(game);
        game.env("RUSH_KEYBOARD", keys)
            .env("RUSH_GAMEPAD", gamepad)
            .env("RUSH_MUSIC_VOLUME", self.music.to_string())
            .env("RUSH_SFX_VOLUME", self.sfx.to_string());
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::backend::{executable, tests::isolated, Launcher};
    use std::fs;

    #[test]
    fn first_launch_starts_the_game_in_single_screen_mode() {
        let (root, _) = isolated("first-display");
        assert!(!root.0.join("launcher.json").exists());
        let app = Launcher::from_dir(&root.0);
        assert_eq!(app.game_options.display, DisplaySettings::default());
        fs::write(root.0.join(executable("sonicrush")), "").unwrap();
        let game = app.game_command().unwrap();
        for (name, expected) in [
            ("RUSH_FULLSCREEN", "0"),
            ("RUSH_DUAL_SCREEN", "0"),
            ("RUSH_WIDE", "0"),
            ("RUSH_CAMERA", "0"),
            ("RUSH_ZOOM", "125"),
            ("RUSH_BOSS_ZOOM", "100"),
            ("RUSH_HUD_SCALE", "100"),
            ("RUSH_HUD_POSITION", "0"),
            ("RUSH_HUD_MODE", "0"),
        ] {
            assert!(
                game.get_envs().any(|(key, value)| {
                    key == name && value == Some(std::ffi::OsStr::new(expected))
                }),
                "{name}"
            );
        }
    }

    #[test]
    fn controls_and_audio_survive_restart_and_reach_only_the_game() {
        let (root, mut app) = isolated("options");
        let mut options = GameOptions {
            music: 0,
            sfx: 67,
            gamepad: [2, 1, 0, 3, 4, 5, 0, 5, 6],
            display: DisplaySettings {
                fullscreen: true,
                fps120: true,
                dual_screen: true,
                wide: 3,
                camera: 2,
                zoom: 175,
                boss_zoom: 110,
                hud_scale: 75,
                hud_position: 1,
                hud_mode: 2,
                ..DisplaySettings::default()
            },
            ..GameOptions::default()
        };
        options.keys[0] = [225, 4, 0];
        options.keys[5] = [27, 80, 14];
        app.set_game_options(options).unwrap();
        app.set_no_mods(true).unwrap();
        let app = Launcher::from_dir(&root.0);
        assert_eq!(app.game_options, options);
        assert!(app.no_mods);
        fs::write(root.0.join(executable("sonicrush")), "").unwrap();
        let game = app.game_command().unwrap();
        let env = |key: &str| {
            game.get_envs()
                .find(|(k, _)| *k == key)
                .unwrap()
                .1
                .unwrap()
                .to_str()
                .unwrap()
        };
        assert_eq!(env("RUSH_MUSIC_VOLUME"), "0");
        assert_eq!(env("RUSH_SFX_VOLUME"), "67");
        assert_eq!(env("RUSH_GAMEPAD"), "2,1,0,3,4,5,0,5,6");
        assert_eq!(env("RUSH_FULLSCREEN"), "1");
        assert_eq!(env("RUSH_120FPS"), "1");
        assert_eq!(env("RUSH_DUAL_SCREEN"), "1");
        assert_eq!(env("RUSH_WIDE"), "0");
        assert_eq!(app.game_options.display.wide, 3);
        assert_eq!(env("RUSH_CAMERA"), "2");
        assert_eq!(env("RUSH_ZOOM"), "175");
        assert_eq!(env("RUSH_BOSS_ZOOM"), "110");
        assert_eq!(env("RUSH_HUD_SCALE"), "75");
        assert_eq!(env("RUSH_HUD_POSITION"), "1");
        assert_eq!(env("RUSH_HUD_MODE"), "2");
        assert_eq!(
            env("RUSH_KEYBOARD"),
            "225,4,0,79,7,0,82,26,0,81,22,0,29,44,13,27,80,14,6,15,0,25,12,0,40,0,0,20,24,0,8,18,0"
        );
        assert_eq!(app.command("sonicrush").unwrap().get_envs().count(), 0);
    }

    #[test]
    fn legacy_settings_keep_keyboard_and_audio_with_default_gamepad_and_display() {
        let mut keys = DEFAULT_KEYS;
        keys.swap(4, 5);
        let old = serde_json::json!({"keys": keys, "music": 12, "sfx": 89});
        let options: GameOptions = serde_json::from_value(old).unwrap();
        assert_eq!(
            options,
            GameOptions {
                keys,
                music: 12,
                sfx: 89,
                ..GameOptions::default()
            }
        );
        assert!(options.validate().is_ok());
        let saved = serde_json::to_value(options).unwrap();
        assert_eq!(saved["fullscreen"], false);
        assert_eq!(saved["fps120"], false);
        assert_eq!(saved["dualScreen"], false);
        assert_eq!(saved["stackedScreens"], false);
        assert_eq!(saved["wide"], 0);
        assert_eq!(saved["camera"], 0);
        assert_eq!(saved["zoom"], 125);
        assert_eq!(saved["bossZoom"], 100);
        assert_eq!(saved["hudScale"], 100);
        assert_eq!(saved["hudPosition"], 0);
        assert_eq!(saved["hudMode"], 0);
    }

    #[test]
    fn dual_screen_uses_three_modes_and_accepts_old_toggle() {
        let mut json = serde_json::to_value(GameOptions::default()).unwrap();
        json["dualScreen"] = true.into();
        json.as_object_mut().unwrap().remove("stackedScreens");
        let old: GameOptions = serde_json::from_value(json).unwrap();
        assert!(old.display.dual_screen && !old.display.stacked_screens);
        for (dual_screen, stacked_screens, expected) in [
            (false, false, "0"),
            (true, false, "1"),
            (true, true, "2"),
            (false, true, "0"),
        ] {
            let mut game = Command::new("sonicrush");
            DisplaySettings {
                dual_screen,
                stacked_screens,
                ..old.display
            }
            .configure(&mut game);
            let value = game
                .get_envs()
                .find(|(key, _)| *key == "RUSH_DUAL_SCREEN")
                .and_then(|(_, value)| value)
                .and_then(|value| value.to_str());
            assert_eq!(value, Some(expected));
        }
    }

    #[test]
    fn display_validation_checks_each_option_before_saving() {
        let (root, mut app) = isolated("invalid-display");
        for (key, invalid) in [
            ("wide", 5),
            ("camera", 3),
            ("zoom", 110),
            ("bossZoom", 150),
            ("hudScale", 99),
            ("hudPosition", 2),
            ("hudMode", 3),
        ] {
            let mut settings = serde_json::to_value(GameOptions::default()).unwrap();
            settings[key] = invalid.into();
            let options = serde_json::from_value(settings).unwrap();
            assert!(app.set_game_options(options).is_err(), "{key}");
        }
        assert!(!root.0.join("launcher.json").exists());
    }

    #[test]
    fn invalid_settings_do_not_overwrite_existing_data() {
        let (root, mut app) = isolated("invalid-options");
        app.set_no_mods(true).unwrap();
        let path = root.0.join("launcher.json");
        let before = fs::read(&path).unwrap();
        for gamepad in [[0; 9], [0, 1, 2, 3, 4, 5, 7, 5, 6]] {
            assert!(app
                .set_game_options(GameOptions {
                    gamepad,
                    ..GameOptions::default()
                })
                .is_err());
        }
        for invalid in [[41, 0, 0], [0, 0, 0], [80, 80, 0], [79, 0, 0], [255, 0, 0]] {
            let mut options = GameOptions::default();
            options.keys[0] = invalid;
            assert!(app.set_game_options(options).is_err());
        }
        assert!(app
            .set_game_options(GameOptions {
                music: 101,
                ..GameOptions::default()
            })
            .is_err());
        assert_eq!(fs::read(&path).unwrap(), before);
        fs::write(
            path,
            r#"{"disc":"old","noMods":true,"gameOptions":{"keys":[[]]}}"#,
        )
        .unwrap();
        let mut app = Launcher::from_dir(&root.0);
        assert_eq!(app.game_options, GameOptions::default());
        assert_eq!(app.disc, root.0.join("old"));
        assert!(app.no_mods);
        assert!(app.close_game().is_err());
    }
}
