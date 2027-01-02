use super::{disk_error, unique_id, Launcher, Result};
use serde::Serialize;
use std::fs::{self, File};
use std::io::{self, Read};
use std::path::Path;
use std::time::UNIX_EPOCH;

#[cfg(test)]
mod tests;

pub(super) const CURRENT: &str = "sonicrush.sav";
pub(super) const BACKUP: &str = "sonicrush.sav.bak";
pub(super) const BUSY: &str = "Save in use. Close the other game or finish the save transfer.";
const SIGNATURE: &[u8; 12] = b"sonic_rush_\0";
const STRIDE: usize = 0x320;
const DATA_SIZE: usize = 0x314;
const IMAGE_SIZE: usize = SIGNATURE.len() + 10 * STRIDE;
const MAX_IMPORT_SIZE: usize = 524_288 + 512;
const MAX_FOOTER_SIZE: usize = 512;
const DESMUME_FOOTER: &[u8] =
    b"|<--Snip above here to create a raw sav by excluding this DeSmuME savedata footer:";
const FORMAT_ERROR: &str =
    "Choose a valid Sonic Rush .sav or .dsv save file (PC, Android, or Nintendo DS).";

// The standalone Windows game locks byte zero of this same file for its
// lifetime. Keep the lock separate from the data replaced by atomic renames.
// The OS releases it on process exit, even when a launcher is killed.
fn lock_file(save: &Path, create: bool) -> io::Result<File> {
    let mut path = save.as_os_str().to_owned();
    path.push(".lock");
    File::options()
        .read(true)
        .write(true)
        .create(create)
        .truncate(false)
        .open(path)
}

pub(super) fn busy(save: &Path) -> bool {
    lock_file(save, false)
        .is_ok_and(|file| matches!(file.try_lock(), Err(fs::TryLockError::WouldBlock)))
}

fn lock(save: &Path) -> Result<File> {
    let file = lock_file(save, true).map_err(disk_error)?;
    file.try_lock().map_err(|e| match e {
        fs::TryLockError::WouldBlock => BUSY.to_owned(),
        fs::TryLockError::Error(e) => disk_error(e),
    })?;
    Ok(file)
}

pub(super) struct PendingImport {
    bytes: Vec<u8>,
    // No other launcher or game may change the current save while the user
    // decides whether to replace it. Cancellation drops the guard too.
    _guard: File,
}

fn word(slot: &[u8], offset: usize) -> u32 {
    u32::from_le_bytes(slot[offset..offset + 4].try_into().unwrap())
}

fn half(slot: &[u8], offset: usize) -> u16 {
    u16::from_le_bytes(slot[offset..offset + 2].try_into().unwrap())
}

// Mirrors SaveData_Validate. Do not let the game silently clamp imported records.
fn valid_records(s: &[u8]) -> bool {
    let valid_time = |offset| matches!(half(s, offset), 0..=36000 | 0xffff);
    s[0x0e] <= 99
        && s[0x66] <= 99
        && half(s, 0x0c) <= 26
        && half(s, 0x64) <= 28
        && s[0x0f] < 128
        && (0..21).all(|i| word(s, 0x10 + 4 * i) <= 999999 && word(s, 0x68 + 4 * i) <= 999999)
        && (0..105).all(|i| valid_time(0xd2 + 2 * i))
        && (0..20).all(|i| valid_time(0x1a8 + 2 * i))
        && s[0x1d0..0x1d3].iter().all(|&v| v <= 99)
        && s[0x1d4..DATA_SIZE]
            .chunks_exact(32)
            .all(|entry| entry[28] <= 10 && entry[29..32].iter().all(|&v| v <= 99))
}

// Same choice as SaveData_SelectLatestSlot and SaveData_ReadSlotPair in save.c.
// A damaged first copy can be recovered from its twin. Even a pair with two
// invalid CRCs participates in the counter comparison via the second copy.
fn validate(image: &[u8]) -> Result<u32> {
    if image.len() != IMAGE_SIZE || !image.starts_with(SIGNATURE) {
        return Err(FORMAT_ERROR.into());
    }
    let crc_ok = |s: &[u8]| word(s, 0) == crc32fast::hash(&s[4..DATA_SIZE]);
    let mut latest = 0;
    let mut counter = 0;
    let mut selected = &image[SIGNATURE.len()..];
    for (i, pair) in image[SIGNATURE.len()..]
        .chunks_exact(2 * STRIDE)
        .enumerate()
    {
        let slot = if crc_ok(pair) {
            &pair[..STRIDE]
        } else {
            &pair[STRIDE..]
        };
        let n = word(slot, 4);
        if i == 0 || n > counter {
            latest = i as u32;
            counter = n;
            selected = slot;
        }
    }
    if !crc_ok(selected) || counter.wrapping_sub(latest) % 5 != 0 || !valid_records(selected) {
        return Err(
            "The latest save record is damaged. Try another copy or restore a backup.".into(),
        );
    }
    Ok(counter)
}

