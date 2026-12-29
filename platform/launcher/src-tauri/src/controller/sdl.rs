//! SDL2's C ABI, loaded from the same directory as sonicrush.exe. Dynamic
//! linking keeps imports, troubleshooting and keyboard navigation usable
//! even when the game DLL is missing or the wrong version.
use std::{ffi::c_void, os::windows::ffi::OsStrExt, path::Path, time::Instant};
use windows_sys::Win32::{
    Foundation::{FreeLibrary, HMODULE},
    System::LibraryLoader::{
        GetProcAddress, LoadLibraryExW, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR,
        LOAD_LIBRARY_SEARCH_SYSTEM32,
    },
};

#[cfg(test)]
mod tests;

type Handle = *mut c_void;
type DeviceId = i32;

// Values shared with web/controller.js. The four low bits follow SDL_HAT_*.
const UP: u16 = 1;
const RIGHT: u16 = 2;
const DOWN: u16 = 4;
const LEFT: u16 = 8;
const A: u16 = 16;
const B: u16 = 32;
const START: u16 = 64;
const LB: u16 = 128;
const RB: u16 = 256;
const REFRESH: u16 = 512;

struct Dll(HMODULE);

impl Drop for Dll {
    fn drop(&mut self) {
        // SAFETY: the handle is owned by this object and survives SDL_Quit.
        unsafe { FreeLibrary(self.0) };
    }
}

macro_rules! api {
    ($( $name:ident ( $($arg:ty),* ) -> $out:ty; )+) => {
        #[allow(non_snake_case)]
        struct Api {
            _dll: Dll,
            $( $name: unsafe extern "C" fn($($arg),*) -> $out, )+
        }
        impl Api {
            fn load(dir: &Path) -> Option<Self> {
                if !dir.is_absolute() { return None; }
                let path: Vec<_> = dir.join("SDL2.dll").as_os_str().encode_wide().chain([0]).collect();
                // SAFETY: NUL-terminated absolute path. Do not search PATH or cwd.
                let module = unsafe { LoadLibraryExW(path.as_ptr(), std::ptr::null_mut(),
                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32) };
                if module.is_null() { return None; }
                let dll = Dll(module);
                // SAFETY: ABI and signatures from SDL2 headers. Missing functions
                // abort startup; the Dll guard also runs on these early returns.
                Some(unsafe { Self {
                    $( $name: std::mem::transmute::<unsafe extern "system" fn() -> isize,
                        unsafe extern "C" fn($($arg),*) -> $out>(
                            GetProcAddress(module, concat!(stringify!($name), "\0").as_ptr())?
                        ), )+
                    _dll: dll,
                }})
            }
        }
    };
}

api! {
    SDL_Init(u32) -> i32;
    SDL_Quit() -> ();
    SDL_RWFromConstMem(*const c_void, i32) -> Handle;
    SDL_GameControllerAddMappingsFromRW(Handle, i32) -> i32;
    SDL_NumJoysticks() -> i32;
    SDL_JoystickUpdate() -> ();
    SDL_FlushEvents(u32, u32) -> ();
    SDL_JoystickGetDeviceInstanceID(i32) -> DeviceId;
    SDL_JoystickGetDeviceType(i32) -> i32;
    SDL_JoystickOpen(i32) -> Handle;
    SDL_JoystickClose(Handle) -> ();
    SDL_JoystickGetAttached(Handle) -> i32;
    SDL_JoystickNumAxes(Handle) -> i32;
    SDL_JoystickNumButtons(Handle) -> i32;
    SDL_JoystickNumHats(Handle) -> i32;
    SDL_JoystickGetAxis(Handle, i32) -> i16;
    SDL_JoystickGetHat(Handle, i32) -> u8;
    SDL_JoystickGetButton(Handle, i32) -> u8;
    SDL_IsGameController(i32) -> i32;
    SDL_GameControllerOpen(i32) -> Handle;
    SDL_GameControllerGetJoystick(Handle) -> Handle;
    SDL_GameControllerClose(Handle) -> ();
    SDL_GameControllerGetAxis(Handle, i32) -> i16;
    SDL_GameControllerGetButton(Handle, i32) -> u8;
}

struct Pad {
    id: DeviceId,
    joystick: Handle,
    mapped: Option<Handle>,
    buttons: i32,
    axes: i32,
    hats: i32,
    held: u16,
    blocked: u16,
}

impl Pad {
    // SAFETY: caller owns the SDL context, calls only on its reader thread
    // and closes each successful open once before quitting.
    unsafe fn open(api: &Api, i: i32, id: DeviceId) -> Option<Self> {
        let mut mapped = None;
        let joystick = if (api.SDL_IsGameController)(i) != 0 {
            let controller = (api.SDL_GameControllerOpen)(i);
            if controller.is_null() {
                return None;
            }
            mapped = Some(controller);
            (api.SDL_GameControllerGetJoystick)(controller)
        } else {
            // Unknown / GAMECONTROLLER only. Avoid reading wheels as menus.
            if !matches!((api.SDL_JoystickGetDeviceType)(i), 0 | 1) {
                return None;
            }
            (api.SDL_JoystickOpen)(i)
        };
        if joystick.is_null() {
            if let Some(c) = mapped {
                (api.SDL_GameControllerClose)(c);
            }
            return None;
        }
        let pad = Self {
            id,
            joystick,
            mapped,
            buttons: (api.SDL_JoystickNumButtons)(joystick),
            axes: (api.SDL_JoystickNumAxes)(joystick),
            hats: (api.SDL_JoystickNumHats)(joystick),
            held: 0,
            blocked: u16::MAX,
        };
        if mapped.is_none() && (pad.buttons < 2 || (pad.axes < 2 && pad.hats == 0)) {
            pad.close(api);
            return None;
        }
        Some(pad)
    }

