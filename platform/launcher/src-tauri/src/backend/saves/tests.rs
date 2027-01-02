use super::*;
use crate::backend::tests::isolated;

fn seal(slot: &mut [u8]) {
    let crc = crc32fast::hash(&slot[4..DATA_SIZE]);
    slot[..4].copy_from_slice(&crc.to_le_bytes());
}

fn image(counter: u32) -> Vec<u8> {
    let mut data = vec![0xff; IMAGE_SIZE];
    data[..12].copy_from_slice(SIGNATURE);
    for (index, slot) in data[12..].chunks_exact_mut(STRIDE).enumerate() {
        slot[..DATA_SIZE].fill(0);
        if index / 2 == (counter % 5) as usize {
            slot[4..8].copy_from_slice(&counter.to_le_bytes());
        }
        slot[0xe] = 2;
        slot[0x66] = 2;
        slot[0xd2..0x1a4].fill(0xff);
        slot[0x1a8..0x1d0].fill(0xff);
        seal(slot);
    }
    data
}

#[test]
fn accepts_the_game_format_and_twin_recovery() {
    let mut bytes = image(0);
    assert_eq!(bytes.len(), 8012);
    assert_eq!(word(&bytes, 12), 0x417f18b5); // SaveData_SetDefaults
    assert_eq!(validate(&bytes), Ok(0));
    assert!(validate(&bytes[1..]).is_err());
    bytes.push(1);
    assert!(validate(&bytes).is_err());
    bytes.pop();
    bytes[0] ^= 1;
    assert!(validate(&bytes).is_err());

    let mut bytes = image(12);
    let latest = 12 + 4 * STRIDE;
    bytes[latest + DATA_SIZE] ^= 1;
    assert_eq!(validate(&bytes), Ok(12));
    bytes[latest + 32] ^= 1;
    assert_eq!(validate(&bytes), Ok(12));
    bytes[latest + STRIDE] ^= 1;
    assert!(validate(&bytes).is_err());
}

#[test]
fn rejects_invalid_counter_rotation_and_invalid_progress_with_good_crc() {
    for (offset, value) in [
        (4, 6),
        (0xc, 27),
        (0x66, 100),
        (0xf, 128),
        (0x1f0, 11),
        (0x1d0, 100),
    ] {
        let mut bytes = image(5);
        let slot = &mut bytes[12..];
        slot[offset] = value;
        seal(slot);
        assert!(validate(&bytes).is_err(), "offset {offset}");
    }
}

#[test]
fn imports_only_confirmed_bytes_and_rotates_backups() {
    let (root, mut app) = isolated("save-import");
    let current = root.0.join(CURRENT);
    let backup = root.0.join(BACKUP);
    let source = root.0.join("Мой файл.sav");
    fs::write(&current, image(11)).unwrap();
    app.backup_save().unwrap();
    fs::write(&current, image(12)).unwrap();
    fs::write(&source, image(13)).unwrap();
    app.prepare_import(&source).unwrap();
    app.import_save(false).unwrap();
    assert!(app.import_save(true).is_err());
    assert_eq!(checked(&current).unwrap(), image(12));
    assert_eq!(checked(&backup).unwrap(), image(11));

    app.prepare_import(&source).unwrap();
    fs::write(&source, b"changed after selection").unwrap();
    app.import_save(true).unwrap();
    assert_eq!(checked(&current).unwrap(), image(13));
    assert_eq!(checked(&backup).unwrap(), image(12));
    app.prepare_import(&current).unwrap();
    app.import_save(true).unwrap();
    assert_eq!(checked(&backup).unwrap(), image(12));
    app.restore_backup().unwrap();
    assert_eq!(checked(&current).unwrap(), image(12));
    assert_eq!(checked(&backup).unwrap(), image(13));
    app.restore_backup().unwrap();
    assert_eq!(checked(&current).unwrap(), image(13));
    assert_eq!(checked(&backup).unwrap(), image(12));
    assert!(app.prepare_import(&source).is_err());
    assert!(app.export_save(&source).is_err());
    assert!(app.export_save(&root.0.join("bad.txt")).is_err());
    assert_eq!(fs::read(&source).unwrap(), b"changed after selection");
    let export = root.0.join("Export.SAV");
    app.export_save(&export).unwrap();
    assert_eq!(checked(&export).unwrap(), image(13));
}

