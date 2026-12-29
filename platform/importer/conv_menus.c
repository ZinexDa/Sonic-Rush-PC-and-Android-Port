/* Pure-C Sonic Rush menus, menubg, font8, extraact, zone-map navi, and optart converter.
 * Exact port of dreamcast/game/menus/tools/{menudata.py, menubg.py, optart.py}. */
#include "ds_prim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kLangs[6] = {"jpn", "eng", "fra", "deu", "ita", "spa"};

typedef struct { const char *name; uint32_t addr; uint32_t size; } MenuTable;
static const MenuTable kMenuTables[] = {
    {"save_sig",   0x02076B3Cu, 12u},
    {"story_s",    0x02074BBCu, 8u},
    {"story_b",    0x02074BB4u, 8u},
    {"zone_ord_s", 0x02074BC4u, 9u},
    {"zone_ord_b", 0x02074BD0u, 9u},
    {"tm_slide",   0x0231616Cu, 7u * 8u},
    {"zm_adj",     0x0231649Cu, 2u * 17u * 4u * 4u},
    {"zm_rects",   0x02316358u, 17u * 4u},
    {"zm_icons",   0x023162F8u, 8u * 4u},
    {"as_rank1",   0x0231C3F4u, 16u},
    {"as_rank2",   0x0231C404u, 16u},
    {"st_widths",  0x02316028u, 47u * 4u},
};

static const char *const kAmaFiles[] = {
    "mnu_button.ama", "mnu_wipe.ama", "mnu_opti.ama", "ps_act.ama",
    "zmap_map_icon.ama", "zone_sel.ama", "zone_sel_vs.ama"
};

/* ============================================================================
 * 1. VMU icon directly from DS ROM banner
 * ============================================================================ */
static int build_vmu_icon(const SrdcNdsRom *rom, uint8_t out544[544]) {
    uint8_t bmp[512];
    uint16_t pal16[16];
    int rc = srdc_nds_read_banner_icon(rom, bmp, pal16);
    if (rc != SRDC_OK) return rc;

    uint8_t rgba_pal[16][3];
    for (int i = 0; i < 16; i++) {
        uint8_t r = (uint8_t)((pal16[i] & 31u) << 3);
        uint8_t g = (uint8_t)(((pal16[i] >> 5) & 31u) << 3);
        uint8_t b = (uint8_t)(((pal16[i] >> 10) & 31u) << 3);
        r |= r >> 5; g |= g >> 5; b |= b >> 5;
        rgba_pal[i][0] = r; rgba_pal[i][1] = g; rgba_pal[i][2] = b;
        uint16_t al = (i == 0) ? 0u : 15u;
        uint16_t v = (uint16_t)((al << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4));
        ds_wr16(out544 + 2 * i, v);
    }

    uint8_t idx[32 * 32];
    for (int y = 0; y < 32; y++) {
        for (int x = 0; x < 32; x++) {
            int tx = x >> 3, ty = y >> 3;
            int tile = ty * 4 + tx;
            int off = tile * 32 + (y & 7) * 4 + ((x & 7) >> 1);
            uint8_t b = bmp[off];
            uint8_t c = (x & 1) ? (b >> 4) : (b & 15u);
            if (c == 0) {
                idx[y * 32 + x] = 0;
            } else {
                /* Match menudata.py nearest-color tie-break (lowest index 1..15) */
                int best = 1, best_d = 1 << 30;
                for (int i = 1; i < 16; i++) {
                    int dr = (int)rgba_pal[c][0] - (int)rgba_pal[i][0];
                    int dg = (int)rgba_pal[c][1] - (int)rgba_pal[i][1];
                    int db = (int)rgba_pal[c][2] - (int)rgba_pal[i][2];
                    int d = dr * dr + dg * dg + db * db;
                    if (d < best_d) { best_d = d; best = i; }
                }
                idx[y * 32 + x] = (uint8_t)best;
            }
        }
    }
    for (int i = 0; i < 512; i++)
        out544[32 + i] = (uint8_t)((idx[2 * i] << 4) | idx[2 * i + 1]);
    return SRDC_OK;
}

/* ============================================================================
 * 2. optart.py exact pure-C port (sprites/bac/act__mnu_opti_dc)
 * ============================================================================ */
typedef struct { char ch; const char *rows; } GlyphDef;

static const GlyphDef kOptLabel[] = {
    {'A', "x###x #...# #...# #...# ##### #...# #...# #...# #...#"},
    {'B', "####x #...# #...# #...# ####x #...# #...# #...# ####x"},
    {'C', "x###x #...# #.... #.... #.... #.... #.... #...# x###x"},
    {'D', "###x. #..## #...# #...# #...# #...# #...# #..## ###x."},
    {'E', "##### #.... #.... #.... ####. #.... #.... #.... #####"},
    {'G', "x###x #...# #.... #.... #.### #...# #...# #...# x###x"},
    {'H', "#...# #...# #...# #...# ##### #...# #...# #...# #...#"},
    {'I', "# # # # # # # # #"},
    {'L', "#.... #.... #.... #.... #.... #.... #.... #.... #####"},
    {'M', "#...# ##.## #x#x# #.#.# #.x.# #...# #...# #...# #...#"},
    {'N', "#...# ##..# ##..# #x#.# #.#.# #.#x# #..## #..## #...#"},
    {'O', "x###x #...# #...# #...# #...# #...# #...# #...# x###x"},
    {'R', "####x #...# #...# #...# ####x #..x. #..#. #...# #...#"},
    {'S', "x###x #...# #.... #.... x###x ....# ....# #...# x###x"},
    {'U', "#...# #...# #...# #...# #...# #...# #...# #...# x###x"},
    {'V', "#...# #...# #...# #...# #...# #...# x#.#x .#.#. ..#.."},
    {0, NULL}
};

static const GlyphDef kOptValue[] = {
    {'V', "#...# #...# #...# #...# #...# x#.#x .#.#. ..#.."},
    {'M', "#...# #x.x# ##.## #x#x# #.#.# #...# #...# #...#"},
    {'U', "#..# #..# #..# #..# #..# #..# #..# x##x"},
    {'T', "##### ..#.. ..#.. ..#.. ..#.. ..#.. ..#.. ..#.."},
    {'+', "... ... ... .#. ### .#. ... ..."},
    {0, NULL}
};

