use super::{disk_error, Launcher, Result, Snapshot};
use std::fs::{self, File};
use std::io::{self, Read, Write};
use std::path::Path;
use std::time::{SystemTime, UNIX_EPOCH};

const MAX_LOG: u64 = 512 * 1024;
const MAGIC: &str = "Sonic Rush diagnostics v1";

pub fn report_name() -> String {
    let now = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default();
    format!("SonicRush-Logs-{}.txt", now.as_secs())
}

// Export only the game's two bounded text logs. Never follow a mod-provided
// shortcut or include an unrelated file that happens to have the same name.
fn native_log(path: &Path) -> io::Result<String> {
    if !fs::symlink_metadata(path)?.is_file() {
        return Err(io::ErrorKind::InvalidData.into());
    }
    let mut options = File::options();
    options.read(true);
    #[cfg(windows)]
    {
        use std::os::windows::fs::OpenOptionsExt;
        options.custom_flags(0x0020_0000); // FILE_FLAG_OPEN_REPARSE_POINT
    }
    let file = options.open(path)?;
    let meta = file.metadata()?;
    if !meta.is_file() || meta.len() > MAX_LOG {
        return Err(io::ErrorKind::InvalidData.into());
    }
    let mut bytes = Vec::new();
    file.take(MAX_LOG + 1).read_to_end(&mut bytes)?;
    if bytes.len() as u64 > MAX_LOG || bytes.contains(&0) {
        return Err(io::ErrorKind::InvalidData.into());
    }
    // A crash can interrupt a multi-byte character in a graphics driver message.
    let log = String::from_utf8_lossy(&bytes);
    if log.lines().next() != Some(MAGIC) {
        return Err(io::ErrorKind::InvalidData.into());
    }
    Ok(log.into_owned())
}

fn token(value: &serde_json::Value) -> &str {
    value
        .as_str()
        .filter(|s| {
            !s.is_empty()
                && s.len() <= 64
                && s.bytes()
                    .all(|c| c.is_ascii_alphanumeric() || b"-_+.".contains(&c))
        })
        .unwrap_or("?")
}

impl Launcher {
    pub fn export_logs(&mut self, path: &Path) -> Result<Snapshot> {
        self.idle()?;
        if !path
            .extension()
            .is_some_and(|ext| ext.eq_ignore_ascii_case("txt"))
        {
            return Err("Choose a file name ending in .txt.".into());
        }
        let state = self.status()?;
        let mut out = File::create_new(path).map_err(|e| {
            if e.kind() == io::ErrorKind::AlreadyExists {
                "This file already exists. Choose a new name for your report.".to_owned()
            } else {
                disk_error(e)
            }
        })?;
        let result = self
            .write_report(&state, &mut out)
            .and_then(|_| out.flush());
        drop(out);
        if let Err(e) = result {
            let _ = fs::remove_file(path);
            return Err(disk_error(e));
        }
        Ok(state)
    }

    fn write_report(&self, state: &Snapshot, out: &mut impl Write) -> io::Result<()> {
        writeln!(out, "Sonic Rush Launcher {}", env!("CARGO_PKG_VERSION"))?;
        writeln!(
            out,
            "Platform: {} {}",
            std::env::consts::OS,
            std::env::consts::ARCH
        )?;
        if let Some(exit) = self.last_exit {
            writeln!(out, "Last game exit in this launcher session: {exit}")?;
        }
        writeln!(out, "Game data ready: {}", state.ready)?;
        writeln!(out, "Play without mods: {}", state.no_mods)?;
        writeln!(out, "Current mod settings (highest priority first)")?;
        if !state.error.is_empty() {
            writeln!(
                out,
                "Launcher reported an error. Mod list may be incomplete."
            )?;
        }
        writeln!(out, "Installed: {}", state.mods.len())?;
        // Mod names, descriptions, errors and folder paths are free-form.
        // Only include bounded IDs, version tokens and on/off state.
        for m in state.mods.iter().take(256) {
            let status = if m["error"].as_str().is_some_and(|s| !s.is_empty()) {
                "ERROR"
            } else if m["enabled"] == true {
                "ON"
            } else {
                "OFF"
            };
            writeln!(
                out,
                "  {status} {} version={}",
                token(&m["id"]),
                token(&m["version"])
            )?;
        }
        for name in ["sonicrush.log", "sonicrush.previous.log"] {
            writeln!(out, "\n--- {name} ---")?;
            match native_log(&self.root.join(name)) {
                Ok(log) => writeln!(out, "{log}")?,
                Err(e) if e.kind() == io::ErrorKind::NotFound => writeln!(out, "No log yet.")?,
                Err(e) => writeln!(out, "Log unavailable ({})", e.kind())?,
            }
        }
        Ok(())
    }
}