#[test]
fn damaged_save_is_preserved_in_full_and_valid_backup_survives() {
    let (root, mut app) = isolated("save-damaged");
    let current = root.0.join(CURRENT);
    let backup = root.0.join(BACKUP);
    fs::write(&backup, image(7)).unwrap();
    let bad = vec![0xaa; IMAGE_SIZE + 500];
    fs::write(&current, &bad).unwrap();
    assert!(matches!(info(&current), SaveInfo::Damaged));
    assert!(app.backup_save().is_err());
    assert!(app.export_save(&root.0.join("out.sav")).is_err());
    app.restore_backup().unwrap();
    assert_eq!(checked(&current).unwrap(), image(7));
    assert_eq!(checked(&backup).unwrap(), image(7));
    let copy = fs::read_dir(&root.0)
        .unwrap()
        .flatten()
        .find(|f| {
            f.file_name()
                .to_string_lossy()
                .starts_with("sonicrush-damaged-")
        })
        .unwrap();
    assert_eq!(fs::read(copy.path()).unwrap(), bad);
}

#[test]
fn failed_backup_or_bad_input_never_overwrites_current() {
    let (root, mut app) = isolated("save-failed");
    let current = root.0.join(CURRENT);
    let backup = root.0.join(BACKUP);
    let source = root.0.join("new.sav");
    fs::write(&current, image(1)).unwrap();
    fs::write(&backup, b"bad").unwrap();
    assert!(app.restore_backup().is_err());
    fs::remove_file(&backup).unwrap();
    fs::create_dir(&backup).unwrap();
    fs::write(&source, image(3)).unwrap();
    app.prepare_import(&source).unwrap();
    assert!(app.import_save(true).is_err());
    assert!(app.backup_save().is_err());
    assert_eq!(checked(&current).unwrap(), image(1));
    assert!(!fs::read_dir(&root.0)
        .unwrap()
        .flatten()
        .any(|f| f.path().extension().is_some_and(|e| e == "tmp")));
}

#[test]
fn second_launcher_cannot_change_save_during_confirmation() {
    let (root, mut first) = isolated("launcher-lock");
    let mut second = Launcher::from_dir(&root.0);
    assert_eq!(second.root, root.0);
    let path = root.0.join(CURRENT);
    let source = root.0.join("incoming.sav");
    fs::write(&path, image(8)).unwrap();
    fs::write(&source, image(9)).unwrap();
    first.prepare_import(&source).unwrap();
    assert!(busy(&path));
    assert!(second.status().unwrap().running);
    assert_eq!(second.prepare_import(&source).unwrap_err(), BUSY);
    assert_eq!(second.backup_save().unwrap_err(), BUSY);
    assert_eq!(second.restore_backup().unwrap_err(), BUSY);
    assert_eq!(
        second.export_save(&root.0.join("out.sav")).unwrap_err(),
        BUSY
    );
    assert!(second.launch().is_err());
    assert!(lock(&root.0.join("another.sav")).is_ok());
    first.import_save(false).unwrap();
    assert!(!busy(&path));
    let backup = lock(&root.0.join(BACKUP)).unwrap();
    assert_eq!(second.backup_save().unwrap_err(), BUSY);
    drop(backup);
    second.backup_save().unwrap();
    second.prepare_import(&source).unwrap();
    drop(second);
    assert!(!busy(&path));
    assert_eq!(checked(&path).unwrap(), image(8));
}

