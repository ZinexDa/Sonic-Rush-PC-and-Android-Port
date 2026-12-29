/* Pure-C Sonic Rush cutscene data converter.
 * Exact port of dreamcast/game/cutscene/tools/csdata.py. */
#include "ds_prim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kLangs[6] = {"jpn", "eng", "fra", "deu", "ita", "spa"};

/* Fixed EUR ASCP rev 0 addresses (matching config/eur/arm9[/overlays/ov001]/symbols.txt) */
#define ADDR_TalkDemo_ResetBg2Affine   0x02061A78u
#define ADDR_TalkDemo_UpdateBg2Motion  0x02061AC4u
#define ADDR_ClearDemo_Create          0x020480ECu
#define ADDR_SceneChange_ToExtraAct    0x02054E84u
#define ADDR_SceneChange_ToExtraBoss   0x02054EA0u
#define ADDR_SceneChange_ToEnding      0x02054F10u
#define ADDR_SceneChange_ToZoneMap_1_0 0x0205500Cu
#define ADDR_SceneChange_ToStage       0x02055178u

#define ADDR_gDemoScriptTable          0x020735D4u
#define ADDR_gEndingBlazePictureTable  0x02318AA8u
#define ADDR_gEndingSpriteFileTable    0x02318AC8u
#define ADDR_gEndingSonicPictureTable  0x02318AE8u
#define ADDR_gStaffRollSpriteFileTable 0x0231AFC0u
#define ADDR_gStaffRollExtraBgFileList 0x0231AFE0u
#define ADDR_gStaffRollBgFileList      0x0231B01Cu
#define ADDR_gTransformDemoModelList   0x0231C350u

static int is_valid_ds(uint32_t a) {
    return a >= 0x02000000u && a < 0x02400000u;
}

static const char *cs_cstr(const uint8_t *a9, uint32_t a9len,
                           const uint8_t *ov1, uint32_t ov1len, uint32_t addr) {
    const uint8_t *p = ds_rom_mem(a9, a9len, ov1, ov1len, addr, 1);
    return p ? (const char *)p : "";
}

static uint32_t cs_u32(const uint8_t *a9, uint32_t a9len,
                       const uint8_t *ov1, uint32_t ov1len, uint32_t addr) {
    const uint8_t *p = ds_rom_mem(a9, a9len, ov1, ov1len, addr, 4);
    return p ? ds_rd32(p) : 0u;
}

static void append_fixstr(DsBuf *b, const char *s, uint32_t n) {
    uint8_t tmp[96];
    if (n > sizeof(tmp)) n = sizeof(tmp);
    memset(tmp, 0, n);
    if (s) {
        size_t l = strlen(s);
        if (l >= n) l = n - 1u;
        memcpy(tmp, s, l);
    }
    ds_buf_append(b, tmp, n);
}

/* CSI1 / CSR1 / CSP1 builders */
static void build_csi(const DsBbgEx *b, DsBuf *out) {
    uint32_t maxp = (b->pofs < 256u) ? (256u - b->pofs) : 0u;
    uint32_t npal = (b->npal < maxp) ? b->npal : maxp;
    ds_buf_append(out, "CSI1", 4);
    ds_buf_u16(out, b->w);
    ds_buf_u16(out, b->h);
    ds_buf_u16(out, b->type);
    ds_buf_u16(out, b->flags);
    ds_buf_u16(out, (uint16_t)npal);
    ds_buf_u16(out, b->pofs);
    for (uint32_t i = 0; i < npal; i++) ds_buf_u16(out, b->pal[i]);
    ds_buf_append(out, b->px, (uint32_t)b->w * (uint32_t)b->h);
}

static void build_csr(const DsBbgEx *b, DsBuf *out) {
    uint32_t maxp = (b->pofs < 256u) ? (256u - b->pofs) : 0u;
    uint32_t npal = (b->npal < maxp) ? b->npal : maxp;
    ds_buf_append(out, "CSR1", 4);
    ds_buf_u16(out, b->w);
    ds_buf_u16(out, b->h);
    ds_buf_u16(out, b->type);
    ds_buf_u16(out, b->flags);
    ds_buf_u16(out, (uint16_t)npal);
    ds_buf_u16(out, b->pofs);
    for (uint32_t i = 0; i < npal; i++) ds_buf_u16(out, b->pal[i]);
    ds_buf_align(out, 4);

    DsBuf rows = {0};
    for (uint32_t y = 0; y < b->h; y++) {
        const uint8_t *r = b->px + (size_t)y * b->w;
        int any = 0;
        for (uint32_t x = 0; x < b->w; x++) if (r[x]) { any = 1; break; }
        if (any) {
            ds_buf_u32(out, rows.len);
            ds_buf_append(&rows, r, b->w);
        } else {
            ds_buf_u32(out, 0xFFFFFFFFu);
        }
    }
    ds_buf_append(out, rows.data, rows.len);
    ds_buf_free(&rows);
}

