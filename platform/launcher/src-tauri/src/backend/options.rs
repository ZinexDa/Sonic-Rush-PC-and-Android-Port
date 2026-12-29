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

#[derive(Clone, Copy, Debug, Deserialize, Serialize, PartialEq)]
pub struct GameOptions {
    keys: Keys,
    music: u8,
    sfx: u8,
}

impl Default for GameOptions {
    fn default() -> Self {
        Self {
            keys: DEFAULT_KEYS,
            music: 100,
            sfx: 100,
        }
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
        let keys = self
            .keys
            .iter()
            .flatten()
            .map(u8::to_string)
            .collect::<Vec<_>>()
            .join(",");
        game.env("RUSH_KEYBOARD", keys)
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
    fn controls_and_audio_survive_restart_and_reach_only_the_game() {
        let (root, mut app) = isolated("options");
        let mut options = GameOptions {
            music: 0,
            sfx: 67,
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
        assert_eq!(
            env("RUSH_KEYBOARD"),
            "225,4,0,79,7,0,82,26,0,81,22,0,29,44,13,27,80,14,6,15,0,25,12,0,40,0,0,20,24,0,8,18,0"
        );
        assert_eq!(app.command("sonicrush").unwrap().get_envs().count(), 0);
    }

    #[test]
    fn invalid_settings_do_not_overwrite_existing_data() {
        let (root, mut app) = isolated("invalid-options");
        app.set_no_mods(true).unwrap();
        let path = root.0.join("launcher.json");
        let before = fs::read(&path).unwrap();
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