#[cfg(windows)]
#[test]
#[ignore = "requires a freshly built Windows game in build/pc and build/disc"]
fn game_save_lock() {
    use std::process::Stdio;
    use std::time::{Duration, Instant};

    let (root, mut app) = isolated("game-lock");
    let current = root.0.join(CURRENT);
    let custom = root.0.join("Другая игра.sav");
    let disc = app.bin.parent().unwrap().join("disc");
    assert!(disc.join("player/physics.bin").is_file());
    fs::write(&current, image(8)).unwrap();
    fs::write(&custom, image(9)).unwrap();

    let game = |app: &Launcher, frames: &str| {
        let mut cmd = app.command("sonicrush").unwrap();
        cmd.args(["--headless", "--no-mods", "--max-frames", frames, "--data"])
            .arg(&disc)
            .stdout(Stdio::null())
            .stderr(Stdio::null());
        cmd
    };

    // A launcher has the save open, including a save chosen via --save.
    let current_lock = lock(&current).unwrap();
    let custom_lock = lock(&custom).unwrap();
    assert_eq!(game(&app, "1").status().unwrap().code(), Some(73));
    for target in [Path::new(r".\sonicrush.sav"), &current, &custom] {
        let exit = game(&app, "1").arg("--save").arg(target).status().unwrap();
        assert_eq!(exit.code(), Some(73), "{}", target.display());
    }
    assert!(!root.0.join("sonicrush.log").exists());
    assert_eq!(checked(&current).unwrap(), image(8));
    assert_eq!(checked(&custom).unwrap(), image(9));
    drop(current_lock);

    // A game started without Tauri owns the default path. The custom save
    // remains locked by the launcher and must not interfere with it.
    let mut child = game(&app, "180").spawn().unwrap();
    let deadline = Instant::now() + Duration::from_secs(15);
    while !busy(&current) && Instant::now() < deadline {
        assert!(child.try_wait().unwrap().is_none());
        std::thread::sleep(Duration::from_millis(5));
    }
    assert!(busy(&current));
    assert_eq!(app.backup_save().unwrap_err(), BUSY);
    assert_eq!(app.prepare_import(&custom).unwrap_err(), BUSY);
    assert_eq!(
        game(&app, "1")
            .arg("--save")
            .arg(&current)
            .status()
            .unwrap()
            .code(),
        Some(73)
    );
    assert!(child.wait().unwrap().success());
    assert!(!busy(&current));
    app.backup_save().unwrap();
    drop(custom_lock);
    assert!(!busy(&custom));
}

#[test]
#[ignore = "set SR_TRANSFER_IN and SR_TRANSFER_OUT to .sav file names under build/transfer"]
fn transfer_fixture() {
    let dir = Path::new(env!("CARGO_MANIFEST_DIR"))
        .ancestors()
        .nth(3)
        .unwrap()
        .join("build/transfer");
    let path = |key| {
        let name = std::env::var(key).unwrap();
        assert_eq!(Path::new(&name).file_name().unwrap(), name.as_str());
        dir.join(name)
    };
    let source = path("SR_TRANSFER_IN");
    let target = path("SR_TRANSFER_OUT");
    let (root, mut app) = isolated("transfer");
    app.prepare_import(&source).unwrap();
    app.import_save(true).unwrap();
    let bytes = checked(&source).unwrap();
    assert_eq!(fs::read(root.0.join(CURRENT)).unwrap(), bytes);
    app.backup_save().unwrap();
    assert_eq!(checked(&root.0.join(BACKUP)).unwrap(), bytes);
    app.export_save(&target).unwrap();
    assert_eq!(checked(&target).unwrap(), bytes);
    println!(
        "Imported and exported {} bytes, counter {}",
        bytes.len(),
        validate(&bytes).unwrap()
    );
}