static int conv_bb_to_csp(const SrdcNdsRom *rom, const char *bb_path, int auto_tb256, const char *out_csp) {
    uint8_t *raw = NULL; uint32_t rlen = 0;
    int rc = srdc_nds_read_file(rom, bb_path, &raw, &rlen);
    if (rc != SRDC_OK) return rc;
    if (rlen < 8 || raw[0] != 'B' || raw[1] != 'B') { free(raw); return SRDC_ERR_FORMAT; }

    uint32_t n = ds_rd32(raw + 4);
    DsBuf csp = {0};
    ds_buf_u32(&csp, n);
    ds_buf_zeros(&csp, 4u * n);

    for (uint32_t i = 0; i < n; i++) {
        uint32_t eoff = ds_rd32(raw + 8u + 8u * i);
        uint32_t esz  = ds_rd32(raw + 12u + 8u * i);
        if (eoff + esz > rlen) { rc = SRDC_ERR_FORMAT; break; }
        int tb = 0;
        if (auto_tb256) {
            DsBbgEx probe;
            if (ds_bbg_load_ex(raw + eoff, esz, 0, 0, &probe) == SRDC_OK) {
                for (uint32_t k = 0; k + 2 <= probe.screen_len; k += 2) {
                    if ((ds_rd16(probe.screen + k) & 0x3FFu) >= 256u) { tb = 256; break; }
                }
                ds_bbg_ex_free(&probe);
            }
        }
        DsBbgEx b;
        rc = ds_bbg_load_ex(raw + eoff, esz, tb, 0, &b);
        if (rc != SRDC_OK) break;
        ds_buf_align(&csp, 4);
        ds_wr32(csp.data + 4u + 4u * i, csp.len);
        build_csi(&b, &csp);
        ds_bbg_ex_free(&b);
    }

    if (rc == SRDC_OK) rc = ds_write_file(out_csp, csp.data, csp.len);
    ds_buf_free(&csp);
    free(raw);
    return rc;
}

static int conv_cs_bg(const SrdcNdsRom *rom, const char *bg_dir, const char *rom_path,
                      char out_stem[32]) {
    while (*rom_path == '/') rom_path++;
    const char *sl = strrchr(rom_path, '/');
    const char *fn = sl ? (sl + 1) : rom_path;
    const char *dot = strrchr(fn, '.');
    size_t slen = dot ? (size_t)(dot - fn) : strlen(fn);
    if (slen >= 32) slen = 31;
    memcpy(out_stem, fn, slen);
    out_stem[slen] = '\0';

    char csi_p[1024], csr_p[1024], fnam[48];
    snprintf(fnam, sizeof(fnam), "%s.csi", out_stem);
    ds_path_join(csi_p, sizeof(csi_p), bg_dir, fnam);
    snprintf(fnam, sizeof(fnam), "%s.csr", out_stem);
    ds_path_join(csr_p, sizeof(csr_p), bg_dir, fnam);

    /* Skip if already converted */
    FILE *chk = fopen(csi_p, "rb");
    if (chk) { fclose(chk); return SRDC_OK; }
    chk = fopen(csr_p, "rb");
    if (chk) { fclose(chk); return SRDC_OK; }

    uint8_t *raw = NULL; uint32_t rlen = 0;
    int rc = srdc_nds_read_file(rom, rom_path, &raw, &rlen);
    if (rc != SRDC_OK) return rc;
    DsBbgEx b;
    rc = ds_bbg_load_ex(raw, rlen, 0, 0, &b);
    free(raw);
    if (rc != SRDC_OK) return rc;

    DsBuf blob = {0};
    if (b.h > 1024u) {
        build_csr(&b, &blob);
        rc = ds_write_file(csr_p, blob.data, blob.len);
    } else {
        build_csi(&b, &blob);
        rc = ds_write_file(csi_p, blob.data, blob.len);
    }
    ds_buf_free(&blob);
    ds_bbg_ex_free(&b);
    return rc;
}

