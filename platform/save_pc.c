/* File-backed save storage replacing Dreamcast VMU (save/save_vmu.c).
 * Reads and writes the raw DS-compatible SAVE_IMAGE_SIZE (8012-byte) backup image. */
#define SRDC_NO_FOPEN_WRAP
#define SRDC_NO_MEMALIGN_WRAP

#include "platform.h"
#include "mods/mod_io.h"
#include "../dreamcast/dreamcast/game/save/save.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

_Static_assert(sizeof(SaveData) == SAVE_DATA_SIZE, "SaveData binary layout must stay 0x314 bytes on 64-bit");
_Static_assert(sizeof(SaveVsEntry) == 0x20, "SaveVsEntry binary layout must stay 0x20 bytes on 64-bit");

static char s_save_path[1024] = "sonicrush.sav";

void platform_save_init(const char *save_path) {
    if (!save_path || !*save_path) save_path = "sonicrush.sav";
    if (strlen(save_path) >= sizeof s_save_path) save_path = "";
    strcpy(s_save_path, save_path);
}

static int file_present(void) {
    return *s_save_path != '\0';
}

/* SaveData_IdentifyBackup reads directly into g_save_image. Check it with
 * the game's own slot selection, twin recovery and field validation before
 * Startup can reformat a foreign image or resume saving from defaults. */
static int readable_save(void) {
    SaveData previous = gSaveData;
    uint8_t pair = gSaveState.b2;
    int ok = SaveData_CheckSignature() && SaveData_SelectLatestSlot() &&
             !SaveData_ReadSlotPair(&gSaveData) && SaveData_Validate();
    gSaveData = previous;
    gSaveState.b2 = pair;
    return ok;
}

static int file_read(uint8_t *img, int size) {
    size_t bytes;
    int type = sr_mod_stat(s_save_path, &bytes);
    if (type == 0) return 1; /* Only an absent image means a fresh save. */
    if (type == 1 && bytes == SAVE_IMAGE_SIZE && img == g_save_image && size == SAVE_IMAGE_SIZE) {
        FILE *f = sr_mod_fopen(s_save_path, "rb");
        if (f) {
            int ok = fread(img, 1, bytes, f) == bytes && fgetc(f) == EOF && !ferror(f);
            if (!fclose(f) && ok && readable_save()) return 0;
        }
    }
    diagnostics_write("Save unavailable or damaged. Saving disabled to preserve the original.");
    return -1;
}

static int sync_file(FILE *f) {
    if (fflush(f) || ferror(f)) return -1;
#ifdef _WIN32
    return _commit(_fileno(f));
#else
    return fsync(fileno(f));
#endif
}

static void discard_temp(const char *path) {
#ifdef _WIN32
    wchar_t name[SR_MOD_PATH];
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, name, SR_MOD_PATH))
        _wremove(name);
#else
    unlink(path);
#endif
}

static int file_write(const uint8_t *img, int size) {
    /* Write beside the target, never through it. Skip stale temporary files
     * from a killed process. sr_mod_rename replaces the target atomically. */
    char tmp[sizeof s_save_path + 16];
    if (size != SAVE_IMAGE_SIZE || img != g_save_image || !SaveData_CheckSignature()) return -1;
    for (int i = 0; i < 100; i++) {
        snprintf(tmp, sizeof tmp, "%s.%d.tmp", s_save_path, i);
        FILE *f = sr_mod_fopen(tmp, "wbx");
        if (!f) {
            if (errno == EEXIST) continue;
            break;
        }
        int ok = fwrite(img, 1, (size_t)size, f) == (size_t)size && !sync_file(f);
        if (!fclose(f) && ok && !sr_mod_rename(tmp, s_save_path)) return 0;
        discard_temp(tmp);
        break;
    }
    diagnostics_write("Save write failed. Previous save retained.");
    return -1;
}

void save_vmu_install(void) {
    g_save_backend.present = file_present;
    g_save_backend.read = file_read;
    g_save_backend.write = file_write;
}

void save_set_icon(const uint16_t pal[16], const uint8_t data[512]) {
    (void)pal;
    (void)data;
}

void save_lcd_show(int port, int frame) {
    (void)port;
    (void)frame;
}

void save_lcd_poll(void) {}

int save_lcd_present(int port) {
    (void)port;
    return 0;
}

int save_lcd_boss(int hp, int max) {
    (void)hp;
    (void)max;
    return 0;
}

int save_space_info(int *needed, int *free_blocks) {
    if (needed)
        *needed = 0;
    if (free_blocks)
        *free_blocks = 200;
    return 0;
}