fn is_padding(bytes: &[u8]) -> bool {
    bytes.iter().all(|&b| matches!(b, 0x00 | 0xff))
}

fn has_valid_trailer(trailer: &[u8]) -> bool {
    if trailer.is_empty() {
        return true;
    }
    if let Some(pos) = trailer
        .windows(DESMUME_FOOTER.len())
        .position(|w| w == DESMUME_FOOTER)
    {
        let end = pos + DESMUME_FOOTER.len();
        return matches!(trailer.get(end), Some(0x00 | b'|'))
            && trailer.len() - pos <= MAX_FOOTER_SIZE
            && is_padding(&trailer[..pos]);
    }
    is_padding(trailer)
}

fn normalize_import(bytes: &[u8]) -> Result<Vec<u8>> {
    if !(IMAGE_SIZE..=MAX_IMPORT_SIZE).contains(&bytes.len())
        || !has_valid_trailer(&bytes[IMAGE_SIZE..])
    {
        return Err(FORMAT_ERROR.into());
    }
    let core = &bytes[..IMAGE_SIZE];
    validate(core)?;
    Ok(core.to_vec())
}

// Never allocate based on a user-supplied file size. Read one extra byte to
// distinguish a valid image from an image with a trailer.
fn read_bounded(path: &Path, limit: usize) -> Result<Option<Vec<u8>>> {
    match path.symlink_metadata() {
        Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(None),
        Err(e) => return Err(disk_error(e)),
        Ok(meta) if !meta.is_file() => return Err("Choose a regular save file.".into()),
        _ => {}
    }
    let mut bytes = Vec::with_capacity(limit.min(IMAGE_SIZE + 1));
    File::open(path)
        .and_then(|f| f.take(limit as u64).read_to_end(&mut bytes))
        .map_err(disk_error)?;
    Ok(Some(bytes))
}

fn read_image(path: &Path) -> Result<Option<Vec<u8>>> {
    read_bounded(path, IMAGE_SIZE + 1)
}

fn checked(path: &Path) -> Result<Vec<u8>> {
    let bytes = read_image(path)?.ok_or("No save file was found.")?;
    validate(&bytes)?;
    Ok(bytes)
}

fn checked_import(path: &Path) -> Result<Vec<u8>> {
    let bytes = read_bounded(path, MAX_IMPORT_SIZE + 1)?.ok_or("No save file was found.")?;
    normalize_import(&bytes)
}

#[derive(Serialize, Clone)]
#[serde(tag = "status", rename_all = "lowercase")]
pub(super) enum SaveInfo {
    Missing,
    Unavailable,
    Damaged,
    Ready { modified: Option<u64> },
}

pub(super) fn info(path: &Path) -> SaveInfo {
    match read_image(path) {
        Ok(Some(bytes)) => match validate(&bytes) {
            Ok(_) => SaveInfo::Ready {
                modified: path
                    .metadata()
                    .and_then(|m| m.modified())
                    .ok()
                    .and_then(|t| t.duration_since(UNIX_EPOCH).ok())
                    .map(|t| t.as_secs()),
            },
            Err(_) => SaveInfo::Damaged,
        },
        Ok(None) => SaveInfo::Missing,
        Err(_) => SaveInfo::Unavailable,
    }
}

fn write_new(path: &Path, mut data: impl Read) -> Result<()> {
    let mut out = File::create_new(path).map_err(|e| {
        if e.kind() == io::ErrorKind::AlreadyExists {
            "This file already exists. Choose a new name.".to_owned()
        } else {
            disk_error(e)
        }
    })?;
    let result = io::copy(&mut data, &mut out).and_then(|_| out.sync_all());
    drop(out);
    if let Err(e) = result {
        let _ = fs::remove_file(path);
        return Err(disk_error(e));
    }
    Ok(())
}