    unsafe fn close(&self, api: &Api) {
        match self.mapped {
            Some(c) => (api.SDL_GameControllerClose)(c),
            None => (api.SDL_JoystickClose)(self.joystick),
        }
    }

    unsafe fn sample(&mut self, api: &Api) -> u16 {
        let mut mask = 0;
        let (x, y) = if let Some(c) = self.mapped {
            for (i, bit) in [
                (0, A),
                (1, B),
                (3, REFRESH),
                (4, B),
                (6, START),
                (9, LB),
                (10, RB),
                (11, UP),
                (12, DOWN),
                (13, LEFT),
                (14, RIGHT),
            ] {
                if (api.SDL_GameControllerGetButton)(c, i) != 0 {
                    mask |= bit;
                }
            }
            (
                (api.SDL_GameControllerGetAxis)(c, 0),
                (api.SDL_GameControllerGetAxis)(c, 1),
            )
        } else {
            let joy = self.joystick;
            if self.hats > 0 {
                mask |= (api.SDL_JoystickGetHat)(joy, 0) as u16 & 15;
            }
            let back = if self.buttons >= 10 { 8 } else { 6 };
            for (i, bit) in [
                (0, A),
                (1, B),
                (3, REFRESH),
                (4, LB),
                (5, RB),
                (back, B),
                (back + 1, START),
            ] {
                if i < self.buttons && (api.SDL_JoystickGetButton)(joy, i) != 0 {
                    mask |= bit;
                }
            }
            if self.axes >= 2 {
                (
                    (api.SDL_JoystickGetAxis)(joy, 0),
                    (api.SDL_JoystickGetAxis)(joy, 1),
                )
            } else {
                (0, 0)
            }
        };
        if mask & 15 == 0 {
            mask |= stick(x, y, self.held);
        }
        self.held = mask;
        // A button held during connect, focus return or game exit cannot
        // activate the menu until that individual control has been released.
        self.blocked &= mask;
        mask & !self.blocked
    }
}

fn stick(x: i16, y: i16, held: u16) -> u16 {
    let (xx, yy) = (x.unsigned_abs(), y.unsigned_abs());
    let (strength, bit) = if xx > yy {
        (xx, if x > 0 { RIGHT } else { LEFT })
    } else {
        (yy, if y > 0 { DOWN } else { UP })
    };
    if strength >= if held & bit != 0 { 11000 } else { 18000 } {
        bit
    } else {
        0
    }
}

pub struct Controllers {
    api: Api,
    pads: Vec<Pad>,
    scan: Option<Instant>,
}

impl Controllers {
    pub fn start(dir: &Path) -> Option<Self> {
        let api = Api::load(dir)?;
        // SAFETY: SDL_INIT_GAMECONTROLLER implies JOYSTICK and EVENTS. This
        // process has no other SDL users. No video subsystem or window is needed.
        unsafe {
            if (api.SDL_Init)(0x2000) != 0 {
                (api.SDL_Quit)();
                return None;
            }
        }
        let controllers = Self {
            api,
            pads: Vec::new(),
            scan: None,
        };
        for file in ["gamecontrollerdb.txt", "gamecontrollerdb.user.txt"] {
            controllers.add_mappings(&dir.join(file));
        }
        // Inline SDL_GAMECONTROLLERCONFIG overrides have SDL's user priority,
        // above both these file mappings and the explicit env file.
        if let Some(file) = std::env::var_os("SDL_GAMECONTROLLERCONFIG_FILE") {
            controllers.add_mappings(Path::new(&file));
        }
        Some(controllers)
    }

    fn add_mappings(&self, path: &Path) {
        let Ok(data) = std::fs::read(path) else {
            return;
        };
        let Ok(size) = i32::try_from(data.len()) else {
            return;
        };
        // SAFETY: SDL reads synchronously and frees the RW handle on return.
        unsafe {
            let rw = (self.api.SDL_RWFromConstMem)(data.as_ptr().cast(), size);
            if !rw.is_null() {
                (self.api.SDL_GameControllerAddMappingsFromRW)(rw, 1);
            }
        }
    }

    pub fn sample(&mut self) -> (usize, u16) {
        let api = &self.api;
        // SAFETY: every pad is owned by this context until detached or dropped.
        unsafe {
            (api.SDL_JoystickUpdate)();
            (api.SDL_FlushEvents)(0, 0xffff);
            self.pads.retain(|pad| {
                if (api.SDL_JoystickGetAttached)(pad.joystick) != 0 {
                    return true;
                }
                pad.close(api);
                false
            });
            if self.scan.is_none_or(|at| at.elapsed().as_millis() >= 200) {
                self.scan = Some(Instant::now());
                for i in 0..(api.SDL_NumJoysticks)() {
                    let id = (api.SDL_JoystickGetDeviceInstanceID)(i);
                    if id >= 0 && !self.pads.iter().any(|pad| pad.id == id) {
                        if let Some(pad) = Pad::open(api, i, id) {
                            self.pads.push(pad);
                        }
                    }
                }
            }
            let mask = self.pads.iter_mut().fold(0, |m, p| m | p.sample(api));
            (self.pads.len(), mask)
        }
    }
}

impl Drop for Controllers {
    fn drop(&mut self) {
        // SAFETY: all pad references are released before unloading SDL.
        unsafe {
            for pad in self.pads.drain(..) {
                pad.close(&self.api);
            }
            (self.api.SDL_Quit)();
        }
    }
}
