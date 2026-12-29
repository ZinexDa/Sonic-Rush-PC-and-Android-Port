//! The launcher's controller loop is independent of the game process. All SDL
//! calls stay on one thread. Closing the input session joins it before PLAY.
use std::path::Path;
use tauri::{State, WebviewWindow};

#[cfg(windows)]
mod sdl;

pub struct Input {
    #[cfg(windows)]
    dir: std::path::PathBuf,
    #[cfg(windows)]
    reader: std::sync::Mutex<Option<Reader>>,
}

impl Input {
    pub fn new(_dir: &Path) -> Self {
        Self {
            #[cfg(windows)]
            dir: _dir.to_owned(),
            #[cfg(windows)]
            reader: std::sync::Mutex::default(),
        }
    }
}

#[cfg(windows)]
struct Reader {
    stop: std::sync::mpsc::Sender<()>,
    thread: Option<std::thread::JoinHandle<()>>,
}

#[cfg(windows)]
impl Drop for Reader {
    fn drop(&mut self) {
        let _ = self.stop.send(());
        if let Some(thread) = self.thread.take() {
            let _ = thread.join();
        }
    }
}

#[tauri::command(async)]
pub fn controller_input(
    window: WebviewWindow,
    input: State<'_, Input>,
    generation: u32,
    enabled: bool,
) -> bool {
    #[cfg(not(windows))]
    {
        let _ = (window, input, enabled, generation);
        false
    }
    #[cfg(windows)]
    {
        use std::{sync::mpsc, thread, time::Duration};
        use tauri::Emitter;

        let Ok(mut reader) = input.reader.lock() else {
            return false;
        };
        *reader = None;
        if !enabled {
            return true;
        }
        let dir = input.dir.clone();
        let (stop, quit) = mpsc::channel();
        let (ready, init) = mpsc::channel();
        let start = thread::Builder::new()
            .name("gamepads".into())
            .spawn(move || {
                let Some(mut pads) = sdl::Controllers::start(&dir) else {
                    return; // Missing/incompatible SDL2.dll. Use WebView gamepads.
                };
                let _ = ready.send(());
                let mut last = None;
                loop {
                    let (count, mask) = pads.sample();
                    if last != Some((count, mask)) {
                        if window
                            .emit("controller-state", (generation, count, mask))
                            .is_err()
                        {
                            break;
                        }
                        last = Some((count, mask));
                    }
                    let period = if count == 0 { 150 } else { 12 };
                    if quit.recv_timeout(Duration::from_millis(period))
                        != Err(mpsc::RecvTimeoutError::Timeout)
                    {
                        break;
                    }
                }
            });
        if let Ok(thread) = start {
            if init.recv().is_ok() {
                *reader = Some(Reader {
                    stop,
                    thread: Some(thread),
                });
                return true;
            }
        }
        false
    }
}