/* Parse sound/sound_data_sys.sdat INFO SEQ table to generate seqalias.txt */
static int write_seqalias_from_sdat(const SrdcNdsRom *rom, const char *cs_dir) {
    uint8_t *sdat = NULL; uint32_t slen = 0;
    int rc = srdc_nds_read_file(rom, "snd/sys/sound_data.sdat", &sdat, &slen);
    if (rc != SRDC_OK) return rc;
    if (slen < 0x30 || memcmp(sdat, "SDAT", 4) != 0) { free(sdat); return SRDC_ERR_FORMAT; }

    uint32_t info_off = ds_rd32(sdat + 0x18);
    uint32_t fat_off  = ds_rd32(sdat + 0x20);
    if (info_off + 0x20 > slen || fat_off + 12 > slen || memcmp(sdat + info_off, "INFO", 4) != 0) {
        free(sdat); return SRDC_ERR_FORMAT;
    }
    uint32_t seq_tbl = info_off + ds_rd32(sdat + info_off + 0x08);
    uint32_t bnk_tbl = info_off + ds_rd32(sdat + info_off + 0x10);
    uint32_t count = ds_rd32(sdat + seq_tbl);

    struct { uint16_t fid; uint32_t inst_cnt; uint32_t first_seq; } seen[512];
    uint32_t nseen = 0;

    DsBuf txt = {0};
    for (uint32_t i = 0; i < count; i++) {
        uint32_t ro = ds_rd32(sdat + seq_tbl + 4u + 4u * i);
        if (!ro) continue;
        uint32_t rec = info_off + ro;
        if (rec + 6u > slen) continue;
        uint16_t fid  = ds_rd16(sdat + rec);
        uint16_t bank = ds_rd16(sdat + rec + 4u);
        uint32_t inst_cnt = 0;
        uint32_t bro = ds_rd32(sdat + bnk_tbl + 4u + 4u * bank);
        if (bro && info_off + bro + 2u <= slen) {
            uint16_t bfid = ds_rd16(sdat + info_off + bro);
            uint32_t fpos = fat_off + 12u + 16u * bfid;
            if (fpos + 8u <= slen) {
                uint32_t boff = ds_rd32(sdat + fpos);
                if (boff + 0x3Cu <= slen) inst_cnt = ds_rd32(sdat + boff + 0x38u);
            }
        }
        int32_t dup_of = -1;
        for (uint32_t k = 0; k < nseen; k++) {
            if (seen[k].fid == fid && seen[k].inst_cnt == inst_cnt) {
                dup_of = (int32_t)seen[k].first_seq;
                break;
            }
        }
        if (dup_of < 0) {
            if (nseen < 512u) {
                seen[nseen].fid = fid;
                seen[nseen].inst_cnt = inst_cnt;
                seen[nseen].first_seq = i;
                nseen++;
            }
        } else {
            char line[64];
            int ln = snprintf(line, sizeof(line), "%u %d\n", i, dup_of);
            ds_buf_append(&txt, line, (uint32_t)ln);
        }
    }
    free(sdat);
    char fpath[1024];
    ds_path_join(fpath, sizeof(fpath), cs_dir, "seqalias.txt");
    rc = ds_write_file(fpath, txt.data, txt.len);
    ds_buf_free(&txt);
    return rc;
}

typedef struct {
    DsSection secs[48];
    DsBuf     bufs[48];
    uint32_t  count;
} SecCollector;

static DsBuf *sc_new(SecCollector *sc, const char *name) {
    uint32_t i = sc->count++;
    memset(&sc->bufs[i], 0, sizeof(DsBuf));
    memset(sc->secs[i].name, 0, 12);
    snprintf(sc->secs[i].name, 12, "%s", name);
    return &sc->bufs[i];
}

static void sc_add_raw(SecCollector *sc, const char *name, const uint8_t *p, uint32_t n) {
    DsBuf *b = sc_new(sc, name);
    if (p && n > 0) ds_buf_append(b, p, n);
}

static void sc_free(SecCollector *sc) {
    for (uint32_t i = 0; i < sc->count; i++) ds_buf_free(&sc->bufs[i]);
    sc->count = 0;
}