static const GlyphDef kOptBig[] = {
    {'A', ".####. ###### ##..## ##..## ##..## ###### ###### ##..## ##..## ##..## ##..## ##..##"},
    {'B', "#####. ###### ##..## ##..## ##..## #####. #####. ##..## ##..## ##..## ###### #####."},
    {'D', "#####. ###### ##..## ##..## ##..## ##..## ##..## ##..## ##..## ##..## ###### #####."},
    {'E', "##### ##### ##... ##... ##... ##### ##### ##... ##... ##... ##### #####"},
    {'G', ".####. ###### ##..## ##.... ##.... ##.### ##.### ##..## ##..## ##..## ###### .####."},
    {'H', "##..## ##..## ##..## ##..## ##..## ###### ###### ##..## ##..## ##..## ##..## ##..##"},
    {'I', "## ## ## ## ## ## ## ## ## ## ## ##"},
    {'J', "....## ....## ....## ....## ....## ....## ....## ....## ##..## ##..## ###### .####."},
    {'L', "##... ##... ##... ##... ##... ##... ##... ##... ##... ##... ##### #####"},
    {'M', "##...## ##x.x## ###.### ####### ####### ##x#x## ##.#.## ##.#.## ##.x.## ##...## ##...## ##...##"},
    {'N', "##..## ##..## ###.## ###.## ###### ###### ###### ##.### ##.### ##..## ##..## ##..##"},
    {'O', ".####. ###### ##..## ##..## ##..## ##..## ##..## ##..## ##..## ##..## ###### .####."},
    {'P', "#####. ###### ##..## ##..## ##..## ###### #####. ##.... ##.... ##.... ##.... ##...."},
    {'R', "#####. ###### ##..## ##..## ##..## ###### #####. ##..## ##..## ##..## ##..## ##..##"},
    {'S', ".####. ###### ##..## ##.... ###... .####. ..#### ....## ##..## ##..## ###### .####."},
    {'T', "###### ###### ..##.. ..##.. ..##.. ..##.. ..##.. ..##.. ..##.. ..##.. ..##.. ..##.."},
    {'U', "##..## ##..## ##..## ##..## ##..## ##..## ##..## ##..## ##..## ##..## ###### .####."},
    {'V', "##..## ##..## ##..## ##..## ##..## ##..## ##..## ##..## x####x .####. .####. ..##.."},
    {'+', "...... ...... ...... ..##.. ..##.. ###### ###### ..##.. ..##.. ...... ...... ......"},
    {0, NULL}
};

static const char *find_glyph(const GlyphDef *font, char c) {
    for (int i = 0; font[i].ch; i++) if (font[i].ch == c) return font[i].rows;
    return NULL;
}

static uint16_t mix1555(uint16_t a, uint16_t b) {
    uint16_t r = (((a >> 10) & 31u) + ((b >> 10) & 31u)) / 2u;
    uint16_t g = (((a >> 5) & 31u) + ((b >> 5) & 31u)) / 2u;
    uint16_t bl = ((a & 31u) + (b & 31u)) / 2u;
    return (uint16_t)(0x8000u | (r << 10) | (g << 5) | bl);
}

typedef struct { uint16_t w, h; int16_t ox, oy; uint16_t *px; } OptImg;

static void opt_draw_text(OptImg *im, const GlyphDef *font, const char *s, int gap, int space,
                          int x0, int y0, uint16_t fill, uint16_t half, int has_ol,
                          uint16_t outline, int spread, int has_sh, uint16_t shadow) {
    /* Build 2D mask up to 256 x 24 */
    char mask[24][256];
    memset(mask, 0, sizeof(mask));
    int x = 0, maxy = 0, maxx = 0;
    for (const char *p = s; *p; p++) {
        if (*p == ' ') { x += space; continue; }
        const char *g = find_glyph(font, *p);
        if (!g) continue;
        int y = 0, gw = 0;
        const char *q = g;
        while (*q) {
            int col = 0;
            while (*q && *q != ' ') {
                if (*q != '.' && x + col < 256 && y < 24) {
                    mask[y][x + col] = *q;
                    if (x + col + 1 > maxx) maxx = x + col + 1;
                    if (y + 1 > maxy) maxy = y + 1;
                }
                col++;
                q++;
            }
            if (col > gw) gw = col;
            if (*q == ' ') q++;
            y++;
        }
        x += gw + gap;
    }

    /* Outline mask shifted by +4 in x/y */
    uint8_t ol[32][264];
    memset(ol, 0, sizeof(ol));
    for (int my = 0; my < maxy; my++) {
        for (int mx = 0; mx < maxx; mx++) {
            if (!mask[my][mx]) continue;
            for (int dy = -spread; dy <= spread; dy++) {
                for (int dx = -spread; dx <= spread; dx++) {
                    int oy = my + dy + 4, ox = mx + dx + 4;
                    if (oy >= 0 && oy < 32 && ox >= 0 && ox < 264) ol[oy][ox] = 1;
                }
            }
        }
    }

    if (has_sh) {
        for (int oy = 0; oy < 32; oy++) {
            for (int ox = 0; ox < 264; ox++) {
                if (!ol[oy][ox]) continue;
                if (oy + 1 < 32 && ol[oy + 1][ox]) continue;
                int py = y0 + (oy - 4) + 1, px = x0 + (ox - 4);
                if (py >= 0 && py < im->h && px >= 0 && px < im->w)
                    im->px[py * im->w + px] = shadow;
            }
        }
    }
    if (has_ol) {
        for (int oy = 0; oy < 32; oy++) {
            for (int ox = 0; ox < 264; ox++) {
                if (!ol[oy][ox]) continue;
                int py = y0 + (oy - 4), px = x0 + (ox - 4);
                if (py >= 0 && py < im->h && px >= 0 && px < im->w)
                    im->px[py * im->w + px] = outline;
            }
        }
    }
    for (int my = 0; my < maxy; my++) {
        for (int mx = 0; mx < maxx; mx++) {
            if (!mask[my][mx]) continue;
            int py = y0 + my, px = x0 + mx;
            if (py >= 0 && py < im->h && px >= 0 && px < im->w)
                im->px[py * im->w + px] = (mask[my][mx] == '#') ? fill : half;
        }
    }
}

static int opt_text_w(const GlyphDef *font, const char *s, int gap, int space) {
    int x = 0;
    for (const char *p = s; *p; p++) {
        if (*p == ' ') { x += space; continue; }
        const char *g = find_glyph(font, *p);
        if (!g) continue;
        int gw = 0;
        while (g[gw] && g[gw] != ' ') gw++;
        x += gw + gap;
    }
    return x - gap;
}