#[test]
fn imports_and_normalizes_ds_sav_and_desmume_dsv_formats() {
    let (root, mut app) = isolated("save-ds-import");
    let current = root.0.join(CURRENT);
    let base = image(4);

    // 8 KiB (8,192-byte) DS EEPROM .sav padded with 0xFF and 0x00.
    for (name, fill) in [("eeprom_ff.sav", 0xffu8), ("eeprom_00.sav", 0x00u8)] {
        let mut padded = base.clone();
        padded.resize(8192, fill);
        let src = root.0.join(name);
        fs::write(&src, &padded).unwrap();
        app.prepare_import(&src).unwrap();
        app.import_save(true).unwrap();
        let saved = fs::read(&current).unwrap();
        assert_eq!(saved.len(), IMAGE_SIZE);
        assert_eq!(saved, base);
    }

    // 8,314-byte real DeSmuME .dsv (8,192-byte EEPROM + 122-byte NUL-terminated footer).
    let mut dsv = image(5);
    dsv.resize(8192, 0xff);
    let mut footer = DESMUME_FOOTER.to_vec();
    footer.push(0x00);
    footer.resize(122 - 16, 0);
    footer.extend_from_slice(b"|-DESMUME SAVE-|");
    dsv.extend_from_slice(&footer);
    assert_eq!(dsv.len(), 8314);
    let dsv_path = root.0.join("desmume.dsv");
    fs::write(&dsv_path, &dsv).unwrap();
    app.prepare_import(&dsv_path).unwrap();
    app.import_save(true).unwrap();
    let saved = fs::read(&current).unwrap();
    assert_eq!(saved.len(), IMAGE_SIZE);
    assert_eq!(saved, image(5));

    // Also accept pipe-terminated footer variants.
    let mut dsv_pipe = image(5);
    dsv_pipe.resize(8192, 0xff);
    let mut pipe_footer = DESMUME_FOOTER.to_vec();
    pipe_footer.push(b'|');
    pipe_footer.resize(122, 0);
    dsv_pipe.extend_from_slice(&pipe_footer);
    let dsv_pipe_path = root.0.join("desmume_pipe.dsv");
    fs::write(&dsv_pipe_path, &dsv_pipe).unwrap();
    app.prepare_import(&dsv_pipe_path).unwrap();
    app.import_save(true).unwrap();
    assert_eq!(fs::read(&current).unwrap(), image(5));

    // 64 KiB (65,536-byte) padded DS .sav.
    let mut flash = image(6);
    flash.resize(65536, 0xff);
    let flash_path = root.0.join("flash64k.sav");
    fs::write(&flash_path, &flash).unwrap();
    app.prepare_import(&flash_path).unwrap();
    app.import_save(true).unwrap();
    let saved = fs::read(&current).unwrap();
    assert_eq!(saved.len(), IMAGE_SIZE);
    assert_eq!(saved, image(6));

    // 524,288-byte padded save + DeSmuME footer (exact ceiling region).
    let mut big_dsv = image(7);
    big_dsv.resize(524_288, 0xff);
    big_dsv.extend_from_slice(&footer);
    assert!(big_dsv.len() <= MAX_IMPORT_SIZE);
    let big_dsv_path = root.0.join("big.dsv");
    fs::write(&big_dsv_path, &big_dsv).unwrap();
    app.prepare_import(&big_dsv_path).unwrap();
    app.import_save(true).unwrap();
    assert_eq!(fs::read(&current).unwrap(), image(7));

    // Reject garbage trailing bytes, garbage before footer, overlong footer,
    // corrupted CRC inside the core image, oversized files, and truncated files.
    let mut garbage_tail = image(8);
    garbage_tail.resize(8192, 0xff);
    garbage_tail[8100] = 0x42;

    let mut garbage_before_footer = image(8);
    garbage_before_footer.resize(8192, 0xff);
    garbage_before_footer[8050] = 0x13;
    garbage_before_footer.extend_from_slice(&footer);

    let mut overlong_footer = image(8);
    overlong_footer.resize(8192, 0xff);
    overlong_footer.extend_from_slice(DESMUME_FOOTER);
    overlong_footer.push(0x00);
    overlong_footer.resize(8192 + MAX_FOOTER_SIZE + 1, 0);

    let mut bad_crc = image(8);
    let latest = SIGNATURE.len() + 3 * 2 * STRIDE;
    bad_crc[latest + 20] ^= 1;
    bad_crc[latest + STRIDE + 20] ^= 1;
    bad_crc.resize(8192, 0xff);

    let mut oversized = image(8);
    oversized.resize(MAX_IMPORT_SIZE + 1, 0xff);

    let truncated = image(8)[..IMAGE_SIZE - 1].to_vec();

    for (name, invalid) in [
        ("garbage_tail.sav", garbage_tail),
        ("garbage_before_footer.dsv", garbage_before_footer),
        ("overlong_footer.dsv", overlong_footer),
        ("bad_crc.sav", bad_crc),
        ("oversized.sav", oversized),
        ("truncated.sav", truncated),
    ] {
        let src = root.0.join(name);
        fs::write(&src, &invalid).unwrap();
        assert!(app.prepare_import(&src).is_err(), "{name} should be rejected");
    }
    // Current save remains unchanged after all rejected imports.
    assert_eq!(fs::read(&current).unwrap(), image(7));
    // Strict validate() still rejects padded internal images.
    let mut padded_internal = image(7);
    padded_internal.resize(8192, 0xff);
    assert!(validate(&padded_internal).is_err());
}
