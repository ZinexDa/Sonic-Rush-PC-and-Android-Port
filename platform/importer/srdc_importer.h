/* Sonic Rush pure-C asset importer library (PC launcher + Android JNI/SAF).
 * Zero external dependencies (standard C11 only). */
#ifndef SRDC_IMPORTER_H
#define SRDC_IMPORTER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SRDC_EXPECTED_GAME_CODE   "ASCP"
#define SRDC_EXPECTED_ROM_VERSION 0
#define SRDC_EXPECTED_SHA1_HEX    "52e5024efcf7617a820fa23789b37e5168c3c4fc"
#define SRDC_IMPORT_FORMAT_VERSION 1

enum {
    SRDC_OK                =  0,
    SRDC_ERR_ARG           = -1,
    SRDC_ERR_IO            = -2,
    SRDC_ERR_FORMAT        = -3,
    SRDC_ERR_WRONG_ROM     = -4,
    SRDC_ERR_SHA1_MISMATCH = -5,
    SRDC_ERR_NOT_FOUND     = -6,
    SRDC_ERR_NOMEM         = -7,
    SRDC_ERR_COLLISION     = -8,
    SRDC_ERR_CANCELLED     = -9,
    SRDC_ERR_NO_SPACE      = -10
};

/* Return non-zero from progress callback to cancel the operation cleanly. */
typedef int (*SrdcProgressFn)(const char *stage, uint32_t cur, uint32_t total,
                              const char *item, void *userdata);

/* ----------------------------------------------------------------------------
 * Abstract random-access ROM source (host file path or Android SAF fd/callback)
 * ---------------------------------------------------------------------------- */
typedef int64_t (*SrdcReadAtFn)(void *ctx, uint64_t offset, void *dst, size_t len);
typedef void    (*SrdcCloseFn)(void *ctx);

typedef struct {
    SrdcReadAtFn read_at;
    SrdcCloseFn  close;
    void        *ctx;
    uint64_t     size;
} SrdcRomSource;

int  srdc_rom_open_path(const char *path, SrdcRomSource *out);
int  srdc_rom_open_fd(int fd, uint64_t size, int take_ownership, SrdcRomSource *out);
void srdc_rom_source_close(SrdcRomSource *src);

/* ----------------------------------------------------------------------------
 * Built-in SHA-1 (RFC 3174)
 * ---------------------------------------------------------------------------- */
typedef struct {
    uint32_t state[5];
    uint64_t count;
    uint8_t  buf[64];
} SrdcSha1;

void srdc_sha1_init(SrdcSha1 *ctx);
void srdc_sha1_update(SrdcSha1 *ctx, const void *data, size_t len);
void srdc_sha1_final(SrdcSha1 *ctx, uint8_t digest[20]);
void srdc_sha1_hex(const uint8_t digest[20], char out_hex[41]);

/* ----------------------------------------------------------------------------
 * Nintendo DS ROM & NitroFS parser (no external dsd.exe)
 * ---------------------------------------------------------------------------- */
typedef struct SrdcNdsRom SrdcNdsRom;

typedef struct {
    char     title[13];
    char     game_code[5];
    char     maker_code[3];
    uint8_t  rom_version;
    uint32_t arm9_offset;
    uint32_t arm9_ram_addr;
    uint32_t arm9_size;
    uint32_t arm7_offset;
    uint32_t arm7_ram_addr;
    uint32_t arm7_size;
    uint32_t arm9_ovt_offset;
    uint32_t arm9_ovt_size;
    uint32_t fnt_offset;
    uint32_t fnt_size;
    uint32_t fat_offset;
    uint32_t fat_size;
    uint32_t num_overlays;
    uint32_t num_files;
} SrdcNdsInfo;

typedef struct {
    uint32_t id;
    uint32_t ram_addr;
    uint32_t ram_size;
    uint32_t bss_size;
    uint32_t file_id;
    uint32_t flags;
} SrdcNdsOverlay;

typedef struct {
    const char *path;       /* relative path without leading '/', e.g. "narc/z11_act_lz7.narc" */
    uint32_t    file_id;
    uint32_t    rom_offset;
    uint32_t    size;
} SrdcNdsFileEntry;

int      srdc_nds_open(SrdcRomSource *src, int take_ownership, SrdcNdsRom **out);
int      srdc_nds_open_path(const char *path, SrdcNdsRom **out);
void     srdc_nds_close(SrdcNdsRom *rom);

void     srdc_nds_get_info(const SrdcNdsRom *rom, SrdcNdsInfo *out);
int      srdc_nds_compute_sha1(const SrdcNdsRom *rom, uint8_t digest[20], char hex_out[41],
                               SrdcProgressFn cb, void *userdata);
int      srdc_nds_validate_sonic_rush(const SrdcNdsRom *rom, int verify_sha1,
                                      char sha1_hex_out[41],
                                      SrdcProgressFn cb, void *userdata);

int      srdc_nds_read_arm9(const SrdcNdsRom *rom, uint8_t **out_data, uint32_t *out_size);
int      srdc_nds_read_arm7(const SrdcNdsRom *rom, uint8_t **out_data, uint32_t *out_size);
int      srdc_nds_get_overlay_info(const SrdcNdsRom *rom, uint32_t ov_id, SrdcNdsOverlay *out);
int      srdc_nds_read_overlay(const SrdcNdsRom *rom, uint32_t ov_id, uint8_t **out_data, uint32_t *out_size);