// Stage on the same volume. Neither a short write nor a failed rename truncates
// the original. Use a fresh file even for a missing destination.
fn replace(path: &Path, bytes: &[u8]) -> Result<()> {
    let tmp = path.with_file_name(format!("sonicrush-{}.sav.tmp", unique_id()));
    write_new(&tmp, bytes)?;
    if let Err(e) = fs::rename(&tmp, path) {
        let _ = fs::remove_file(tmp);
        return Err(disk_error(e));
    }
    Ok(())
}

impl Launcher {
    pub fn prepare_import(&mut self, path: &Path) -> Result<String> {
        self.idle()?;
        self.pending_save = None;
        if busy(path) {
            return Err(BUSY.into());
        }
        let guard = lock(&self.root.join(CURRENT))?;
        let bytes = checked_import(path)?;
        // Preserve exactly what was checked, even if the removable drive is
        // disconnected while the user reads the confirmation.
        self.pending_save = Some(PendingImport {
            bytes,
            _guard: guard,
        });
        Ok(path
            .file_name()
            .unwrap_or_default()
            .to_string_lossy()
            .into_owned())
    }

    pub fn import_save(&mut self, confirm: bool) -> Result<()> {
        self.idle()?;
        let pending = self.pending_save.take().ok_or("Select a save first.")?;
        if confirm {
            let _backup_guard = lock(&self.root.join(BACKUP))?;
            self.install_save(&pending.bytes)?;
        }
        Ok(())
    }

    pub fn export_save(&mut self, path: &Path) -> Result<()> {
        self.idle()?;
        if !path
            .extension()
            .is_some_and(|s| s.eq_ignore_ascii_case("sav"))
        {
            return Err("Choose a file name ending in .sav.".into());
        }
        if busy(path) {
            return Err(BUSY.into());
        }
        let _guard = lock(&self.root.join(CURRENT))?;
        let bytes = checked(&self.root.join(CURRENT))?;
        write_new(path, bytes.as_slice())
    }

    pub fn backup_save(&mut self) -> Result<()> {
        self.idle()?;
        let _guard = lock(&self.root.join(CURRENT))?;
        let _backup_guard = lock(&self.root.join(BACKUP))?;
        let bytes = checked(&self.root.join(CURRENT))?;
        replace(&self.root.join(BACKUP), &bytes)
    }

    pub fn restore_backup(&mut self) -> Result<()> {
        self.idle()?;
        let _guard = lock(&self.root.join(CURRENT))?;
        let _backup_guard = lock(&self.root.join(BACKUP))?;
        let bytes = checked(&self.root.join(BACKUP))?;
        self.install_save(&bytes)
    }

    fn install_save(&self, bytes: &[u8]) -> Result<()> {
        let current = self.root.join(CURRENT);
        let Some(prior) = read_image(&current)? else {
            return replace(&current, bytes);
        };
        if prior == bytes {
            return Ok(());
        }
        if validate(&prior).is_err() {
            // Preserve the entire original, even if it exceeded the read limit.
            let damaged = self
                .root
                .join(format!("sonicrush-damaged-{}.sav", unique_id()));
            write_new(&damaged, File::open(&current).map_err(disk_error)?)?;
            return replace(&current, bytes);
        }

        // Keep the previous backup (which may be our restore source) until the
        // new current save has been committed. An interrupted swap always leaves
        // the old progress recoverable as a regular .sav beside the launcher.
        let backup = self.root.join(BACKUP);
        if backup.try_exists().map_err(disk_error)? {
            let meta = backup.symlink_metadata().map_err(disk_error)?;
            if !meta.is_file() || meta.permissions().readonly() {
                return Err("The backup is not writable. Check sonicrush.sav.bak.".into());
            }
        }
        let name = format!("sonicrush-previous-{}.sav", unique_id());
        let previous = self.root.join(&name);
        write_new(&previous, prior.as_slice())?;
        if let Err(e) = replace(&current, bytes) {
            let _ = fs::remove_file(previous);
            return Err(e);
        }
        fs::rename(previous, backup).map_err(|_| {
            format!(
                "Save replaced. Your previous save is in {name}. The backup could not be updated."
            )
        })
    }
}
