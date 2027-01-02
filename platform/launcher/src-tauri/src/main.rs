#![cfg_attr(windows, windows_subsystem = "windows")]

mod backend;
mod controller;

use backend::{Launcher, Result, Snapshot};
use std::path::PathBuf;
use std::sync::{Mutex, MutexGuard};
use tauri::{Emitter, Manager, State, WebviewWindow};
use tauri_plugin_dialog::DialogExt;

type Session<'a> = State<'a, Mutex<Launcher>>;

fn lock<'a>(session: &'a Session<'_>) -> Result<MutexGuard<'a, Launcher>> {
    session
        .try_lock()
        .map_err(|_| "Please wait for the current operation to finish.".into())
}

// The browser can request a picker, never pass an arbitrary path or command.
fn pick_filtered(
    window: &WebviewWindow,
    title: &str,
    filter: Option<(&str, &[&str])>,
) -> Result<Option<PathBuf>> {
    let dialog = window.dialog().file().set_parent(window).set_title(title);
    let choice = match filter {
        Some((name, extensions)) => dialog.add_filter(name, extensions).blocking_pick_file(),
        None => dialog.blocking_pick_folder(),
    };
    choice
        .map(|file| {
            file.into_path()
                .map_err(|_| "Choose a local file or folder.".to_owned())
        })
        .transpose()
}

fn pick(window: &WebviewWindow, title: &str, extension: Option<&str>) -> Result<Option<PathBuf>> {
    let filter = extension.map(|ext| (ext.to_uppercase(), [ext]));
    pick_filtered(
        window,
        title,
        filter.as_ref().map(|(name, exts)| (name.as_str(), exts.as_slice())),
    )
}

// Blocking dialogs and child processes run off the window's UI thread.
#[tauri::command(async)]
fn status(session: Session<'_>) -> Result<Snapshot> {
    lock(&session)?.status()
}

#[tauri::command(async)]
fn menu_backgrounds(session: Session<'_>) -> Result<tauri::ipc::Response> {
    let bytes = lock(&session)?.menu_backgrounds().unwrap_or_default();
    Ok(tauri::ipc::Response::new(bytes))
}

#[tauri::command(async)]
fn pick_disc(window: WebviewWindow, session: Session<'_>) -> Result<Option<Snapshot>> {
    let mut app = lock(&session)?;
    app.idle()?;
    let Some(path) = pick(&window, "Select the disc folder", None)? else {
        return Ok(None);
    };
    app.select(path)?;
    app.status().map(Some)
}

#[tauri::command(async)]
fn import_rom(window: WebviewWindow, session: Session<'_>) -> Result<Option<Snapshot>> {
    let mut app = lock(&session)?;
    app.idle()?;
    let Some(path) = pick(&window, "Select the Sonic Rush (Europe) ROM", Some("nds"))? else {
        return Ok(None);
    };
    app.import(&path, |percent, stage| {
        let _ = window.emit(
            "import-progress",
            serde_json::json!({ "percent": percent, "stage": stage }),
        );
    })?;
    app.status().map(Some)
}

#[tauri::command(async)]
fn install_mod(
    window: WebviewWindow,
    session: Session<'_>,
    folder: bool,
) -> Result<Option<Snapshot>> {
    let mut app = lock(&session)?;
    app.idle()?;
    let title = if folder {
        "Select a mod folder"
    } else {
        "Select a mod ZIP file"
    };
    let Some(path) = pick(&window, title, (!folder).then_some("zip"))? else {
        return Ok(None);
    };
    app.install(&path)?;
    app.status().map(Some)
}

#[tauri::command(async)]
fn set_order(session: Session<'_>, ids: Vec<String>) -> Result<Snapshot> {
    let mut app = lock(&session)?;
    app.idle()?;
    app.order(&ids)?;
    app.status()
}

#[tauri::command(async)]
fn remove_mod(session: Session<'_>, id: String) -> Result<Snapshot> {
    let mut app = lock(&session)?;
    app.idle()?;
    app.remove(&id)?;
    app.status()
}

#[tauri::command(async)]
fn open_mods(session: Session<'_>) -> Result<Snapshot> {
    let mut app = lock(&session)?;
    app.open_mods()?;
    app.status()
}