uint32_t srdc_nds_file_count(const SrdcNdsRom *rom);
int      srdc_nds_get_file_entry(const SrdcNdsRom *rom, uint32_t index, SrdcNdsFileEntry *out);
int      srdc_nds_find_file(const SrdcNdsRom *rom, const char *path, SrdcNdsFileEntry *out);
int      srdc_nds_read_file(const SrdcNdsRom *rom, const char *path, uint8_t **out_data, uint32_t *out_size);
int      srdc_nds_read_file_id(const SrdcNdsRom *rom, uint32_t file_id, uint8_t **out_data, uint32_t *out_size);

void     srdc_free(void *ptr);

/* ----------------------------------------------------------------------------
 * SPAK v1 packer (compatible with engine/pak.c and tools/dreamcast/mkpak.py)
 * ---------------------------------------------------------------------------- */
enum {
    SRDC_PAK_SKIP_ARGB_WITH_PT4 = 1u << 0,
    SRDC_PAK_DROP_PACKED        = 1u << 1
};

typedef struct {
    const char    *key;       /* relative key, e.g. "sprites/act__ac_itm_ring/frames.bin" */
    const char    *disk_path; /* if non-NULL, read bytes from this file */
    const uint8_t *data;      /* used when disk_path == NULL */
    uint32_t       size;      /* used when disk_path == NULL */
} SrdcPakInput;

typedef struct {
    uint32_t num_files;
    uint32_t num_dirs;
    uint32_t num_skipped;
    uint64_t total_bytes;
} SrdcPakStats;

uint32_t srdc_fnv1a32(const char *s);

int srdc_pak_write_entries(const char *out_path,
                           const SrdcPakInput *entries, uint32_t num_entries,
                           const char *const *dirs, uint32_t num_dirs,
                           SrdcPakStats *stats, SrdcProgressFn cb, void *userdata);

int srdc_pak_pack_dirs(const char *disc_dir, const char *out_path,
                       const char *const *subdirs, uint32_t num_subdirs,
                       uint32_t flags, const char *loose_exts_csv,
                       SrdcPakStats *stats, SrdcProgressFn cb, void *userdata);

int srdc_pak_pack_stages(const char *disc_dir, const char *preload_txt,
                         const char *stages_dir, const char *out_dir,
                         uint32_t *out_num_packs, SrdcProgressFn cb, void *userdata);

int srdc_pak_inspect(const char *pak_path, SrdcPakStats *stats);

/* ----------------------------------------------------------------------------
 * Pure-C asset converters (ROM -> Dreamcast/PC/Android asset formats)
 * ---------------------------------------------------------------------------- */
int srdc_convert_player(const SrdcNdsRom *rom, const char *out_dir);
int srdc_convert_zonefx(const SrdcNdsRom *rom, const char *out_dir);
int srdc_convert_demo(const SrdcNdsRom *rom, const char *out_dir);
int srdc_convert_stages(const SrdcNdsRom *rom, const char *out_dir,
                        SrdcProgressFn cb, void *userdata);
int srdc_convert_sprites(const SrdcNdsRom *rom, const char *out_dir,
                         int write_argb_for_pal4,
                         uint32_t *out_unique, uint32_t *out_total,
                         SrdcProgressFn cb, void *userdata);
int srdc_convert_objects(const SrdcNdsRom *rom, const char *out_dir);
int srdc_convert_ui(const SrdcNdsRom *rom, const char *out_dir);
int srdc_convert_boss(const SrdcNdsRom *rom, const char *out_dir);
int srdc_convert_menus(const SrdcNdsRom *rom, const char *out_dir);
int srdc_convert_special(const SrdcNdsRom *rom, const char *out_dir);
int srdc_convert_cutscene(const SrdcNdsRom *rom, const char *out_dir);
int srdc_convert_models(const SrdcNdsRom *rom, const char *out_dir,
                        SrdcProgressFn cb, void *userdata);
int srdc_convert_audio(const SrdcNdsRom *rom, const char *out_dir,
                       SrdcProgressFn cb, void *userdata);

/* High-level options struct for full end-to-end ROM -> disc import */
typedef struct {
    const char     *rom_path;      /* host path (ignored if rom_source != NULL) */
    SrdcRomSource  *rom_source;    /* optional abstract source (Android SAF fd) */
    const char     *out_disc_dir;  /* target output directory */
    const char     *routes_dir;    /* optional folder with 28 Battle Play z*_*.rte files */
    int             verify_sha1;   /* 1 = validate expected EUR ASCP SHA-1 */
    SrdcProgressFn  progress;      /* global progress callback (cur=0..1000, total=1000) */
    void           *userdata;
} SrdcImportOptions;

/* Full end-to-end import: validates ROM, checks free space (~700 MB), converts all
 * game assets (stages, sprites, tables, objects, ui, boss, menus, special, cutscene,
 * 3D models, audio), packs 26 stageNN.pak + data.pak, drops temporary/packed files,
 * copies optional Battle Play .rte routes, and writes .import_ok marker. */
int srdc_import_rom(const SrdcImportOptions *opts);

const char *srdc_strerror(int err);

#ifdef __cplusplus
}
#endif

#endif /* SRDC_IMPORTER_H */
