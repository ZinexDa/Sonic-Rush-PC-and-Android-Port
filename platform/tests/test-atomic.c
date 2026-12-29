/* From repository root:
   gcc -std=gnu11 -D_arch_dreamcast -Wall -Wextra -Werror platform/tests/test-atomic.c platform/mods/mod_io.c dreamcast/dreamcast/game/save/save.c -o build/transfer/test-atomic.exe
   build/transfer/test-atomic.exe
   Only writes to a fresh directory below build/transfer. */
#include "../mods/mod_io.h"
#include "../platform.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif
#define CHECK(test) do { if (!(test)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #test); exit(1); } } while (0)

enum Fault { NORMAL, READ_ERROR, CREATE_ERROR, PARTIAL_WRITE, FLUSH_ERROR, SYNC_ERROR, CLOSE_ERROR, RENAME_ERROR };
static enum Fault fault;
static int attempts;
static FILE *open_test(const char *path, const char *mode) {
    if ((fault == READ_ERROR && mode[0] == 'r') || (fault == CREATE_ERROR && mode[0] == 'w')) {
        errno = EACCES;
        return NULL;
    }
    if (mode[0] == 'w') attempts++;
    return sr_mod_fopen(path, mode);
}
static size_t write_test(const void *data, size_t width, size_t n, FILE *fp) {
    return fwrite(data, width, fault == PARTIAL_WRITE ? n / 2 : n, fp);
}
static int flush_test(FILE *fp) { return fault == FLUSH_ERROR ? EOF : fflush(fp); }
static int sync_test(int fd) {
    if (fault == SYNC_ERROR) return -1;
#ifdef _WIN32
    return _commit(fd);
#else
    return fsync(fd);
#endif
}
static int close_test(FILE *fp) {
    int result = fclose(fp);
    return fault == CLOSE_ERROR ? EOF : result;
}
static int rename_test(const char *source, const char *target) {
    return fault == RENAME_ERROR ? -1 : sr_mod_rename(source, target);
}
void diagnostics_write(const char *format, ...) { (void)format; }

#define sr_mod_fopen open_test
#define fwrite write_test
#define fflush flush_test
#ifdef _WIN32
#define _commit sync_test
#else
#define fsync sync_test
#endif
#define fclose close_test
#define sr_mod_rename rename_test
#include "../save_pc.c"
#undef sr_mod_fopen
#undef fwrite
#undef fflush
#undef fclose
#undef sr_mod_rename