#[tauri::command(async)]
fn set_no_mods(session: Session<'_>, no_mods: bool) -> Result<Snapshot> {
    let mut app = lock(&session)?;
    app.idle()?;
    app.set_no_mods(no_mods)?;
    app.status()
}

#[tauri::command(async)]
fn pick_save(window: WebviewWindow, session: Session<'_>) -> Result<Option<String>> {
    let mut app = lock(&session)?;
    app.idle()?;
    let Some(path) = pick_filtered(
        &window,
        "Import Sonic Rush save",
        Some(("Sonic Rush save (.sav, .dsv)", &["sav", "dsv"])),
    )? else {
        return Ok(None);
    };
    app.prepare_import(&path).map(Some)
}

#[tauri::command(async)]
fn import_save(session: Session<'_>, confirm: bool) -> Result<Snapshot> {
    let mut app = lock(&session)?;
    app.import_save(confirm)?;
    app.status()
}

#[tauri::command(async)]
fn backup_save(session: Session<'_>) -> Result<Snapshot> {
    let mut app = lock(&session)?;
    app.backup_save()?;
    app.status()
}

#[tauri::command(async)]
fn restore_backup(session: Session<'_>) -> Result<Snapshot> {
    let mut app = lock(&session)?;
    app.restore_backup()?;
    app.status()
}

#[tauri::command(async)]
fn export_save(window: WebviewWindow, session: Session<'_>) -> Result<Option<Snapshot>> {
    let mut app = lock(&session)?;
    app.idle()?;
    let Some(file) = window
        .dialog()
        .file()
        .set_parent(&window)
        .set_title("Export Sonic Rush save to a new file")
        .add_filter("Sonic Rush save", &["sav"])
        .set_file_name("sonicrush-export.sav")
        .blocking_save_file()
    else {
        return Ok(None);
    };
    let target = file.into_path().map_err(|_| "Choose a local file.")?;
    app.export_save(&target)?;
    app.status().map(Some)
}

#[tauri::command(async)]
fn export_logs(window: WebviewWindow, session: Session<'_>) -> Result<Option<Snapshot>> {
    let mut app = lock(&session)?;
    app.idle()?;
    let Some(file) = window
        .dialog()
        .file()
        .set_parent(&window)
        .set_title("Export Sonic Rush logs")
        .add_filter("Text document", &["txt"])
        .set_file_name(backend::report_name())
        .blocking_save_file()
    else {
        return Ok(None);
    };
    let target = file.into_path().map_err(|_| "Choose a local file.")?;
    app.export_logs(&target).map(Some)
}

#[tauri::command(async)]
fn launch(session: Session<'_>) -> Result<Snapshot> {
    lock(&session)?.launch()
}

#[tauri::command(async)]
fn close_game(session: Session<'_>) -> Result<Snapshot> {
    lock(&session)?.close_game()
}

#[tauri::command(async)]
fn set_game_options(session: Session<'_>, options: backend::GameOptions) -> Result<Snapshot> {
    let mut app = lock(&session)?;
    app.set_game_options(options)?;
    app.status()
}

fn main() {
    let launcher = Launcher::locate().expect("Missing application directory");
    tauri::Builder::default()
        .manage(controller::Input::new(launcher.bin_dir()))
        .manage(Mutex::new(launcher))
        .on_window_event(|window, event| {
            if let tauri::WindowEvent::CloseRequested { api, .. } = event {
                // Do not orphan a running import or interrupt a mod transaction.
                if window.state::<Mutex<Launcher>>().try_lock().is_err() {
                    api.prevent_close();
                }
            }
        })
        .plugin(tauri_plugin_dialog::init())
        .invoke_handler(tauri::generate_handler![
            controller::controller_input,
            menu_backgrounds,
            status,
            pick_disc,
            import_rom,
            install_mod,
            set_order,
            remove_mod,
            open_mods,
            set_no_mods,
            pick_save,
            import_save,
            backup_save,
            restore_backup,
            export_save,
            export_logs,
            close_game,
            set_game_options,
            launch
        ])
        .run(tauri::generate_context!())
        .expect("Cannot start Tauri");
}