typedef struct {
    uint8_t *fb; uint32_t fb_len;
    uint16_t pw[4], ph[4];
    uint16_t *pages[4];
    uint32_t npages, nimg, nanim;
    uint32_t off_imgs, off_anims, off_frames;
} LoadedDspr;

static void loaded_dspr_free(LoadedDspr *d) {
    free(d->fb);
    for (int i = 0; i < 4; i++) free(d->pages[i]);
    memset(d, 0, sizeof(*d));
}

static int loaded_dspr_open(const char *dir, LoadedDspr *d) {
    memset(d, 0, sizeof(*d));
    char fp[1024];
    ds_path_join(fp, sizeof(fp), dir, "frames.bin");
    int rc = ds_read_file(fp, &d->fb, &d->fb_len);
    if (rc != SRDC_OK) return rc;
    if (d->fb_len < 16 || memcmp(d->fb, "DSPR", 4) != 0) { loaded_dspr_free(d); return SRDC_ERR_FORMAT; }
    d->npages = ds_rd16(d->fb + 6);
    d->nimg   = ds_rd16(d->fb + 8);
    d->nanim  = ds_rd16(d->fb + 10);
    d->off_imgs   = 16u + 4u * d->npages;
    d->off_anims  = d->off_imgs + 16u * d->nimg;
    d->off_frames = d->off_anims + 12u * d->nanim;
    for (uint32_t i = 0; i < d->npages && i < 4u; i++) {
        d->pw[i] = ds_rd16(d->fb + 16u + 4u * i);
        d->ph[i] = ds_rd16(d->fb + 18u + 4u * i);
        char fn[32];
        snprintf(fn, sizeof(fn), "atlas%u.argb1555", i);
        ds_path_join(fp, sizeof(fp), dir, fn);
        uint8_t *raw = NULL; uint32_t rlen = 0;
        rc = ds_read_file(fp, &raw, &rlen);
        if (rc != SRDC_OK || rlen < (uint32_t)d->pw[i] * (uint32_t)d->ph[i] * 2u) {
            free(raw); loaded_dspr_free(d); return SRDC_ERR_IO;
        }
        uint32_t npx = (uint32_t)d->pw[i] * (uint32_t)d->ph[i];
        d->pages[i] = (uint16_t *)malloc(npx * sizeof(uint16_t));
        if (!d->pages[i]) { free(raw); loaded_dspr_free(d); return SRDC_ERR_NOMEM; }
        for (uint32_t k = 0; k < npx; k++) d->pages[i][k] = ds_rd16(raw + 2u * k);
        free(raw);
    }
    return SRDC_OK;
}

static int loaded_dspr_anim(const LoadedDspr *d, uint32_t anim_idx, OptImg *out) {
    memset(out, 0, sizeof(*out));
    uint16_t first = ds_rd16(d->fb + d->off_anims + 12u * anim_idx);
    uint16_t img_i = ds_rd16(d->fb + d->off_frames + 4u * first);
    const uint8_t *im = d->fb + d->off_imgs + 16u * img_i;
    uint8_t pg = im[0];
    uint16_t x = ds_rd16(im + 2), y = ds_rd16(im + 4);
    uint16_t w = ds_rd16(im + 6), h = ds_rd16(im + 8);
    out->w = w; out->h = h;
    out->ox = ds_rds16(im + 10); out->oy = ds_rds16(im + 12);
    out->px = (uint16_t *)calloc((size_t)w * (size_t)h, sizeof(uint16_t));
    if (!out->px) return SRDC_ERR_NOMEM;
    uint32_t W = d->pw[pg];
    for (uint32_t r = 0; r < h; r++)
        memcpy(out->px + r * w, d->pages[pg] + (y + r) * W + x, w * sizeof(uint16_t));
    return SRDC_OK;
}