static char target[256], stale[300], stage[300];
static void write_file(const char *path, const uint8_t *image, size_t len) {
    FILE *f = sr_mod_fopen(path, "wb");
    CHECK(f && fwrite(image, 1, len, f) == len && !fclose(f));
}
static void read_file(const char *path, uint8_t *image, size_t len) {
    FILE *f = sr_mod_fopen(path, "rb");
    CHECK(f && fread(image, 1, len, f) == len && fgetc(f) == EOF && !ferror(f) && !fclose(f));
}
static void verify_preserved(const uint8_t *image, size_t len) {
    uint8_t existing[SAVE_IMAGE_SIZE + 1];
    CHECK(len <= sizeof existing);
    read_file(target, existing, len);
    CHECK(!memcmp(existing, image, len));
    CHECK(!sr_mod_file_type(stage));
    read_file(stale, existing, 1);
    CHECK(existing[0] == 0xcc);
}
static void expect_disabled(const uint8_t *image, size_t len) {
    write_file(target, image, len);
    attempts = 0;
    CHECK(save_load() == SAVE_DISABLED);
    SaveData_SetSonicProgress(3);
    CHECK(save_write() == SAVE_DISABLED);
    CHECK(attempts == 0);
    verify_preserved(image, len);
}
int main(void) {
    const uint8_t sig[12] = "sonic_rush_";
    char dir[100];
#ifdef _WIN32
    int pid = _getpid();
#else
    int pid = getpid();
#endif
    snprintf(dir, sizeof dir, "build/transfer/atomic-%d", pid);
    CHECK(!sr_mod_mkdir(dir));
    snprintf(target, sizeof target, "%s/transfer-\xd0\xbc.sav", dir);
    snprintf(stale, sizeof stale, "%s.0.tmp", target);
    snprintf(stage, sizeof stage, "%s.1.tmp", target);
    write_file(stale, (const uint8_t *)"\xcc", 1);
    platform_save_init(target);
    save_set_signature(sig);
    save_vmu_install();

    CHECK(save_load() == SAVE_NEW);
    CHECK(save_load() == SAVE_OK && !save_last_error() && !gSaveData.unk4);
    for (int i=1; i<=11; i++) {
        SaveData_SetSonicProgress(i);
        CHECK(!save_write() && !save_last_error());
        CHECK(save_load() == SAVE_OK && !save_last_error() && gSaveData.unk4 == (unsigned)i && gSaveData.unkC == i);
    }
    puts("PASS fresh save, stale temp, Unicode, 11 writes and reboots");
    uint8_t original[SAVE_IMAGE_SIZE + 1] = {0};
    read_file("build/transfer/pc-source.sav", original, SAVE_IMAGE_SIZE);
    write_file(target, original, SAVE_IMAGE_SIZE);
    CHECK(save_load() == SAVE_OK && gSaveData.unk4 == 6);
    verify_preserved(original, SAVE_IMAGE_SIZE);
    attempts = 0;
    CHECK(!save_write() && !attempts);
    for (fault = CREATE_ERROR; fault <= RENAME_ERROR; fault++) {
        SaveData_SetSonicProgress(8);
        CHECK(save_write() == SAVE_ERR_WRITE);
        verify_preserved(original, SAVE_IMAGE_SIZE);
        enum Fault old = fault;
        fault = NORMAL;
        CHECK(save_load() == SAVE_OK && gSaveData.unk4 == 6 && gSaveData.unkC == 6);
        fault = old;
    }
    puts("PASS create, short write, flush, sync, close and rename failures");
    fault = READ_ERROR;
    expect_disabled(original, SAVE_IMAGE_SIZE);
    fault = NORMAL;
    expect_disabled(original, 0);
    expect_disabled(original, SAVE_IMAGE_SIZE - 1);
    expect_disabled(original, SAVE_IMAGE_SIZE + 1);
    original[0] ^= 1;
    expect_disabled(original, SAVE_IMAGE_SIZE);
    original[0] ^= 1;
    unsigned offset = SAVE_SLOT_BASE + 2 * SAVE_SLOT_STRIDE;
    original[offset] ^= 1;
    write_file(target, original, SAVE_IMAGE_SIZE);
    CHECK(save_load() == SAVE_OK && gSaveData.unk4 == 6 && gSaveData.unkC == 6);
    verify_preserved(original, SAVE_IMAGE_SIZE);
    original[offset + SAVE_SLOT_STRIDE] ^= 1;
    expect_disabled(original, SAVE_IMAGE_SIZE);
    SaveData record;
    memcpy(&record, original + offset, sizeof record);
    record.unkC = 27;
    record.unk0 = SaveData_CalcChecksum(&record);
    memcpy(original + offset, &record, sizeof record);
    expect_disabled(original, SAVE_IMAGE_SIZE);
    puts("PASS unreadable, empty, truncated, trailing data, wrong signature, twin recovery, double CRC failure, invalid progress");
    read_file("build/transfer/pc-source.sav", original, SAVE_IMAGE_SIZE);
    write_file(target, original, SAVE_IMAGE_SIZE);
    CHECK(save_load() == SAVE_OK && gSaveData.unk4 == 6);
    SaveData_SetSonicProgress(8);
    CHECK(!save_write());
    CHECK(save_load() == SAVE_OK && gSaveData.unk4 == 7 && gSaveData.unkC == 8);
    CHECK(SaveData_Format() == 0);
    CHECK(save_load() == SAVE_OK && !gSaveData.unk4 && !gSaveData.unkC);
    puts("PASS normal progress after recovery and explicit in-game format");
    return 0;
}