int srdc_convert_cutscene(const SrdcNdsRom *rom, const char *out_dir) {
    if (!rom || !out_dir) return SRDC_ERR_ARG;

    uint8_t *a9 = NULL, *ov1 = NULL;
    uint32_t a9len = 0, ov1len = 0;
    DsSpriteMap smap = {0};
    DsModelMap mmap = {0};
    SecCollector sc;
    memset(&sc, 0, sizeof(sc));

    int rc = srdc_nds_read_arm9(rom, &a9, &a9len);
    if (rc != SRDC_OK) return rc;
    rc = srdc_nds_read_overlay(rom, 1, &ov1, &ov1len);
    if (rc != SRDC_OK) { free(a9); return rc; }
    rc = ds_sprite_map_build(rom, &smap);
    if (rc != SRDC_OK) { free(a9); free(ov1); return rc; }
    rc = ds_model_map_build(rom, &mmap);
    if (rc != SRDC_OK) { ds_sprite_map_free(&smap); free(a9); free(ov1); return rc; }

    char cs_dir[1024], talk_dir[1024], pldm_dir[1024], bg_dir[1024], fpath[1024];
    ds_path_join(cs_dir, sizeof(cs_dir), out_dir, "cutscene");
    ds_path_join(talk_dir, sizeof(talk_dir), cs_dir, "talk");
    ds_path_join(pldm_dir, sizeof(pldm_dir), cs_dir, "pldm");
    ds_path_join(bg_dir, sizeof(bg_dir), cs_dir, "bg");
    if ((rc = ds_mkdir_p(talk_dir)) != SRDC_OK ||
        (rc = ds_mkdir_p(pldm_dir)) != SRDC_OK ||
        (rc = ds_mkdir_p(bg_dir)) != SRDC_OK) goto cleanup;

    /* 0. sincos */
    sc_add_raw(&sc, "sincos", ds_vmem_ptr(a9, a9len, SRDC_ARM9_BASE, 0x0206E470u, 4096u * 4u), 4096u * 4u);

    /* 1. conv_talk */
    {
        DsBuf *b_name = sc_new(&sc, "td_name");
        for (int i = 0; i < 0x3A; i++) {
            uint32_t a = cs_u32(a9, a9len, ov1, ov1len, 0x0207CA5Cu + 4u * i);
            const char *n = (a && is_valid_ds(a)) ? cs_cstr(a9, a9len, ov1, ov1len, a) : "";
            append_fixstr(b_name, n, 32);
            if (n[0]) {
                for (int li = 0; li < 6; li++) {
                    char rp[128], fn[64];
                    snprintf(fn, sizeof(fn), "%s_%s.btk", n, kLangs[li]);
                    snprintf(rp, sizeof(rp), "talk/%s", fn);
                    uint8_t *raw = NULL; uint32_t rlen = 0;
                    if (srdc_nds_read_file(rom, rp, &raw, &rlen) == SRDC_OK) {
                        ds_path_join(fpath, sizeof(fpath), talk_dir, fn);
                        rc = ds_write_file(fpath, raw, rlen);
                        free(raw);
                        if (rc != SRDC_OK) goto cleanup;
                    }
                }
            }
        }

        DsBuf *b_msg = sc_new(&sc, "td_msg");
        for (int li = 0; li < 6; li++) {
            uint32_t t = cs_u32(a9, a9len, ov1, ov1len, 0x0207CA10u + 4u * li);
            ds_buf_append(b_msg, ds_rom_mem(a9, a9len, ov1, ov1len, t, 0x3Au * 4u), 0x3Au * 4u);
        }

        DsBuf *b_port = sc_new(&sc, "td_port");
        uint32_t rows[13], starts[13];
        uint32_t nstarts = 0;
        for (int a = 0; a < 13; a++) {
            rows[a] = cs_u32(a9, a9len, ov1, ov1len, 0x0207CA28u + 4u * a);
            if (rows[a] && is_valid_ds(rows[a])) {
                int dup = 0;
                for (uint32_t k = 0; k < nstarts; k++) if (starts[k] == rows[a]) dup = 1;
                if (!dup) starts[nstarts++] = rows[a];
            }
        }
        for (int a = 0; a < 13; a++) {
            uint32_t t = rows[a], n = 0;
            if (t && is_valid_ds(t)) {
                uint32_t nxt = 0xFFFFFFFFu;
                for (uint32_t k = 0; k < nstarts; k++)
                    if (starts[k] > t && starts[k] < nxt) nxt = starts[k];
                n = (nxt != 0xFFFFFFFFu) ? ((nxt - t) / 4u) : 24u;
                if (n > 24u) n = 24u;
            }
            for (uint32_t k = 0; k < 24u; k++) {
                uint32_t v = (k < n) ? cs_u32(a9, a9len, ov1, ov1len, t + 4u * k) : 0xFFFFFFFFu;
                ds_buf_u32(b_port, v);
            }
        }

        sc_add_raw(&sc, "td_frame", ds_rom_mem(a9, a9len, ov1, ov1len, 0x02076C20u, 16u * 4u), 16u * 4u);
        sc_add_raw(&sc, "td_bgm",   ds_rom_mem(a9, a9len, ov1, ov1len, 0x02076C54u, 20u), 20u);

        DsBuf *b_snd = sc_new(&sc, "td_snd");
        for (int i = 0; i < 0x3A; i++) {
            const uint8_t *e = ds_rom_mem(a9, a9len, ov1, ov1len, 0x0207747Cu + 8u * i, 8);
            uint32_t p = ds_rd32(e), f = ds_rd32(e + 4);
            if (p && is_valid_ds(p)) {
                ds_buf_append(b_snd, ds_rom_mem(a9, a9len, ov1, ov1len, p, 12), 12);
                ds_buf_u32(b_snd, f | 0x80000000u);
            } else {
                ds_buf_u32(b_snd, 0xFFFFFFFFu); ds_buf_u32(b_snd, 0xFFFFFFFFu);
                ds_buf_u32(b_snd, 0xFFFFFFFFu); ds_buf_u32(b_snd, f);
            }
        }

        sc_add_raw(&sc, "td_psnd", ds_rom_mem(a9, a9len, ov1, ov1len, 0x02076E58u, 16u * 12u), 16u * 12u);
        sc_add_raw(&sc, "td_pmap", ds_rom_mem(a9, a9len, ov1, ov1len, 0x02076D60u, 16u * 4u), 16u * 4u);
        sc_add_raw(&sc, "td_p37",  ds_rom_mem(a9, a9len, ov1, ov1len, 0x02076EE8u, 12u), 12u);

        DsBuf *b_ent = sc_new(&sc, "td_enter");
        for (int i = 0; i < 16; i++) {
            const uint8_t *e = ds_rom_mem(a9, a9len, ov1, ov1len, 0x020776A8u + 20u * i, 20);
            uint32_t fn = ds_rd32(e) & ~1u;
            uint32_t kind = (fn == ADDR_TalkDemo_UpdateBg2Motion) ? 1u :
                            (fn == ADDR_TalkDemo_ResetBg2Affine)  ? 2u : 0u;
            ds_buf_u32(b_ent, kind);
            ds_buf_append(b_ent, e + 4, 16);
        }
        DsBuf *b_ext = sc_new(&sc, "td_exit");
        for (int i = 0; i < 14; i++) {
            const uint8_t *e = ds_rom_mem(a9, a9len, ov1, ov1len, 0x02077770u + 20u * i, 20);
            uint32_t fn = ds_rd32(e) & ~1u;
            uint32_t kind = (fn == ADDR_TalkDemo_UpdateBg2Motion) ? 1u :
                            (fn == ADDR_TalkDemo_ResetBg2Affine)  ? 2u : 0u;
            ds_buf_u32(b_ext, kind);
            ds_buf_append(b_ext, e + 4, 16);
        }
        sc_add_raw(&sc, "td_rock", ds_rom_mem(a9, a9len, ov1, ov1len, 0x02077654u, 6u * 14u), 6u * 14u);

        /* Talk CSPs */
        ds_path_join(fpath, sizeof(fpath), talk_dir, "img.csp");
        rc = conv_bb_to_csp(rom, "bg2/talk/talk_m.bb", 0, fpath);
        if (rc != SRDC_OK) goto cleanup;
        for (int li = 0; li < 6; li++) {
            char rp[64], fn[32];
            snprintf(rp, sizeof(rp), "bg2/talk/talk_m_%s.bb", kLangs[li]);
            snprintf(fn, sizeof(fn), "msg_%s.csp", kLangs[li]);
            ds_path_join(fpath, sizeof(fpath), talk_dir, fn);
            rc = conv_bb_to_csp(rom, rp, 1, fpath);
            if (rc != SRDC_OK) goto cleanup;
        }

        DsBuf *b_spr = sc_new(&sc, "td_spr");
        for (int li = 0; li < 6; li++) {
            char key[64];
            snprintf(key, sizeof(key), "act/talk_demo_com_%s.bac", kLangs[li]);
            append_fixstr(b_spr, ds_sprite_map_find(&smap, key), 48);
        }
        const char *rk = cs_cstr(a9, a9len, ov1, ov1len, 0x0207CC60u);
        while (*rk == '/') rk++;
        append_fixstr(b_spr, ds_sprite_map_find(&smap, rk), 48);
    }

    /* 2. conv_script (ds_table) */
    {
        DsBuf *b_ds = sc_new(&sc, "ds_table");
        for (int i = 0; i < 0x45; i++) {
            const uint8_t *e = ds_rom_mem(a9, a9len, ov1, ov1len, ADDR_gDemoScriptTable + 20u * i, 20);
            uint32_t sc_p = ds_rd32(e), n = ds_rd32(e + 4), fn = ds_rd32(e + 8) & ~1u;
            uint32_t fl = ds_rd32(e + 12), pr = ds_rd32(e + 16);
            int32_t tgt = 0;
            if (fn == ADDR_SceneChange_ToStage)            tgt = 1;
            else if (fn == ADDR_ClearDemo_Create)          tgt = 2;
            else if (fn == ADDR_SceneChange_ToEnding)      tgt = 3;
            else if (fn == ADDR_SceneChange_ToExtraBoss)   tgt = 4;
            else if (fn == ADDR_SceneChange_ToZoneMap_1_0) tgt = 5;
            else if (fn == ADDR_SceneChange_ToExtraAct)    tgt = 6;
            ds_buf_u32(b_ds, n);
            ds_buf_u32(b_ds, (uint32_t)tgt);
            ds_buf_u32(b_ds, fl);
            ds_buf_u32(b_ds, pr);
            uint8_t ops[16];
            memset(ops, 0, sizeof(ops));
            if (n > 0) {
                uint32_t cp = (4u * n < 16u) ? (4u * n) : 16u;
                memcpy(ops, ds_rom_mem(a9, a9len, ov1, ov1len, sc_p, cp), cp);
            }
            ds_buf_append(b_ds, ops, 16);
        }
    }

    /* 3. conv_player */
    {
        /* Copy all pldm .bpd scripts */
        uint32_t nf = srdc_nds_file_count(rom);
        for (uint32_t i = 0; i < nf; i++) {
            SrdcNdsFileEntry e;
            if (srdc_nds_get_file_entry(rom, i, &e) != SRDC_OK) continue;
            if (strncmp(e.path, "pldm/", 5) == 0 && strlen(e.path) > 9 &&
                strcmp(e.path + strlen(e.path) - 4, ".bpd") == 0) {
                uint8_t *raw = NULL; uint32_t rlen = 0;
                rc = srdc_nds_read_file_id(rom, e.file_id, &raw, &rlen);
                if (rc != SRDC_OK) goto cleanup;
                ds_path_join(fpath, sizeof(fpath), pldm_dir, e.path + 5);
                rc = ds_write_file(fpath, raw, rlen);
                free(raw);
                if (rc != SRDC_OK) goto cleanup;
            }
        }

        DsBuf *b_bpdn = sc_new(&sc, "pd_bpdn");
        for (int i = 0; i < 14; i++) {
            uint32_t p = cs_u32(a9, a9len, ov1, ov1len, 0x0207C368u + 4u * i);
            append_fixstr(b_bpdn, cs_cstr(a9, a9len, ov1, ov1len, p), 24);
        }
        sc_add_raw(&sc, "pd_bpd", ds_rom_mem(a9, a9len, ov1, ov1len, 0x02076214u, 0x2Cu * 4u), 0x2Cu * 4u);

        const char *mnames[80];
        uint32_t mflags[80], nm = 0;
        for (int i = 0; i < 80; i++) {
            const uint8_t *e = ds_rom_mem(a9, a9len, ov1, ov1len, 0x020768B4u + 8u * i, 8);
            uint32_t p = ds_rd32(e), f = ds_rd32(e + 4);
            if (!is_valid_ds(p)) break;
            mnames[nm] = cs_cstr(a9, a9len, ov1, ov1len, p);
            mflags[nm] = f;
            nm++;
        }

        typedef struct { const char *arc; int32_t n; int32_t ids[16]; } PdScene;
        PdScene scenes[256];
        uint32_t nscenes = 0;
        DsBuf *b_demo = sc_new(&sc, "pd_demo");
        for (int i = 0; i < 0x2C; i++) {
            const uint8_t *e = ds_rom_mem(a9, a9len, ov1, ov1len, 0x020766A4u + 12u * i, 10);
            uint32_t tbl = ds_rd32(e), cnt = ds_rd32(e + 4);
            uint8_t row = e[8], col = e[9];
            uint32_t first = nscenes;
            uint32_t eff_cnt = tbl ? cnt : 0u;
            for (uint32_t k = 0; k < eff_cnt; k++) {
                const uint8_t *se = ds_rom_mem(a9, a9len, ov1, ov1len, tbl + 12u * k, 12);
                uint32_t arc_p = ds_rd32(se), mlist = ds_rd32(se + 4);
                int32_t n = (int32_t)ds_rd32(se + 8);
                scenes[nscenes].arc = cs_cstr(a9, a9len, ov1, ov1len, arc_p);
                scenes[nscenes].n = n;
                for (int32_t j = 0; j < n && j < 16; j++)
                    scenes[nscenes].ids[j] = (int32_t)cs_u32(a9, a9len, ov1, ov1len, mlist + 4u * (uint32_t)j);
                nscenes++;
            }
            ds_buf_u32(b_demo, first);
            ds_buf_u32(b_demo, eff_cnt);
            ds_buf_u8(b_demo, row);
            ds_buf_u8(b_demo, col);
            ds_buf_u16(b_demo, 0);
        }

        DsBuf *b_scene = sc_new(&sc, "pd_scene");
        DsBuf *b_matx  = sc_new(&sc, "pd_matx");
        for (uint32_t si = 0; si < nscenes; si++) {
            const char *base = scenes[si].arc;
            char key[256];
            static const char *const kMext[3][2] = {
                {".nsbma", ".dcc"}, {".nsbtp", ".dcp"}, {".nsbta", ".dct"}
            };
            for (int k = 0; k < 3; k++) {
                snprintf(key, sizeof(key), "%s:mdl%s", base, kMext[k][0]);
                const char *f = ds_model_map_first_ext(&mmap, key, kMext[k][1]);
                append_fixstr(b_matx, f ? f : "", 48);
            }
            snprintf(key, sizeof(key), "%s:mdl.nsbca", base);
            const char *dca = ds_model_map_first_ext(&mmap, key, NULL);
            snprintf(key, sizeof(key), "%s:mdl.nsbva", base);
            const char *dcv = ds_model_map_first_ext(&mmap, key, NULL);
            snprintf(key, sizeof(key), "%s:mdl.nsbmd", base);
            const DsModelMapEnt *me = ds_model_map_find(&mmap, key);
            append_fixstr(b_scene, dca ? dca : "", 48);
            append_fixstr(b_scene, dcv ? dcv : "", 48);
            append_fixstr(b_scene, (me && me->noutputs > 0) ? me->outputs[0] : "", 64);
            append_fixstr(b_scene, (me && me->noutputs > 1) ? me->outputs[1] : "", 64);
            ds_buf_u32(b_scene, (uint32_t)scenes[si].n);
            for (int j = 0; j < 16; j++) {
                if (j >= 2 && j < scenes[si].n) {
                    int32_t mid = scenes[si].ids[j];
                    snprintf(key, sizeof(key), "mod/%s.nsbmd", mnames[mid]);
                    const char *mf = ds_model_map_first_ext(&mmap, key, NULL);
                    append_fixstr(b_scene, mf ? mf : "", 48);
                    ds_buf_u32(b_scene, mflags[mid]);
                } else {
                    append_fixstr(b_scene, "", 48);
                    ds_buf_u32(b_scene, (j < 2) ? 5u : 0u);
                }
            }
        }

        DsBuf *b_lsel = sc_new(&sc, "pd_lsel");
        for (int i = 0; i < 0x2C; i++) {
            uint32_t p = cs_u32(a9, a9len, ov1, ov1len, 0x0207C3A0u + 4u * i);
            if (p && is_valid_ds(p))
                ds_buf_append(b_lsel, ds_rom_mem(a9, a9len, ov1, ov1len, p, 64), 64);
            else
                ds_buf_zeros(b_lsel, 64);
        }
        sc_add_raw(&sc, "pd_lcol",  ds_rom_mem(a9, a9len, ov1, ov1len, 0x02074960u, 0x12u * 8u), 0x12u * 8u);
        sc_add_raw(&sc, "pd_lvec",  ds_rom_mem(a9, a9len, ov1, ov1len, 0x020748BCu, 0x12u * 8u), 0x12u * 8u);
        sc_add_raw(&sc, "pd_lcol2", ds_rom_mem(a9, a9len, ov1, ov1len, 0x020761B4u, 6u * 32u), 6u * 32u);
        sc_add_raw(&sc, "pd_lvec2", ds_rom_mem(a9, a9len, ov1, ov1len, 0x020762C4u, 0x12u * 16u), 0x12u * 16u);

        DsBuf *b_psnd = sc_new(&sc, "pd_snd");
        for (int i = 0; i < 0x2C; i++) {
            const uint8_t *e = ds_rom_mem(a9, a9len, ov1, ov1len, 0x02076544u + 8u * i, 8);
            uint32_t p = ds_rd32(e), f = ds_rd32(e + 4);
            if (p && is_valid_ds(p)) {
                ds_buf_append(b_psnd, ds_rom_mem(a9, a9len, ov1, ov1len, p, 12), 12);
                ds_buf_u32(b_psnd, f | 0x80000000u);
            } else {
                ds_buf_u32(b_psnd, 0xFFFFFFFFu); ds_buf_u32(b_psnd, 0xFFFFFFFFu);
                ds_buf_u32(b_psnd, 0xFFFFFFFFu); ds_buf_u32(b_psnd, f);
            }
        }
        sc_add_raw(&sc, "pd_bgm",   ds_rom_mem(a9, a9len, ov1, ov1len, 0x02075A34u, 24u), 24u);
        sc_add_raw(&sc, "pd_se",    ds_rom_mem(a9, a9len, ov1, ov1len, 0x0207613Cu, 64u), 64u);
        sc_add_raw(&sc, "pd_voice", ds_rom_mem(a9, a9len, ov1, ov1len, 0x0207584Cu, 32u), 32u);
        sc_add_raw(&sc, "pd_talk",  ds_rom_mem(a9, a9len, ov1, ov1len, 0x02076AFCu, 64u), 64u);
        sc_add_raw(&sc, "pd_fade",  ds_rom_mem(a9, a9len, ov1, ov1len, 0x02076ADCu, 32u), 32u);

        DsBuf *b_cap = sc_new(&sc, "pd_cap");
        for (int i = 0; i < 0x2C; i++) {
            const uint8_t *e = ds_rom_mem(a9, a9len, ov1, ov1len, 0x020763E4u + 8u * i, 8);
            uint32_t p = ds_rd32(e), c = ds_rd32(e + 4);
            uint32_t n = p ? c : 0u;
            ds_buf_u32(b_cap, n);
            for (uint32_t k = 0; k < 12u; k++)
                ds_buf_u32(b_cap, (k < n) ? cs_u32(a9, a9len, ov1, ov1len, p + 4u * k) : 0u);
        }
        sc_add_raw(&sc, "pd_capl", ds_rom_mem(a9, a9len, ov1, ov1len, 0x02075B6Cu, 24u), 24u);

        ds_path_join(fpath, sizeof(fpath), pldm_dir, "poly_m.csp");
        rc = conv_bb_to_csp(rom, "bg2/poly_m.bb", 0, fpath);
        if (rc != SRDC_OK) goto cleanup;

        DsBuf *b_pdspr = sc_new(&sc, "pd_spr");
        append_fixstr(b_pdspr, ds_sprite_map_find(&smap, "act/poly_demo_under2.bac"), 48);
        for (int li = 0; li < 6; li++) {
            char key[64];
            snprintf(key, sizeof(key), "act/poly_demo_under2_%s.bac", kLangs[li]);
            append_fixstr(b_pdspr, ds_sprite_map_find(&smap, key), 48);
        }
    }

    /* 4. conv_trans */
    {
        sc_add_raw(&sc, "tr_id", ds_rom_mem(a9, a9len, ov1, ov1len, 0x023161ECu, 12u), 12u);
        DsBuf *b_ml = sc_new(&sc, "tr_mlist");
        for (int i = 0; i < 16; i++) {
            uint32_t p = cs_u32(a9, a9len, ov1, ov1len, ADDR_gTransformDemoModelList + 4u * i);
            const char *nm = cs_cstr(a9, a9len, ov1, ov1len, p);
            while (*nm == '/') nm++;
            const char *f = ds_model_map_first_ext(&mmap, nm, NULL);
            append_fixstr(b_ml, f ? f : "", 48);
        }
        sc_add_raw(&sc, "tr_models", ds_rom_mem(a9, a9len, ov1, ov1len, 0x02316244u, 72u), 72u);
        sc_add_raw(&sc, "tr_light",  ds_rom_mem(a9, a9len, ov1, ov1len, 0x023161E4u, 0x60u), 0x60u);
    }

    /* 5. conv_ending + staff roll */
    {
        DsBuf *b_ep = sc_new(&sc, "ed_pics");
        uint32_t tbls[2] = {ADDR_gEndingSonicPictureTable, ADDR_gEndingBlazePictureTable};
        for (int ci = 0; ci < 2; ci++) {
            for (int li = 0; li < 6; li++) {
                uint32_t t = cs_u32(a9, a9len, ov1, ov1len, tbls[ci] + 4u * li);
                for (int i = 0; i < 19; i++) {
                    uint32_t p = cs_u32(a9, a9len, ov1, ov1len, t + 4u * i);
                    char stem[32];
                    rc = conv_cs_bg(rom, bg_dir, cs_cstr(a9, a9len, ov1, ov1len, p), stem);
                    if (rc != SRDC_OK) goto cleanup;
                    append_fixstr(b_ep, stem, 32);
                }
            }
        }
        DsBuf *b_es = sc_new(&sc, "ed_spr");
        for (int li = 0; li < 6; li++) {
            uint32_t t = cs_u32(a9, a9len, ov1, ov1len, ADDR_gEndingSpriteFileTable + 4u * li);
            for (int i = 0; i < 2; i++) {
                uint32_t p = cs_u32(a9, a9len, ov1, ov1len, t + 4u * i);
                append_fixstr(b_es, ds_sprite_map_find(&smap, cs_cstr(a9, a9len, ov1, ov1len, p)), 48);
            }
        }
        sc_add_raw(&sc, "ed_tab",   ds_rom_mem(a9, a9len, ov1, ov1len, 0x02315EB4u, 0x90u), 0x90u);
        sc_add_raw(&sc, "ed_timed", ds_rom_mem(a9, a9len, ov1, ov1len, 0x02315F44u, 120u), 120u);

        DsBuf *b_srb = sc_new(&sc, "sr_bgs");
        uint32_t srtbls[2] = {ADDR_gStaffRollBgFileList, ADDR_gStaffRollExtraBgFileList};
        for (int ti = 0; ti < 2; ti++) {
            for (int i = 0; i < 15; i++) {
                uint32_t p = cs_u32(a9, a9len, ov1, ov1len, srtbls[ti] + 4u * i);
                if (p) {
                    char stem[32];
                    rc = conv_cs_bg(rom, bg_dir, cs_cstr(a9, a9len, ov1, ov1len, p), stem);
                    if (rc != SRDC_OK) goto cleanup;
                    append_fixstr(b_srb, stem, 32);
                } else {
                    append_fixstr(b_srb, "", 32);
                }
            }
        }
        for (int li = 0; li < 6; li++) {
            char rp[64], stem[32];
            snprintf(rp, sizeof(rp), "bg/ed_staff03_%s.bbg", kLangs[li]);
            SrdcNdsFileEntry fe;
            if (srdc_nds_find_file(rom, rp, &fe) == SRDC_OK) {
                rc = conv_cs_bg(rom, bg_dir, rp, stem);
                if (rc != SRDC_OK) goto cleanup;
            }
        }
        DsBuf *b_srs = sc_new(&sc, "sr_spr");
        for (int li = 0; li < 6; li++) {
            uint32_t tt = cs_u32(a9, a9len, ov1, ov1len, ADDR_gStaffRollSpriteFileTable + 4u * li);
            for (int i = 0; i < 3; i++) {
                uint32_t p = cs_u32(a9, a9len, ov1, ov1len, tt + 4u * i);
                append_fixstr(b_srs, ds_sprite_map_find(&smap, cs_cstr(a9, a9len, ov1, ov1len, p)), 48);
            }
        }
        sc_add_raw(&sc, "sr_tab", ds_rom_mem(a9, a9len, ov1, ov1len, 0x023160DCu, 0x80u), 0x80u);
    }

    /* Finalize csdata.bin ("RCSD" v1) */
    for (uint32_t i = 0; i < sc.count; i++) {
        sc.secs[i].data = sc.bufs[i].data;
        sc.secs[i].size = sc.bufs[i].len;
    }
    ds_path_join(fpath, sizeof(fpath), cs_dir, "csdata.bin");
    rc = ds_write_section_table("RCSD", sc.secs, sc.count, fpath);
    if (rc == SRDC_OK) rc = write_seqalias_from_sdat(rom, cs_dir);

cleanup:
    sc_free(&sc);
    ds_model_map_free(&mmap);
    ds_sprite_map_free(&smap);
    free(a9);
    free(ov1);
    return rc;
}