static int build_optart(const SrdcNdsRom *rom, const char *out_dir) {
    /* Convert act/mnu_opti_eng.bac to a temp subdir (with argb1555) so optart is 100% standalone */
    char tmp_dir[1024], dc_dir[1024];
    ds_path_join3(tmp_dir, sizeof(tmp_dir), out_dir, "menus", "_opti_eng_tmp");
    ds_path_join3(dc_dir, sizeof(dc_dir), out_dir, "sprites", "bac");
    char dc_out[1024];
    ds_path_join(dc_out, sizeof(dc_out), dc_dir, "act__mnu_opti_dc");

    uint8_t *braw = NULL; uint32_t blen = 0;
    int rc = srdc_nds_read_file(rom, "act/mnu_opti_eng.bac", &braw, &blen);
    if (rc != SRDC_OK) return rc;
    rc = ds_bac_convert_mem(braw, blen, "act__mnu_opti_eng", tmp_dir, 1, 1, NULL);
    free(braw);
    if (rc != SRDC_OK) return rc;

    LoadedDspr eng;
    rc = loaded_dspr_open(tmp_dir, &eng);
    /* Clean up temp files and directory */
    {
        static const char *const kTmp[] = {
            "frames.bin", "palettes.bin",
            "atlas0.pt4", "atlas0.argb1555", "atlas1.pt4", "atlas1.argb1555",
            "atlas2.pt4", "atlas2.argb1555", "atlas3.pt4", "atlas3.argb1555"
        };
        for (size_t i = 0; i < sizeof(kTmp) / sizeof(kTmp[0]); i++) {
            char p[1024]; ds_path_join(p, sizeof(p), tmp_dir, kTmp[i]); remove(p);
        }
        remove(tmp_dir);
    }
    if (rc != SRDC_OK) return rc;

    OptImg out[24];
    uint32_t nout = 0;
    memset(out, 0, sizeof(out));

    /* Helper: row(name, plates[2]) */
    const uint32_t eng_row[2] = {5, 6}, eng_val[2] = {17, 18}, eng_btn[2] = {50, 51};
    const uint32_t eng_plain[2] = {7, 8}, eng_bar[2] = {28, 29};
    const uint32_t eng_title = 23;

    /* 0..1 AIR DASH, 2..3 BOSS GAUGE */
    static const char *const kRowNames[2] = {"AIR DASH", "BOSS GAUGE"};
    for (int rn = 0; rn < 2; rn++) {
        for (int i = 0; i < 2; i++) {
            OptImg t, r;
            loaded_dspr_anim(&eng, eng_row[i], &t);
            loaded_dspr_anim(&eng, eng_row[i], &r);
            uint16_t fill = t.px[6 * t.w + 9], ol = t.px[5 * t.w + 9], sh = t.px[16 * t.w + 11];
            free(t.px);
            for (int y = 5; y < 17; y++)
                for (int x = 8; x < 104; x++)
                    r.px[y * r.w + x] = r.px[((y % 2 == 0) ? 4 : 17) * r.w + x];
            opt_draw_text(&r, kOptLabel, kRowNames[rn], 1, 4, 9, 6, fill, mix1555(fill, ol), 1, ol, 1, 1, sh);
            out[nout++] = r;
        }
    }

    /* 4..5 VMU, 6..7 VMU+TV */
    static const char *const kValNames[2] = {"VMU", "VMU+TV"};
    for (int vn = 0; vn < 2; vn++) {
        for (int i = 0; i < 2; i++) {
            OptImg src;
            loaded_dspr_anim(&eng, eng_val[i], &src);
            uint16_t ol = src.px[1 * src.w + 0];
            uint16_t inner = ol;
            int best_s = -1;
            for (uint32_t k = 0; k < (uint32_t)src.w * src.h; k++) {
                uint16_t c = src.px[k];
                if ((c & 0x8000u) && c != ol) {
                    int sc = (int)(c & 31u) + (int)((c >> 5) & 31u) + (int)((c >> 10) & 31u);
                    if (sc > best_s) { best_s = sc; inner = c; }
                }
            }
            int w = opt_text_w(kOptValue, kValNames[vn], 1, 3);
            OptImg r;
            r.w = (uint16_t)(w + 2); r.h = 10;
            r.ox = (int16_t)(-(24 - (w + 2) / 2)); r.oy = src.oy;
            r.px = (uint16_t *)calloc((size_t)r.w * r.h, sizeof(uint16_t));
            opt_draw_text(&r, kOptValue, kValNames[vn], 1, 3, 1, 1, inner, mix1555(inner, ol), 1, ol, 1, 0, 0);
            free(src.px);
            out[nout++] = r;
        }
    }

    /* 8 AIR DASH ON JUMP, 9 BOSS GAUGE */
    OptImg tsrc;
    loaded_dspr_anim(&eng, eng_title, &tsrc);
    uint16_t tfill = tsrc.px[0];
    uint16_t thalf = mix1555(tfill, (uint16_t)(0x8000u | (12u << 10) | (22u << 5) | 12u));
    int16_t toy = tsrc.oy;
    free(tsrc.px);

    static const char *const kTitles1[2] = {"AIR DASH ON JUMP", "BOSS GAUGE"};
    for (int ti = 0; ti < 2; ti++) {
        int w = opt_text_w(kOptBig, kTitles1[ti], 2, 5);
        OptImg r;
        r.w = (uint16_t)w; r.h = 12;
        r.ox = (int16_t)(-(104 - w / 2)); r.oy = toy;
        r.px = (uint16_t *)calloc((size_t)r.w * r.h, sizeof(uint16_t));
        opt_draw_text(&r, kOptBig, kTitles1[ti], 2, 5, 0, 0, tfill, thalf, 0, 0, 0, 0, 0);
        out[nout++] = r;
    }

    /* 10..11 button VMU, 12..13 button VMU+TV */
    for (int bn = 0; bn < 2; bn++) {
        for (int i = 0; i < 2; i++) {
            OptImg r;
            loaded_dspr_anim(&eng, eng_btn[i], &r);
            uint16_t c0 = r.px[14 * r.w + 62], c1 = r.px[14 * r.w + 63];
            int fx = 26;
            while (fx < 60 && (r.px[14 * r.w + fx] == c0 || r.px[14 * r.w + fx] == c1)) fx++;
            uint16_t ol = r.px[14 * r.w + fx];
            uint16_t fl = ol;
            for (int x = fx; x < 60; x++) {
                uint16_t v = r.px[14 * r.w + x];
                if (v != ol && v != c0 && v != c1) { fl = v; break; }
            }
            for (int y = 6; y < 23; y++)
                for (int x = 28; x < 60; x++)
                    r.px[y * r.w + x] = r.px[y * r.w + (62 + (x & 1))];
            int w = opt_text_w(kOptBig, kValNames[bn], 2, 5);
            opt_draw_text(&r, kOptBig, kValNames[bn], 2, 5, (r.w - w) / 2, 8, fl, mix1555(fl, ol), 1, ol, 2, 0, 0);
            toy = r.oy; /* matches optart.py where `for k in ENG_BUTTON` overwrites outer `oy` */
            out[nout++] = r;
        }
    }

    /* 14..15 VOLUME row (ENG_PLAIN_ROW plates, ENG_ROW text colors) */
    for (int i = 0; i < 2; i++) {
        OptImg t, r;
        loaded_dspr_anim(&eng, eng_row[i], &t);
        loaded_dspr_anim(&eng, eng_plain[i], &r);
        uint16_t fill = t.px[6 * t.w + 9], ol = t.px[5 * t.w + 9], sh = t.px[16 * t.w + 11];
        free(t.px);
        for (int y = 5; y < 17; y++)
            for (int x = 8; x < 104; x++)
                r.px[y * r.w + x] = r.px[((y % 2 == 0) ? 4 : 17) * r.w + x];
        opt_draw_text(&r, kOptLabel, "VOLUME", 1, 4, 9, 6, fill, mix1555(fill, ol), 1, ol, 1, 1, sh);
        out[nout++] = r;
    }

    /* 16 VOLUME title */
    {
        int w = opt_text_w(kOptBig, "VOLUME", 2, 5);
        OptImg r;
        r.w = (uint16_t)w; r.h = 12;
        r.ox = (int16_t)(-(104 - w / 2)); r.oy = toy;
        r.px = (uint16_t *)calloc((size_t)r.w * r.h, sizeof(uint16_t));
        opt_draw_text(&r, kOptBig, "VOLUME", 2, 5, 0, 0, tfill, thalf, 0, 0, 0, 0, 0);
        out[nout++] = r;
    }

    /* 17..18 MUSIC bar, 19..20 SOUND bar */
    uint16_t last_fill = 0, last_ol = 0;
    static const char *const kBarNames[2] = {"MUSIC", "SOUND"};
    for (int bn = 0; bn < 2; bn++) {
        for (int i = 0; i < 2; i++) {
            OptImg r;
            loaded_dspr_anim(&eng, eng_bar[i], &r);
            last_fill = r.px[4 * r.w + 17];
            last_ol   = r.px[4 * r.w + 16];
            for (int y = 3; y < 14; y++)
                for (int x = 8; x < 130; x++)
                    r.px[y * r.w + x] = r.px[y * r.w + (6 + (x & 1))];
            opt_draw_text(&r, kOptLabel, kBarNames[bn], 1, 4, 10, 4, last_fill, mix1555(last_fill, last_ol), 1, last_ol, 1, 0, 0);
            out[nout++] = r;
        }
    }

    /* 21..22 bar steps (off / on) */
    OptImg bar1;
    loaded_dspr_anim(&eng, eng_bar[1], &bar1);
    uint16_t off_col = mix1555(bar1.px[8 * bar1.w + 6], last_ol);
    free(bar1.px);
    for (int on = 0; on <= 1; on++) {
        OptImg r;
        r.w = 7; r.h = 11; r.ox = 0; r.oy = 0;
        r.px = (uint16_t *)malloc(7u * 11u * sizeof(uint16_t));
        for (int y = 0; y < 11; y++)
            for (int x = 0; x < 7; x++)
                r.px[y * 7 + x] = (y >= 1 && y < 10 && x >= 1 && x < 6) ? (on ? last_fill : off_col) : last_ol;
        out[nout++] = r;
    }

    loaded_dspr_free(&eng);

    /* Write 256x512 DSPR + atlas0.argb1555 + atlas_pal4 */
    rc = ds_mkdir_p(dc_out);
    if (rc == SRDC_OK) {
        const uint32_t W = 256, H = 512;
        uint8_t *argb = (uint8_t *)calloc((size_t)W * H * 2u, 1);
        DsBuf fb = {0};
        ds_buf_append(&fb, "DSPR", 4);
        ds_buf_u16(&fb, 1); ds_buf_u16(&fb, 1);
        ds_buf_u16(&fb, (uint16_t)nout); ds_buf_u16(&fb, (uint16_t)nout); ds_buf_u16(&fb, (uint16_t)nout);
        ds_buf_u16(&fb, 0);
        ds_buf_u16(&fb, (uint16_t)W); ds_buf_u16(&fb, (uint16_t)H);

        uint32_t x = 1, y = 1, shelf = 0;
        for (uint32_t i = 0; i < nout; i++) {
            uint32_t w = out[i].w, h = out[i].h;
            if (x + w + 1u > W) { x = 1; y += shelf + 1u; shelf = 0; }
            for (uint32_t r = 0; r < h; r++)
                for (uint32_t c = 0; c < w; c++)
                    ds_wr16(argb + ((size_t)(y + r) * W + (x + c)) * 2u, out[i].px[r * w + c]);
            ds_buf_u8(&fb, 0); ds_buf_u8(&fb, 0);
            ds_buf_u16(&fb, (uint16_t)x); ds_buf_u16(&fb, (uint16_t)y);
            ds_buf_u16(&fb, (uint16_t)w); ds_buf_u16(&fb, (uint16_t)h);
            ds_buf_u16(&fb, (uint16_t)out[i].ox); ds_buf_u16(&fb, (uint16_t)out[i].oy);
            ds_buf_u16(&fb, 0);
            x += w + 1u;
            if (h > shelf) shelf = h;
        }
        for (uint32_t i = 0; i < nout; i++) {
            ds_buf_u16(&fb, (uint16_t)i); ds_buf_u16(&fb, 1);
            ds_buf_u16(&fb, 0); ds_buf_u16(&fb, 0xFFFFu);
            ds_buf_u8(&fb, 0); ds_buf_u8(&fb, 0); ds_buf_u16(&fb, 0);
        }
        for (uint32_t i = 0; i < nout; i++) {
            ds_buf_u16(&fb, (uint16_t)i); ds_buf_u16(&fb, 1);
        }
        char fpath[1024];
        ds_path_join(fpath, sizeof(fpath), dc_out, "frames.bin");
        rc = ds_write_file(fpath, fb.data, fb.len);
        if (rc == SRDC_OK) {
            ds_path_join(fpath, sizeof(fpath), dc_out, "atlas0.argb1555");
            rc = ds_write_file(fpath, argb, (size_t)W * H * 2u);
        }
        ds_buf_free(&fb);
        free(argb);
    }

    for (uint32_t i = 0; i < nout; i++) free(out[i].px);
    return rc;
}

