use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::ffi::OsStr;
use std::fs::{self, File};
use std::io::{self, BufRead, BufReader, Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::time::{SystemTime, UNIX_EPOCH};

mod diagnostics;
mod options;
mod saves;
pub use diagnostics::report_name;
pub use options::GameOptions;

pub type Result<T> = std::result::Result<T, String>;

#[derive(Serialize, Clone)]
#[serde(rename_all = "camelCase")]
pub struct Snapshot {
    disc: PathBuf,
    save: PathBuf,
    current_save: saves::SaveInfo,
    backup_save: saves::SaveInfo,
    mods_dir: PathBuf,
    ready: bool,
    running: bool,
    save_locked: bool,
    no_mods: bool,
    game_options: GameOptions,
    default_keys: options::Keys,
    default_display: options::DisplaySettings,
    mods: Vec<Value>,
    error: String,
}

#[derive(Deserialize, Serialize)]
#[serde(rename_all = "camelCase")]
struct Settings {
    disc: PathBuf,
    #[serde(default)]
    no_mods: bool,
    #[serde(default, deserialize_with = "options::load")]
    game_options: GameOptions,
}

pub struct Launcher {
    root: PathBuf,
    bin: PathBuf,
    disc: PathBuf,
    no_mods: bool,
    game_options: GameOptions,
    game: Option<(Child, Snapshot)>,
    pending_save: Option<saves::PendingImport>,
    last_exit: Option<std::process::ExitStatus>,
}

fn executable(name: &str) -> String {
    format!("{name}{}", std::env::consts::EXE_SUFFIX)
}

fn unique_id() -> String {
    let time = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default();
    format!("{}-{}", time.as_millis(), std::process::id())
}

fn disk_error(error: io::Error) -> String {
    // Native OS error text can follow a different language than the launcher.
    match error.kind() {
        io::ErrorKind::NotFound => "The file or folder could not be found.".into(),
        io::ErrorKind::PermissionDenied => "Access denied. Check the folder permissions.".into(),
        io::ErrorKind::StorageFull => "Free up some disk space and try again.".into(),
        _ => format!("File operation failed ({}).", error.kind()),
    }
}

fn valid_disc(dir: &Path) -> bool {
    ["player/physics.bin", "data.pak", "music/streams.txt"]
        .iter()
        .all(|f| dir.join(f).is_file())
}

// Only remove the private scratch directory that this process created.
// Existing disc folders and the user's ROM are never passed to the cleanup.
struct Stage(PathBuf);
impl Drop for Stage {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

impl Launcher {
    // Only read the active disc. The webview cannot choose a file or pass
    // arguments. Older importers can still supply the four backgrounds.
    pub fn menu_backgrounds(&self) -> Option<Vec<u8>> {
        const SIZE: usize = 528 + 256 * 192;
        let mut bytes = vec![0; 4 * SIZE];
        let bg = self.disc.join("menus/bg");
        for (slot, name) in bytes.chunks_exact_mut(SIZE).zip([
            "mnu_titl_bg01_a", "mnu_titl_bg03_a", "mnu_titl_bg01_b", "title_logo_eng",
        ]) {
            let path = bg.join(format!("{name}.mnbg"));
            let meta = path.symlink_metadata().ok()?;
            if !meta.is_file() || meta.len() != SIZE as u64 {
                return None;
            }
            File::open(path).ok()?.read_exact(slot).ok()?;
            if &slot[..8] != b"MNBG\x00\x01\xc0\x00" {
                return None;
            }
        }
        if let Ok(mut tool) = self.command("srdc_import_cli") {
            if let Ok(result) = tool.current_dir(&self.disc).arg("launcher-art").output() {
                if result.status.success() && result.stdout.len() == 82_624 {
                    bytes.extend_from_slice(&result.stdout);
                }
            }
        }
        Some(bytes)
    }

    pub fn bin_dir(&self) -> &Path {
        &self.bin
    }

    pub fn locate() -> io::Result<Self> {
        let mut dir = std::env::current_exe()?;
        dir.pop();
        Ok(Self::from_dir(&dir))
    }

    fn from_dir(dir: &Path) -> Self {
        // Cargo target, build/pc and portable installations need different
        // roots. Never search the current working directory or PATH for tools.
        let workspace = dir.ancestors().find(|p| {
            p.join("platform/launcher/src-tauri/Cargo.toml").is_file()
                && p.join("platform/main_pc.c").is_file()
        });
        let root = workspace.unwrap_or(dir).to_owned();
        let bin = if workspace.is_some() && !dir.join(executable("sonicrush")).is_file() {
            root.join("build/pc")
        } else {
            dir.to_owned()
        };
        let settings = fs::read(root.join("launcher.json"))
            .ok()
            .and_then(|v| serde_json::from_slice::<Settings>(&v).ok());
        let no_mods = settings.as_ref().is_some_and(|s| s.no_mods);
        let game_options = settings.as_ref().map(|s| s.game_options).unwrap_or_default();
        let disc = match settings {
            Some(s) => root.join(s.disc),
            None if workspace.is_some() && !valid_disc(&root.join("disc")) => {
                root.join("build/disc")
            }
            None => root.join("disc"),
        };
        Self {
            root,
            bin,
            disc,
            no_mods,
            game_options,
            game: None,
            pending_save: None,
            last_exit: None,
        }
    }

    fn command(&self, name: &str) -> Result<Command> {
        let path = self.bin.join(executable(name));
        if !path.is_file() {
            return Err(format!("Missing executable — {}", path.display()));
        }
        let mut cmd = Command::new(path);
        cmd.current_dir(&self.root).stdin(Stdio::null());
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            cmd.creation_flags(0x08000000); // CREATE_NO_WINDOW for console binaries
        }
        Ok(cmd)
    }

    fn mods(
        &self,
        action: &str,
        args: impl IntoIterator<Item = impl AsRef<OsStr>>,
    ) -> Result<Vec<u8>> {
        let output = self
            .command("srdc_mod_cli")?
            .args(["--mods", "mods", action])
            .args(args)
            .output()
            .map_err(disk_error)?;
        if output.status.success() {
            return Ok(output.stdout);
        }
        let msg = String::from_utf8_lossy(&output.stderr);
        let detail = msg.trim().trim_start_matches("mods: ");
        if detail.is_empty() {
            return Err(format!("Mod manager failed ({}).", output.status));
        }
        Err(detail.to_owned())
    }

    fn list(&self) -> Result<Vec<Value>> {
        let stdout = self.mods("list-json", std::iter::empty::<&str>())?;
        serde_json::from_slice(&stdout).map_err(|_| "Please update srdc_mod_cli.".into())
    }

    pub fn status(&mut self) -> Result<Snapshot> {
        // The game uses an immutable snapshot. Polling must not walk all
        // installed assets or start new processes while it's playing.
        let mut error = String::new();
        if let Some((child, snapshot)) = &mut self.game {
            match child.try_wait().map_err(disk_error)? {
                None => return Ok(snapshot.clone()),
                Some(status) => {
                    self.last_exit = Some(status);
                    error = match status.code() {
                        Some(0) => String::new(),
                        Some(73) => saves::BUSY.into(),
                        Some(74) => {
                            "Cannot lock the save. Check the save folder permissions.".into()
                        }
                        _ => format!("The game closed unexpectedly ({status})."),
                    };
                }
            }
            self.game = None;
        }
        // Also detect standalone games and children of a previous launcher.
        let running = self.pending_save.is_none() && saves::busy(&self.root.join(saves::CURRENT));
        let save_info = |name: &str| {
            if running {
                saves::SaveInfo::Unavailable
            } else {
                saves::info(&self.root.join(name))
            }
        };
        let mods = if running {
            Vec::new()
        } else {
            self.list().unwrap_or_else(|e| {
                if !error.is_empty() {
                    error.push('\n');
                }
                error.push_str(&e);
                Vec::new()
            })
        };
        Ok(Snapshot {
            disc: self.disc.clone(),
            save: self.root.join(saves::CURRENT),
            current_save: save_info(saves::CURRENT),
            backup_save: save_info(saves::BACKUP),
            mods_dir: self.root.join("mods"),
            ready: valid_disc(&self.disc),
            running,
            save_locked: running,
            no_mods: self.no_mods,
            game_options: self.game_options,
            default_keys: options::DEFAULT_KEYS,
            default_display: options::DisplaySettings::default(),
            mods,
            error,
        })
    }

    pub fn idle(&mut self) -> Result<()> {
        if self.game.is_some() && self.status()?.running {
            return Err("Close the game first.".into());
        }
        if self.pending_save.is_none() && saves::busy(&self.root.join(saves::CURRENT)) {
            return Err(saves::BUSY.into());
        }
        Ok(())
    }

    pub fn select(&mut self, disc: PathBuf) -> Result<()> {
        if !valid_disc(&disc) {
            return Err(
                "Select the disc folder containing data.pak, player/physics.bin and music/streams.txt.".into(),
            );
        }
        self.save_settings(&disc, self.no_mods, self.game_options)?;
        self.disc = disc;
        Ok(())
    }

    pub fn set_no_mods(&mut self, no_mods: bool) -> Result<()> {
        self.save_settings(&self.disc, no_mods, self.game_options)?;
        self.no_mods = no_mods;
        Ok(())
    }

    pub fn set_game_options(&mut self, options: GameOptions) -> Result<()> {
        self.idle()?;
        options.validate()?;
        self.save_settings(&self.disc, self.no_mods, options)?;
        self.game_options = options;
        Ok(())
    }

    fn save_settings(&self, disc: &Path, no_mods: bool, game_options: GameOptions) -> Result<()> {
        let settings = Settings {
            disc: disc.strip_prefix(&self.root).unwrap_or(disc).to_owned(),
            no_mods,
            game_options,
        };
        let tmp = self.root.join(format!(".launcher-{}.tmp", unique_id()));
        let mut file = File::create_new(&tmp).map_err(disk_error)?;
        let write = serde_json::to_writer_pretty(&mut file, &settings)
            .map_err(io::Error::other)
            .and_then(|_| file.flush());
        drop(file);
        if let Err(e) = write.and_then(|_| fs::rename(&tmp, self.root.join("launcher.json"))) {
            let _ = fs::remove_file(tmp);
            return Err(disk_error(e));
        }
        Ok(())
    }

    pub fn install(&self, source: &Path) -> Result<()> {
        self.mods("install", [source]).map(|_| ())
    }

    pub fn order(&self, ids: &[String]) -> Result<()> {
        self.mods("order", ids).map(|_| ())
    }

    pub fn remove(&self, id: &str) -> Result<()> {
        self.mods("remove", [id]).map(|_| ())
    }

    pub fn open_mods(&self) -> Result<()> {
        let dir = self.root.join("mods");
        fs::create_dir_all(&dir).map_err(disk_error)?;
        #[cfg(windows)]
        let explorer = PathBuf::from(
            std::env::var_os("SystemRoot").ok_or("Could not locate the Windows folder.")?,
        )
        .join("explorer.exe");
        #[cfg(target_os = "macos")]
        let explorer = "open";
        #[cfg(all(not(windows), not(target_os = "macos")))]
        let explorer = "xdg-open";
        let mut child = Command::new(explorer)
            .arg(dir)
            .spawn()
            .map_err(disk_error)?;
        std::thread::spawn(move || {
            let _ = child.wait();
        });
        Ok(())
    }

    fn game_command(&self) -> Result<Command> {
        let mut cmd = self.command("sonicrush")?;
        self.game_options.configure(&mut cmd);
        cmd.arg("--data")
            .arg(&self.disc)
            .args(["--save", saves::CURRENT, "--mods", "mods"])
            .stdout(Stdio::null())
            .stderr(Stdio::null());
        if self.no_mods {
            cmd.arg("--no-mods");
        }
        Ok(cmd)
    }

    pub fn launch(&mut self) -> Result<Snapshot> {
        self.pending_save = None;
        let mut snapshot = self.status()?;
        if snapshot.running {
            return Err(saves::BUSY.into());
        }
        if !snapshot.ready {
            return Err("Select the disc folder or import an .nds file.".into());
        }
        let child = self
            .game_command()?
            .spawn()
            .map_err(|e| format!("Could not start the game ({}).", e.kind()))?;
        snapshot.running = true;
        self.game = Some((child, snapshot.clone()));
        Ok(snapshot)
    }

    pub fn close_game(&mut self) -> Result<Snapshot> {
        let Some((child, _)) = &mut self.game else {
            return Err("Only a game started by this launcher can be closed.".into());
        };
        #[cfg(windows)]
        {
            // The user can click Close before SDL has finished opening its window.
            for _ in 0..20 {
                if child.try_wait().map_err(disk_error)?.is_some() || request_close(child) {
                    return self.status();
                }
                std::thread::sleep(std::time::Duration::from_millis(50));
            }
        }
        #[cfg(not(windows))]
        let _ = child;
        Err("Could not reach the game window. Press Esc in the game to quit.".into())
    }

    pub fn import(&mut self, rom: &Path, progress: impl Fn(u8, &str)) -> Result<()> {
        let mut cmd = self.command("srdc_import_cli")?;
        let imports = self.root.join("imports");
        fs::create_dir_all(&imports).map_err(disk_error)?;
        let id = unique_id();
        let stage_path = imports.join(format!(".stage-{id}"));
        fs::create_dir(&stage_path).map_err(disk_error)?;
        let stage = Stage(stage_path);

        // The legacy C importer uses narrow fopen(). Relative ASCII paths
        // inside an isolated working directory also support Cyrillic ROMs.
        let source = stage.0.join("source.nds");
        if fs::metadata(rom).map_err(disk_error)?.len() != 64 * 1024 * 1024 {
            return Err("Select the original 64 MiB Sonic Rush (Europe) ROM.".into());
        }
        // Do not inherit a read-only attribute from the original ROM. The
        // scratch copy must be removable after both success and failure.
        let mut src = File::open(rom).map_err(disk_error)?;
        io::copy(&mut src, &mut File::create_new(source).map_err(disk_error)?)
            .map_err(disk_error)?;
        cmd.current_dir(&stage.0)
            .args(["import", "source.nds", "disc"]);
        // Battle Play routes are pre-recorded inputs, separate from the ROM.
        let routes = [
            self.bin.join("vs"),
            self.root.join("platform/android/app/src/main/assets/vs"),
        ];
        if let Some(dir) = routes.iter().find(|p| p.is_dir()) {
            let dest = stage.0.join("routes");
            fs::create_dir(&dest).map_err(disk_error)?;
            for entry in fs::read_dir(dir).map_err(disk_error)? {
                let entry = entry.map_err(disk_error)?;
                if entry.path().extension() == Some(OsStr::new("rte")) {
                    fs::copy(entry.path(), dest.join(entry.file_name())).map_err(disk_error)?;
                }
            }
            cmd.args(["--routes", "routes"]);
        }
        let log = stage.0.join("import.log");
        let mut child = cmd
            .stdout(Stdio::piped())
            .stderr(File::create(&log).map_err(disk_error)?)
            .spawn()
            .map_err(disk_error)?;
        drop(cmd);
        let stdout = child.stdout.take().expect("piped stdout");
        let mut last_stage = String::new();
        for line in BufReader::new(stdout)
            .lines()
            .map_while(std::result::Result::ok)
        {
            if let Some((n, label)) = parse_progress(&line) {
                last_stage.clear();
                last_stage.push_str(label);
                progress(n, label);
            }
        }
        let success = child.wait().map_err(disk_error)?.success();
        let data = stage.0.join("disc");
        if !success || !valid_disc(&data) || !data.join(".import_ok").is_file() {
            let msg = fs::read_to_string(log).unwrap_or_default();
            let mut error = String::from("Could not import Sonic Rush (Europe).");
            if !last_stage.is_empty() {
                error.push_str(&format!(" Last step — {last_stage}."));
            }
            if !msg.trim().is_empty() {
                error.push(' ');
                error.push_str(msg.trim());
            }
            return Err(error);
        }
        let disc = imports.join(format!("disc-{id}"));
        fs::rename(data, &disc).map_err(disk_error)?;
        self.select(disc)
    }
}

#[cfg(windows)]
fn request_close(child: &Child) -> bool {
    use windows_sys::Win32::Foundation::{HWND, LPARAM};
    use windows_sys::Win32::UI::WindowsAndMessaging::{
        EnumWindows, GetWindowThreadProcessId, IsWindowVisible, PostMessageW, WM_CLOSE,
    };
    struct Request {
        pid: u32,
        sent: bool,
    }
    unsafe extern "system" fn visit(window: HWND, data: LPARAM) -> i32 {
        // EnumWindows is synchronous. The calling thread holds the Child
        // handle for this entire enumeration, so its PID cannot be reused.
        let request = unsafe { &mut *(data as *mut Request) };
        let mut pid = 0;
        unsafe {
            GetWindowThreadProcessId(window, &mut pid);
            if pid == request.pid && IsWindowVisible(window) != 0 {
                // SDL handles this just like clicking the game window's X.
                // Never terminate a process during a save.
                request.sent = PostMessageW(window, WM_CLOSE, 0, 0) != 0;
            }
        }
        i32::from(!request.sent)
    }
    let mut request = Request {
        pid: child.id(),
        sent: false,
    };
    unsafe { EnumWindows(Some(visit), std::ptr::addr_of_mut!(request) as LPARAM) };
    request.sent
}

// CLI output is "[ 43%] Audio & Music        <item>" with a 20-column label.
fn parse_progress(line: &str) -> Option<(u8, &str)> {
    let (percent, tail) = line.strip_prefix('[')?.split_once("%] ")?;
    let value: u8 = percent.trim().parse().ok()?;
    let label = tail.get(..20).unwrap_or(tail).trim();
    (value <= 100).then_some((value, label))
}

#[cfg(test)]
mod tests {
    use super::*;

    pub(super) fn isolated(name: &str) -> (Stage, Launcher) {
        let workspace = Path::new(env!("CARGO_MANIFEST_DIR"))
            .ancestors()
            .nth(3)
            .unwrap();
        // Avoid placing the C importer's long intermediate sprite paths
        // under a sandbox-specific TEMP that can already be >120 characters.
        let base = if name == "import" {
            workspace.join("build")
        } else {
            std::env::temp_dir()
        };
        let root = base.join(format!("sr-{name}-{}", unique_id()));
        fs::create_dir(&root).unwrap();
        let launcher = Launcher {
            bin: workspace.join("build/pc"),
            disc: root.join("disc"),
            no_mods: false,
            game_options: GameOptions::default(),
            root: root.clone(),
            game: None,
            pending_save: None,
            last_exit: None,
        };
        (Stage(root), launcher)
    }

    #[test]
    #[cfg(windows)]
    #[ignore = "opens the Windows game using build/pc and build/disc"]
    fn close_own_game_window() {
        use std::time::{Duration, Instant};
        let (root, mut app) = isolated("close-game");
        app.disc = app.bin.parent().unwrap().join("disc");
        let mut snapshot = app.status().unwrap();
        assert!(snapshot.ready);
        let child = app
            .game_command()
            .unwrap()
            .args(["--max-frames", "600"])
            .spawn()
            .unwrap();
        snapshot.running = true;
        app.game = Some((child, snapshot));
        assert!(app.set_game_options(GameOptions::default()).is_err());
        let deadline = Instant::now() + Duration::from_secs(5);
        while app.close_game().is_err() {
            assert!(Instant::now() < deadline, "No visible game window");
        }
        while app.status().unwrap().running {
            assert!(Instant::now() < deadline, "Game did not process WM_CLOSE");
            std::thread::sleep(Duration::from_millis(25));
        }
        assert!(app.last_exit.unwrap().success());
        assert!(!saves::busy(&root.0.join(saves::CURRENT)));
        assert!(app.close_game().is_err());
    }

    #[test]
    fn paths_and_progress() {
        assert_eq!(
            parse_progress("[ 43%] Audio & Music        sound"),
            Some((43, "Audio & Music"))
        );
        assert_eq!(parse_progress("Import complete"), None);
        let (root, mut app) = isolated("settings");
        let disc = root.0.join("Данные");
        assert!(app.select(disc.clone()).is_err());
        for f in ["player/physics.bin", "data.pak", "music/streams.txt"] {
            let p = disc.join(f);
            fs::create_dir_all(p.parent().unwrap()).unwrap();
            fs::write(p, "fixture").unwrap();
        }
        app.select(disc.clone()).unwrap();
        assert_eq!(Launcher::from_dir(&root.0).disc, disc);
        assert!(app.select(root.0.join("broken")).is_err());
        assert_eq!(Launcher::from_dir(&root.0).disc, disc);
    }

    #[test]
    fn play_without_mods_survives_restart_and_disc_selection() {
        let (root, _) = isolated("no-mods");
        fs::write(root.0.join("launcher.json"), r#"{"disc":"old"}"#).unwrap();
        let mut app = Launcher::from_dir(&root.0);
        assert_eq!(app.disc, root.0.join("old"));
        assert!(!app.no_mods);

        // set_no_mods must also work before importing a ROM.
        app.set_no_mods(true).unwrap();
        let disc = root.0.join("new");
        for name in ["player/physics.bin", "data.pak", "music/streams.txt"] {
            let path = disc.join(name);
            fs::create_dir_all(path.parent().unwrap()).unwrap();
            fs::write(path, "fixture").unwrap();
        }
        app.select(disc.clone()).unwrap();

        let mut app = Launcher::from_dir(&root.0);
        assert_eq!(app.disc, disc);
        assert!(app.status().unwrap().no_mods);
        // Only examine the command line. Do not spawn a game process.
        fs::write(root.0.join(executable("sonicrush")), "").unwrap();
        let skips_mods = |app: &Launcher| {
            app.game_command()
                .unwrap()
                .get_args()
                .any(|arg| arg == "--no-mods")
        };
        assert!(skips_mods(&app));
        app.set_no_mods(false).unwrap();
        assert!(!skips_mods(&Launcher::from_dir(&root.0)));
    }

    #[test]
    fn reports_both_sessions_without_local_paths() {
        let (root, mut app) = isolated("diagnostics");
        let report = root.0.join("report.txt");
        assert!(app.export_logs(&root.0.join("sonicrush.sav")).is_err());
        app.export_logs(&report).unwrap();
        assert!(fs::read_to_string(&report).unwrap().contains("No log yet."));
        assert!(app.export_logs(&report).is_err());
        app.set_no_mods(true).unwrap();
        for (name, desc) in [
            ("sonicrush.log", "current"),
            ("sonicrush.previous.log", "previous"),
        ] {
            fs::write(
                root.0.join(name),
                [
                    format!("Sonic Rush diagnostics v1\r\n{desc} session\n").as_bytes(),
                    b"partial \xe2",
                ]
                .concat(),
            )
            .unwrap();
        }
        let full = root.0.join("full.txt");
        app.export_logs(&full).unwrap();
        let text = fs::read_to_string(full).unwrap();
        assert!(text.contains("current session"));
        assert!(text.contains("previous session"));
        assert!(text.contains("partial \u{fffd}"));
        assert!(text.contains("Play without mods: true"));
        assert!(!text.contains(&*root.0.to_string_lossy()));
    }

    #[test]
    fn unrelated_files_and_oversized_logs_are_excluded() {
        let (root, mut app) = isolated("untrusted");
        fs::write(root.0.join("sonicrush.log"), "private content").unwrap();
        let large = root.0.join("sonicrush.previous.log");
        fs::write(&large, "Sonic Rush diagnostics v1\nprivate content\n").unwrap();
        File::options()
            .write(true)
            .open(large)
            .unwrap()
            .set_len(1024 * 1024)
            .unwrap();
        let report = root.0.join("diagnostics.txt");
        app.export_logs(&report).unwrap();
        let text = fs::read_to_string(report).unwrap();
        assert_eq!(text.matches("Log unavailable").count(), 2);
        assert!(!text.contains("private content"));
    }

    #[test]
    #[ignore = "requires build/pc/srdc_mod_cli"]
    fn mod_cli() {
        let (root, mut app) = isolated("mods");
        let src = root.0.join("Тест");
        fs::create_dir_all(src.join("disc/ui")).unwrap();
        fs::write(src.join("mod.ini"), "[Mod]\nId=sample\nName=Пример\n").unwrap();
        fs::write(src.join("disc/ui/example.bin"), "test").unwrap();
        app.install(&src).unwrap();
        let snapshot = app.status().unwrap();
        assert_eq!(snapshot.mods[0]["name"], "Пример");
        assert_eq!(snapshot.mods[0]["enabled"], false);
        app.order(&["sample".into()]).unwrap();
        assert_eq!(app.status().unwrap().mods[0]["enabled"], true);
        let order = root.0.join("mods/enabled.txt");
        let saved = fs::read(&order).unwrap();
        app.set_no_mods(true).unwrap();
        assert_eq!(app.status().unwrap().mods[0]["enabled"], true);
        let report = root.0.join("export.txt");
        app.export_logs(&report).unwrap();
        let text = fs::read_to_string(report).unwrap();
        assert!(text.contains("ON sample"));
        assert!(!text.contains("Пример"));
        app.set_no_mods(false).unwrap();
        assert_eq!(fs::read(&order).unwrap(), saved);
        app.order(&[]).unwrap();
        assert_eq!(app.status().unwrap().mods[0]["enabled"], false);
        app.order(&["sample".into()]).unwrap();
        app.remove("sample").unwrap();
        assert!(app.status().unwrap().mods.is_empty());
        assert!(src.join("mod.ini").exists());
        fs::write(root.0.join("mods/enabled.txt"), "invalid id\n").unwrap();
        assert!(app.status().unwrap().error.contains("enabled.txt"));
    }

    #[test]
    #[ignore = "requires build/pc/srdc_import_cli and SR_TEST_ROM pointing to a local EU copy"]
    fn import_cli() {
        let (root, mut app) = isolated("import");
        let routes = Path::new("platform/android/app/src/main/assets/vs");
        let dest = root.0.join(routes);
        fs::create_dir_all(&dest).unwrap();
        let workspace = Path::new(env!("CARGO_MANIFEST_DIR"))
            .ancestors()
            .nth(3)
            .unwrap();
        for f in fs::read_dir(workspace.join(routes)).unwrap() {
            let entry = f.unwrap();
            fs::copy(entry.path(), dest.join(entry.file_name())).unwrap();
        }
        let rom = PathBuf::from(std::env::var_os("SR_TEST_ROM").expect("Set SR_TEST_ROM"));
        let progress = std::cell::Cell::new(0);
        app.import(&rom, |percent, _| progress.set(percent))
            .unwrap();
        assert_eq!(progress.get(), 100);
        assert!(valid_disc(&app.disc));
        assert!(app.disc.join("vs/z11_0.rte").is_file());
        assert!(rom.is_file());
        assert_eq!(fs::read_dir(root.0.join("imports")).unwrap().count(), 1);
    }
}
