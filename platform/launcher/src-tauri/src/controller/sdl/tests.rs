use super::*;

#[test]
fn stick_cardinals_with_dead_zone() {
    assert_eq!(stick(15_000, 0, 0), 0);
    assert_eq!(stick(21_000, 0, 0), RIGHT);
    assert_eq!(stick(15_000, 0, RIGHT), RIGHT);
    assert_eq!(stick(8_000, 0, RIGHT), 0);
    assert_eq!(stick(i16::MIN, 1, RIGHT), LEFT);
    assert_eq!(stick(21_000, i16::MIN, 0), UP);
    assert_eq!(stick(0, i16::MAX, 0), DOWN);
}

#[test]
#[ignore = "requires the Windows build of SDL2.dll with SDL virtual joystick support"]
fn virtual_gamepads() {
    use std::{env, fs};
    let root = Path::new(env!("CARGO_MANIFEST_DIR"))
        .ancestors()
        .nth(3)
        .unwrap();
    let path = env::temp_dir().join(format!("rush-launcher-pads-{}", std::process::id()));
    fs::create_dir(&path).unwrap();
    assert!(Controllers::start(&path).is_none());
    fs::copy(root.join("build/pc/SDL2.dll"), path.join("SDL2.dll")).unwrap();
    fs::copy(
        root.join("platform/controllerdb/gamecontrollerdb.txt"),
        path.join("gamecontrollerdb.txt"),
    )
    .unwrap();
    fs::write(
        path.join("gamecontrollerdb.user.txt"),
        "03000000fecd0000efab000000000000,Test custom pad,a:b7,b:b6,platform:Windows,\n",
    )
    .unwrap();
    let mut s = Controllers::start(&path).unwrap();
    // SAFETY: SDL declarations from SDL_joystick.h. All handles and
    // function pointers in this block are scoped to this test's context.
    unsafe {
        macro_rules! import {
            ($name:literal,$ty:ty) => {
                std::mem::transmute::<unsafe extern "system" fn() -> isize, $ty>(
                    GetProcAddress(s.api._dll.0, concat!($name, "\0").as_ptr()).unwrap(),
                )
            };
        }
        let attach = import!(
            "SDL_JoystickAttachVirtual",
            unsafe extern "C" fn(i32, i32, i32, i32) -> i32
        );
        let detach = import!(
            "SDL_JoystickDetachVirtual",
            unsafe extern "C" fn(i32) -> i32
        );
        let press = import!(
            "SDL_JoystickSetVirtualButton",
            unsafe extern "C" fn(Handle, i32, u8) -> i32
        );
        let axis = import!(
            "SDL_JoystickSetVirtualAxis",
            unsafe extern "C" fn(Handle, i32, i16) -> i32
        );
        let hat = import!(
            "SDL_JoystickSetVirtualHat",
            unsafe extern "C" fn(Handle, i32, u8) -> i32
        );
        let count = import!(
            "SDL_GameControllerNumMappings",
            unsafe extern "C" fn() -> i32
        );
        let map = import!(
            "SDL_GameControllerMappingForIndex",
            unsafe extern "C" fn(i32) -> *mut i8
        );
        let free = import!("SDL_free", unsafe extern "C" fn(*mut c_void));
        assert!(count() > 500, "bundled mapping database missing");
        assert!(
            (0..count()).any(|i| {
                let entry = map(i);
                let custom = !entry.is_null()
                    && std::ffi::CStr::from_ptr(entry)
                        .to_bytes()
                        .windows(15)
                        .any(|s| s == b"Test custom pad");
                free(entry.cast());
                custom
            }),
            "user database missing"
        );
        println!("SDL mappings with test profile: {}", count());
        let (n, _) = s.sample();
        for mapped in [true, false, true] {
            let i = attach(mapped as i32, 2, if mapped { 15 } else { 10 }, 1);
            assert!(i >= 0);
            let joy = (s.api.SDL_JoystickOpen)(i);
            assert!(!joy.is_null());
            assert_eq!(press(joy, 0, 1), 0);
            s.scan = None;
            // Held confirm during connect must not become a fresh press.
            assert_eq!(s.sample().0, n + 1);
            assert_eq!(s.pads.last().unwrap().mapped.is_some(), mapped);
            assert_eq!(s.pads.last_mut().unwrap().sample(&s.api), 0);
            press(joy, 0, 0);
            s.sample();
            for (button, mask) in [
                (0, A),
                (1, B),
                (3, REFRESH),
                (if mapped { 6 } else { 9 }, START),
                (if mapped { 9 } else { 4 }, LB),
                (if mapped { 10 } else { 5 }, RB),
            ] {
                press(joy, button, 1);
                s.sample();
                assert_eq!(s.pads.last_mut().unwrap().sample(&s.api), mask);
                press(joy, button, 0);
                s.sample();
            }
            axis(joy, 0, i16::MIN);
            s.sample();
            assert_eq!(s.pads.last_mut().unwrap().sample(&s.api), LEFT);
            axis(joy, 0, 0);
            if mapped {
                press(joy, 11, 1);
            } else {
                hat(joy, 0, 1);
            }
            s.sample();
            assert_eq!(s.pads.last_mut().unwrap().sample(&s.api), UP);
            (s.api.SDL_JoystickClose)(joy);
            assert_eq!(detach(i), 0);
            assert_eq!(s.sample().0, n);
        }
    }
    drop(s);
    for f in [
        "SDL2.dll",
        "gamecontrollerdb.txt",
        "gamecontrollerdb.user.txt",
    ] {
        fs::remove_file(path.join(f)).unwrap();
    }
    fs::remove_dir(path).unwrap();
}