/* ============================================================================
 * 3. Wildcard match for BG_GLOBS, font8, extraact, zone-map navi
 * ============================================================================ */
static int match_menu_bg(const char *p) {
    size_t l = strlen(p);
    if (l < 5 || strcmp(p + l - 4, ".bbg") != 0) return 0;
    if (strncmp(p, "bg/sega_logo_", 13) == 0 && !strchr(p + 13, '/')) return 1;
    if (strncmp(p, "bg/title_logo_", 14) == 0 && !strchr(p + 14, '/')) return 1;
    if (strncmp(p, "bg/mnu_", 7) == 0 && !strchr(p + 7, '/')) return 1;
    if (strncmp(p, "bg2/zmap/", 9) == 0 && !strchr(p + 9, '/')) return 1;
    if (strncmp(p, "bg2/caution/", 12) == 0 && !strchr(p + 12, '/')) return 1;
    if (strncmp(p, "bg/title_demo_image_", 20) == 0 && !strchr(p + 20, '/')) return 1;
    if (strncmp(p, "bg/title_demo_rush_spin_", 24) == 0 && !strchr(p + 24, '/')) return 1;
    return 0;
}

static void nvfm_rle(const uint8_t *px, uint32_t n, DsBuf *out) {
    uint8_t lit[128];
    uint32_t nlit = 0, i = 0;
    while (i < n) {
        uint32_t j = i;
        while (j < n && px[j] == px[i] && j - i < 130u) j++;
        if (j - i >= 3u) {
            if (nlit > 0) {
                ds_buf_u8(out, (uint8_t)(nlit - 1u));
                ds_buf_append(out, lit, nlit);
                nlit = 0;
            }
            ds_buf_u8(out, (uint8_t)(0x80u + (j - i - 3u)));
            ds_buf_u8(out, px[i]);
            i = j;
        } else {
            lit[nlit++] = px[i++];
            if (nlit == 128u) {
                ds_buf_u8(out, 127u);
                ds_buf_append(out, lit, 128u);
                nlit = 0;
            }
        }
    }
    if (nlit > 0) {
        ds_buf_u8(out, (uint8_t)(nlit - 1u));
        ds_buf_append(out, lit, nlit);
    }
}

