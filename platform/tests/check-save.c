/* From the repository root (MinGW):
   gcc -std=c11 -Idreamcast/dreamcast/game/save platform/tests/check-save.c dreamcast/dreamcast/game/save/save.c -o build/transfer/check-save.exe
   build/transfer/check-save.exe --generate
   build/transfer/check-save.exe build/transfer/returned.sav build/transfer/pc-source.sav
   Only --generate writes files. The game only sees our in-memory backend. */
#include "save.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(SAVE_IMAGE_SIZE == 8012, "Unexpected save size");
static unsigned char image[SAVE_IMAGE_SIZE];
static int fresh;
static int present(void) { return 1; }
static int read_image(uint8_t *data, int size) {
    if (fresh) return 1;
    if (size != SAVE_IMAGE_SIZE) return -1;
    memcpy(data, image, sizeof image);
    return 0;
}
static int write_image(const uint8_t *data, int size) {
    if (!fresh || size != SAVE_IMAGE_SIZE) return -1;
    memcpy(image, data, sizeof image);
    return 0;
}
#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "Line %d failed: %s\n", __LINE__, #expr); exit(1); } } while (0)

static void read_exact(const char *path, uint8_t *buf) {
    FILE *fp = fopen(path, "rb");
    if (!fp) { perror(path); exit(1); }
    CHECK(fread(buf, 1, sizeof image, fp) == sizeof image);
    CHECK(fgetc(fp) == EOF && !ferror(fp));
    CHECK(fclose(fp) == 0);
}

static void verify(const char *path) {
    fresh = 0;
    read_exact(path, image);
    CHECK(save_load() == SAVE_OK && !save_last_error());
    const SaveData loaded = gSaveData;
    const unsigned pair = gSaveState.b2;
    for (int i = 0; i < SAVE_SLOTS; i += 2) {
        SaveData a, b;
        CHECK(SaveData_ReadSlot(i, &a) && SaveData_VerifyChecksum(&a));
        CHECK(SaveData_ReadSlot(i+1, &b) && SaveData_VerifyChecksum(&b));
        CHECK(SaveData_Compare(&a, &b));
        if ((unsigned)i == 2 * pair) CHECK(SaveData_Compare(&a, &loaded));
    }
    /* Make each newest copy the only good one in turn, in RAM only. */
    for (int i = 0; i < 2; i++) {
        const int offset = SAVE_SLOT_BASE + (2 * pair + i) * SAVE_SLOT_STRIDE;
        image[offset] ^= 1;
        CHECK(save_load() == SAVE_OK && !save_last_error());
        CHECK(gSaveState.b2 == pair && SaveData_Compare(&gSaveData, &loaded));
        image[offset] ^= 1;
    }
    printf("%s OK (%d bytes, 10 CRCs, 5 duplicate pairs, both copies boot independently) "
           "pair=%u counter=%u Sonic=%u lives=%u score=%u\n", path, SAVE_IMAGE_SIZE, pair,
           (unsigned)loaded.unk4, (unsigned)loaded.unkC, (unsigned)loaded.unkE, (unsigned)loaded.unk10[0][0]);
}

static void generate(const char *path, unsigned turns) {
    fresh = 1;
    CHECK(save_load() == SAVE_NEW && !save_last_error());
    for (unsigned i = 1; i <= turns; ++i) {
        SaveData_SetSonicProgress(i);
        SaveData_StoreStageResult(0, 0, 0, 2 + i, 0, 40000 + i * 5000);
        CHECK(!save_last_error() && gSaveData.unk4 == i);
    }
    FILE *fp = fopen(path, "wb");
    CHECK(fp && fwrite(image, 1, sizeof image, fp) == sizeof image);
    CHECK(fclose(fp) == 0);
    verify(path);
    CHECK(gSaveData.unk4 == turns && gSaveData.unkC == turns && gSaveData.unkE == 2 + turns);
}

int main(int argc, char **argv) {
    /* save_sig section of build/disc/menus/menudata.bin, including its NUL */
    static const uint8_t sig[12] = "sonic_rush_";
    save_set_signature(sig);
    g_save_backend = (SaveBackend){present, read_image, write_image};
    if (argc == 2 && !strcmp(argv[1], "--generate")) {
        generate("build/transfer/pc-source.sav", 6);
        generate("build/transfer/phone-alt.sav", 2);
    } else if (argc == 2 || argc == 3) {
        verify(argv[1]);
        if (argc == 3) {
            uint8_t expected[SAVE_IMAGE_SIZE];
            read_exact(argv[2], expected);
            CHECK(!memcmp(image, expected, sizeof image));
            printf("Identical to %s\n", argv[2]);
        }
    } else {
        fprintf(stderr, "Usage: check-save.exe --generate | file.sav [expected.sav]\n");
        return 2;
    }
    return 0;
}