static void build_pal256(uint16_t pal256[256], const DsBbgEx *b) {
    memset(pal256, 0, 256 * sizeof(uint16_t));
    for (uint32_t i = 0; i < b->npal; i++) {
        if ((uint32_t)b->pofs + i < 256u) pal256[b->pofs + i] = b->pal[i];
    }
}

static const char *a9_cstr(const uint8_t *arm9, uint32_t a9len, uint32_t addr) {
    return (const char *)ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, addr, 1);
}

int srdc_convert_menus(const SrdcNdsRom *rom, const char *out_dir) {
    if (!rom || !out_dir) return SRDC_ERR_ARG;

    uint8_t *arm9 = NULL, *ov1 = NULL;
    uint32_t a9len = 0, ov1len = 0;
    int rc = srdc_nds_read_arm9(rom, &arm9, &a9len);
    if (rc != SRDC_OK) return rc;
    rc = srdc_nds_read_overlay(rom, 1, &ov1, &ov1len);
    if (rc != SRDC_OK) { free(arm9); return rc; }

    char mdir[1024], bg_dir[1024], ama_dir[1024], navi_dir[1024], fpath[1024];
    ds_path_join(mdir, sizeof(mdir), out_dir, "menus");
    ds_path_join(bg_dir, sizeof(bg_dir), mdir, "bg");
    ds_path_join(ama_dir, sizeof(ama_dir), mdir, "ama");
    ds_path_join(navi_dir, sizeof(navi_dir), mdir, "navi");
    if ((rc = ds_mkdir_p(bg_dir)) != SRDC_OK ||
        (rc = ds_mkdir_p(ama_dir)) != SRDC_OK ||
        (rc = ds_mkdir_p(navi_dir)) != SRDC_OK) goto cleanup;

    /* 1. menudata.bin ("RMND" v1) */
    {
        uint8_t vmu[544];
        rc = build_vmu_icon(rom, vmu);
        if (rc != SRDC_OK) goto cleanup;
        DsSection secs[16];
        uint32_t nsec = 0;
        for (size_t i = 0; i < sizeof(kMenuTables) / sizeof(kMenuTables[0]); i++) {
            const uint8_t *p = ds_rom_mem(arm9, a9len, ov1, ov1len, kMenuTables[i].addr, kMenuTables[i].size);
            if (!p) { rc = SRDC_ERR_FORMAT; goto cleanup; }
            snprintf(secs[nsec].name, 12, "%s", kMenuTables[i].name);
            secs[nsec].data = p; secs[nsec].size = kMenuTables[i].size; nsec++;
        }
        snprintf(secs[nsec].name, 12, "vmu_icon");
        secs[nsec].data = vmu; secs[nsec].size = sizeof(vmu); nsec++;
        ds_path_join(fpath, sizeof(fpath), mdir, "menudata.bin");
        rc = ds_write_section_table("RMND", secs, nsec, fpath);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* 2. Menu BBGs -> menus/bg/<stem>.mnbg */
    {
        uint32_t nf = srdc_nds_file_count(rom);
        for (uint32_t i = 0; i < nf; i++) {
            SrdcNdsFileEntry e;
            if (srdc_nds_get_file_entry(rom, i, &e) != SRDC_OK) continue;
            if (!match_menu_bg(e.path)) continue;
            uint8_t *raw = NULL; uint32_t rlen = 0;
            rc = srdc_nds_read_file_id(rom, e.file_id, &raw, &rlen);
            if (rc != SRDC_OK) goto cleanup;
            DsBbgEx b;
            rc = ds_bbg_load_ex(raw, rlen, 0, 0, &b);
            free(raw);
            if (rc != SRDC_OK) goto cleanup;
            uint16_t pal256[256];
            build_pal256(pal256, &b);
            const char *slash = strrchr(e.path, '/');
            const char *base = slash ? (slash + 1) : e.path;
            char outn[128];
            size_t bl = strlen(base);
            snprintf(outn, sizeof(outn), "%.*s.mnbg", (int)(bl - 4), base);
            ds_path_join(fpath, sizeof(fpath), bg_dir, outn);
            rc = ds_write_mnbg(fpath, b.w, b.h, b.type, b.pofs, b.pslot, pal256, b.px);
            ds_bbg_ex_free(&b);
            if (rc != SRDC_OK) goto cleanup;
        }
    }

    /* 3. AMA files + sound_test.sld */
    for (size_t i = 0; i < sizeof(kAmaFiles) / sizeof(kAmaFiles[0]); i++) {
        char rp[128];
        snprintf(rp, sizeof(rp), "ama/%s", kAmaFiles[i]);
        uint8_t *raw = NULL; uint32_t rlen = 0;
        rc = srdc_nds_read_file(rom, rp, &raw, &rlen);
        if (rc != SRDC_OK) goto cleanup;
        ds_path_join(fpath, sizeof(fpath), ama_dir, kAmaFiles[i]);
        rc = ds_write_file(fpath, raw, rlen);
        free(raw);
        if (rc != SRDC_OK) goto cleanup;
    }
    {
        uint8_t *raw = NULL; uint32_t rlen = 0;
        rc = srdc_nds_read_file(rom, "st/sound_test.sld", &raw, &rlen);
        if (rc != SRDC_OK) goto cleanup;
        ds_path_join(fpath, sizeof(fpath), mdir, "sound_test.sld");
        rc = ds_write_file(fpath, raw, rlen);
        free(raw);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* 4. optart -> sprites/bac/act__mnu_opti_dc */
    rc = build_optart(rom, out_dir);
    if (rc != SRDC_OK) goto cleanup;

    /* 5. font8.bin ("RFNT" v1) */
    {
        uint8_t *raw = NULL; uint32_t rlen = 0;
        rc = srdc_nds_read_file(rom, "bg/font_ipl_8x8.bbg", &raw, &rlen);
        if (rc != SRDC_OK) goto cleanup;
        uint32_t chr_off = ds_rd32(raw + 8);
        uint8_t *tiles4 = NULL; uint32_t tlen = 0;
        rc = ds_maybe_decompress(raw + chr_off, rlen - chr_off, &tiles4, &tlen);
        free(raw);
        if (rc != SRDC_OK) goto cleanup;
        uint32_t nt = tlen / 32u, nr = 0x39u;
        DsBuf fb = {0};
        ds_buf_append(&fb, "RFNT", 4);
        ds_buf_u16(&fb, 1); ds_buf_u16(&fb, (uint16_t)nr); ds_buf_u16(&fb, (uint16_t)nt); ds_buf_u16(&fb, 0);
        ds_buf_append(&fb, ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x02072E70u, 2u * nr), 2u * nr);
        ds_buf_append(&fb, ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x02072EE4u, 4u * nr), 4u * nr);
        ds_buf_append(&fb, ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x02072FC8u, 4u * nr), 4u * nr);
        for (uint32_t t = 0; t < nt; t++) {
            for (uint32_t k = 0; k < 32u; k++) {
                uint8_t b = tiles4[t * 32u + k];
                ds_buf_u8(&fb, b & 15u);
                ds_buf_u8(&fb, b >> 4);
            }
        }
        free(tiles4);
        ds_path_join(fpath, sizeof(fpath), mdir, "font8.bin");
        rc = ds_write_file(fpath, fb.data, fb.len);
        ds_buf_free(&fb);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* 6. extraact.bin ("REXA" v1) */
    {
        DsNarc ex;
        rc = ds_narc_open_rom(rom, "narc/extra_act_lz7.narc", 1, &ex);
        if (rc != SRDC_OK) goto cleanup;
        const uint8_t *bbg = ex.buf + ex.entries[5].offset;
        uint32_t blen = ex.entries[5].size;
        uint32_t pal_off = ds_rd32(bbg + 0x10);
        uint8_t pal512[512];
        memset(pal512, 0, sizeof(pal512));
        uint8_t *pdec = NULL; uint32_t plen = 0;
        if (ds_decompress(bbg + pal_off, blen - pal_off, &pdec, &plen) == SRDC_OK) {
            memcpy(pal512, pdec, plen < 512u ? plen : 512u);
            free(pdec);
        }
        ds_narc_free(&ex);

        DsBuf body = {0};
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x02316AFCu, 78), 78);
        ds_buf_zeros(&body, 2);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x02316ABCu, 32), 32);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x02316ADCu, 32), 32);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x02316AA0u, 28), 28);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x02316A80u, 8), 8);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x0231D550u, 40), 40);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x0231D578u, 40), 40);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x0231D544u, 12), 12);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x0231D538u, 12), 12);
        ds_buf_append(&body, pal512, 512);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x02078B48u, 16), 16);
        ds_buf_append(&body, ds_rom_mem(arm9, a9len, ov1, ov1len, 0x02078B58u, 16), 16);

        DsBuf out = {0};
        ds_buf_append(&out, "REXA", 4);
        ds_buf_u16(&out, 1);
        ds_buf_u16(&out, (uint16_t)body.len);
        ds_buf_append(&out, body.data, body.len);
        ds_buf_free(&body);
        ds_path_join(fpath, sizeof(fpath), mdir, "extraact.bin");
        rc = ds_write_file(fpath, out.data, out.len);
        ds_buf_free(&out);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* 7. Zone-map navigator BGs & NVFM faces */
    for (int idx = 0; idx < 2; idx++) {
        char ch = (idx == 0) ? 't' : 'c';
        char rp[128], fn[64];
        uint8_t *raw = NULL; uint32_t rlen = 0;

        /* <c>_m_b.mnbg */
        snprintf(rp, sizeof(rp), "bg2/navi/%c_m_b.bbg", ch);
        rc = srdc_nds_read_file(rom, rp, &raw, &rlen);
        if (rc != SRDC_OK) goto cleanup;
        DsBbgEx bb;
        rc = ds_bbg_load_ex(raw, rlen, 176, 1, &bb);
        free(raw);
        if (rc != SRDC_OK) goto cleanup;
        uint16_t sub[256];
        build_pal256(sub, &bb);
        snprintf(fn, sizeof(fn), "%c_m_b.mnbg", ch);
        ds_path_join(fpath, sizeof(fpath), bg_dir, fn);
        rc = ds_write_mnbg(fpath, bb.w, bb.h, bb.type, bb.pofs, bb.pslot, sub, bb.px);
        ds_bbg_ex_free(&bb);
        if (rc != SRDC_OK) goto cleanup;

        /* m_bal_<c>.mnbg */
        rc = srdc_nds_read_file(rom, "bg2/navi/m_bal.bbg", &raw, &rlen);
        if (rc != SRDC_OK) goto cleanup;
        DsBbgEx lb;
        rc = ds_bbg_load_ex(raw, rlen, 376, 1, &lb);
        free(raw);
        if (rc != SRDC_OK) goto cleanup;
        uint16_t lpal[256];
        if (lb.npal > 0) build_pal256(lpal, &lb);
        else memcpy(lpal, sub, sizeof(lpal));
        snprintf(fn, sizeof(fn), "m_bal_%c.mnbg", ch);
        ds_path_join(fpath, sizeof(fpath), bg_dir, fn);
        rc = ds_write_mnbg(fpath, lb.w, lb.h, lb.type, lb.pofs, lb.pslot, lpal, lb.px);
        ds_bbg_ex_free(&lb);
        if (rc != SRDC_OK) goto cleanup;

        /* Message panels navi_<c>_<lang>_NN.mnbg */
        uint32_t nmsg = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x0207565Cu + 4u * idx, 4));
        uint32_t mtbl = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x0207B8B4u + 4u * idx, 4));
        for (int li = 0; li < 6; li++) {
            for (uint32_t i = 0; i < nmsg; i++) {
                uint32_t na = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, mtbl + 4u * i, 4));
                const char *mn = a9_cstr(arm9, a9len, na);
                snprintf(rp, sizeof(rp), "bg2/navi/msg_%c/%s%s.bbg", ch, kLangs[li], mn);
                rc = srdc_nds_read_file(rom, rp, &raw, &rlen);
                if (rc != SRDC_OK) goto cleanup;
                DsBbgEx mb;
                rc = ds_bbg_load_ex(raw, rlen, 400, 1, &mb);
                free(raw);
                if (rc != SRDC_OK) goto cleanup;
                uint16_t mpal[256];
                build_pal256(mpal, &mb);
                snprintf(fn, sizeof(fn), "navi_%c_%s_%02u.mnbg", ch, kLangs[li], i);
                ds_path_join(fpath, sizeof(fpath), bg_dir, fn);
                rc = ds_write_mnbg(fpath, mb.w, mb.h, mb.type, mb.pofs, mb.pslot, mpal, mb.px);
                ds_bbg_ex_free(&mb);
                if (rc != SRDC_OK) goto cleanup;
            }
        }

        /* Faces -> menus/navi/faces_<c>.bin ("NVFM" v2) */
        uint32_t nf   = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x02075674u + 4u * idx, 4));
        uint32_t ftbl = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x0207B8CCu + 4u * idx, 4));
        DsBbgEx *fbs = (DsBbgEx *)calloc(nf, sizeof(DsBbgEx));
        uint16_t (*fpals)[256] = (uint16_t (*)[256])calloc(nf, sizeof(uint16_t[256]));
        if (!fbs || !fpals) { free(fbs); free(fpals); rc = SRDC_ERR_NOMEM; goto cleanup; }

        int x0 = 1 << 30, y0 = 1 << 30, x1 = 0, y1 = 0;
        for (uint32_t i = 0; i < nf; i++) {
            uint32_t na = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, ftbl + 4u * i, 4));
            const char *fnam = a9_cstr(arm9, a9len, na);
            snprintf(rp, sizeof(rp), "bg2/navi/act_%c/%s.bbg", ch, fnam);
            rc = srdc_nds_read_file(rom, rp, &raw, &rlen);
            if (rc != SRDC_OK) break;
            rc = ds_bbg_load_ex(raw, rlen, 0, 1, &fbs[i]);
            free(raw);
            if (rc != SRDC_OK) break;
            build_pal256(fpals[i], &fbs[i]);
            for (int y = 0; y < fbs[i].h; y++) {
                for (int x = 0; x < fbs[i].w; x++) {
                    if (fbs[i].px[y * fbs[i].w + x]) {
                        if (x < x0) x0 = x;
                        if (y < y0) y0 = y;
                        if (x + 1 > x1) x1 = x + 1;
                        if (y + 1 > y1) y1 = y + 1;
                    }
                }
            }
        }
        if (rc != SRDC_OK) {
            for (uint32_t i = 0; i < nf; i++) ds_bbg_ex_free(&fbs[i]);
            free(fbs); free(fpals); goto cleanup;
        }
        x0 &= ~7; y0 &= ~7; x1 = (x1 + 7) & ~7; y1 = (y1 + 7) & ~7;

        uint32_t stbl = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, 0x0207B8D4u + 4u * idx, 4));
        DsBuf seqb = {0};
        uint8_t used[256];
        memset(used, 0, sizeof(used));
        for (int a = 0; a < 14; a++) {
            uint32_t q = ds_rd32(ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, stbl + 4u * a, 4));
            const uint8_t *sh = ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, q, 8);
            uint16_t cnt = ds_rd16(sh), fl = ds_rd16(sh + 2);
            uint32_t fp = ds_rd32(sh + 4);
            const uint8_t *fr = ds_vmem_ptr(arm9, a9len, SRDC_ARM9_BASE, fp, 2u * cnt);
            ds_buf_u16(&seqb, cnt);
            ds_buf_u16(&seqb, fl);
            ds_buf_append(&seqb, fr, 2u * cnt);
            ds_buf_zeros(&seqb, 96u - 2u * cnt);
            if (a <= 8) {
                for (uint32_t k = 0; k < cnt; k++) used[fr[2u * k + 1u]] = 1;
            }
        }

        uint16_t (*upals)[256] = (uint16_t (*)[256])calloc(nf, sizeof(uint16_t[256]));
        uint32_t nupals = 0;
        DsBuf idx_buf = {0}, rle_buf = {0};
        uint32_t cw = (uint32_t)(x1 - x0), chh = (uint32_t)(y1 - y0);
        uint8_t *crop = (uint8_t *)malloc((size_t)cw * chh);
        if (!upals || !crop) {
            free(upals); free(crop); ds_buf_free(&seqb);
            for (uint32_t i = 0; i < nf; i++) ds_bbg_ex_free(&fbs[i]);
            free(fbs); free(fpals); rc = SRDC_ERR_NOMEM; goto cleanup;
        }

        for (uint32_t k = 0; k < nf; k++) {
            if (!used[k]) {
                ds_buf_u16(&idx_buf, 0); ds_buf_u16(&idx_buf, 0);
                ds_buf_u32(&idx_buf, 0); ds_buf_u32(&idx_buf, 0);
                continue;
            }
            uint32_t pid = nupals;
            for (uint32_t p = 0; p < nupals; p++) {
                if (memcmp(upals[p], fpals[k], 512) == 0) { pid = p; break; }
            }
            if (pid == nupals) { memcpy(upals[nupals], fpals[k], 512); nupals++; }
            for (int y = y0; y < y1; y++) {
                for (int x = x0; x < x1; x++) {
                    crop[(y - y0) * (int)cw + (x - x0)] =
                        (x < fbs[k].w && y < fbs[k].h) ? fbs[k].px[y * fbs[k].w + x] : 0u;
                }
            }
            uint32_t rofs = rle_buf.len;
            nvfm_rle(crop, cw * chh, &rle_buf);
            uint32_t rsz = rle_buf.len - rofs;
            ds_buf_u16(&idx_buf, (uint16_t)pid);
            ds_buf_u16(&idx_buf, 0);
            ds_buf_u32(&idx_buf, rofs);
            ds_buf_u32(&idx_buf, rsz);
        }

        DsBuf blob = {0};
        ds_buf_append(&blob, "NVFM", 4);
        ds_buf_u16(&blob, 2);
        ds_buf_u16(&blob, (uint16_t)nf);
        ds_buf_u16(&blob, (uint16_t)cw);
        ds_buf_u16(&blob, (uint16_t)chh);
        ds_buf_u16(&blob, (uint16_t)x0);
        ds_buf_u16(&blob, (uint16_t)y0);
        ds_buf_u16(&blob, (uint16_t)nupals);
        ds_buf_u16(&blob, 0);
        ds_buf_append(&blob, seqb.data, seqb.len);
        for (uint32_t p = 0; p < nupals; p++)
            for (int c = 0; c < 256; c++) ds_buf_u16(&blob, upals[p][c]);
        ds_buf_append(&blob, idx_buf.data, idx_buf.len);
        ds_buf_append(&blob, rle_buf.data, rle_buf.len);

        snprintf(fn, sizeof(fn), "faces_%c.bin", ch);
        ds_path_join(fpath, sizeof(fpath), navi_dir, fn);
        rc = ds_write_file(fpath, blob.data, blob.len);

        ds_buf_free(&blob); ds_buf_free(&seqb); ds_buf_free(&idx_buf); ds_buf_free(&rle_buf);
        free(upals); free(crop);
        for (uint32_t i = 0; i < nf; i++) ds_bbg_ex_free(&fbs[i]);
        free(fbs); free(fpals);
        if (rc != SRDC_OK) goto cleanup;
    }

cleanup:
    free(arm9);
    free(ov1);
    return rc;
}
