/* Noninteractive launcher client and diagnostic tool. */
#include "mods.h"
#include "mod_args.h"
#include <stdlib.h>
#include <string.h>

static void json_string(const char *s) {
    putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') putchar('\\');
        if ((unsigned char)*s < 32) printf("\\u%04x", (unsigned char)*s);
        else putchar((unsigned char)*s);
    }
    putchar('"');
}

static void print_catalog(const SrMods *mods) {
    putchar('[');
    for (size_t i = 0; i < sr_mods_count(mods); ++i) {
        const SrModInfo *m = sr_mods_get(mods, i);
        if (i) putchar(',');
        printf("{\"id\":"); json_string(m->id);
        printf(",\"name\":"); json_string(m->name);
        printf(",\"author\":"); json_string(m->author);
        printf(",\"version\":"); json_string(m->version);
        printf(",\"description\":"); json_string(m->description);
        printf(",\"folder\":"); json_string(m->folder);
        printf(",\"error\":"); json_string(m->error);
        printf(",\"files\":%d,\"shadowed\":%d,\"format\":%d,\"gameplay\":%s,\"enabled\":%s,\"managed\":%s}",
               m->files, m->shadowed, m->format, m->has_gameplay ? "true" : "false",
               m->enabled ? "true" : "false", m->managed ? "true" : "false");
    }
    puts("]");
}

static void print_gameplay(const SrMods *mods) {
    const SrModGameplay *g = sr_mods_gameplay(mods);
    static const char *const triggers[] = { "any", "select", "lr" };
    const char *trig = (g->super_trigger >= 0 && g->super_trigger <= 2) ? triggers[g->super_trigger] : "any";
    printf("{\"active\":%s,"
           "\"super_enabled\":%s,\"super_require_clear\":%s,"
           "\"super_ring_cost\":%d,\"super_ring_drain\":%d,"
           "\"super_speed_mult\":%d,\"super_jump_mult\":%d,"
           "\"super_allow_bosses\":%s,\"super_invincible\":%s,"
           "\"super_trigger\":\"%s\","
           "\"air_boost\":%s,\"homing_rush\":%s,\"stomp\":%s,"
           "\"special_stage_retry\":%s,"
           "\"phys_top_mult\":%d,\"phys_accel_mult\":%d,\"phys_jump_mult\":%d}\n",
           g->active ? "true" : "false",
           g->super_enabled ? "true" : "false", g->super_require_clear ? "true" : "false",
           g->super_ring_cost, g->super_ring_drain,
           g->super_speed_mult, g->super_jump_mult,
           g->super_allow_bosses ? "true" : "false", g->super_invincible ? "true" : "false",
           trig,
           g->air_boost ? "true" : "false", g->homing_rush ? "true" : "false", g->stomp ? "true" : "false",
           g->special_stage_retry ? "true" : "false",
           g->phys_top_mult, g->phys_accel_mult, g->phys_jump_mult);
}

static int toggle(const char *root, const char *id, int enable, char *err, size_t cap) {
    SrMods *mods = sr_mods_open(root, err, cap);
    if (!mods) return -1;
    const char **ids = calloc(sr_mods_count(mods) + 1, sizeof(*ids));
    if (!ids) {
        sr_mods_close(mods);
        snprintf(err, cap, "Out of memory");
        return -1;
    }
    size_t n = 0;
    int found = 0;
    for (size_t i = 0; i < sr_mods_count(mods); i++) {
        const SrModInfo *m = sr_mods_get(mods, i);
        if (!strcmp(m->id, id)) {
            found = 1;
            if (!enable) continue;
        }
        if (m->enabled) ids[n++] = m->id;
    }
    if (enable) {
        size_t i = 0;
        while (i < n && strcmp(ids[i], id)) i++;
        if (i == n) ids[n++] = id;
    }
    int rc = -1;
    if (!found) snprintf(err, cap, "Unknown Id: %s", id);
    else rc = sr_mods_set_order(root, ids, n, err, cap);
    free(ids);
    sr_mods_close(mods);
    return rc;
}

int main(int argc, char **argv) {
    char root_buf[SR_MOD_PATH], src_buf[SR_MOD_PATH], err[512] = "", id[64];
    const char *root = "mods";
    int i = 1;
    if (argc > 2 && !strcmp(argv[1], "--mods")) {
        root = mod_path_arg(argv, 2, root_buf);
        i = 3;
    }
    const char *cmd = i < argc ? argv[i++] : "";
    int n = argc - i, rc = -1;
    if (!strcmp(cmd, "install") && n == 1) {
        rc = sr_mods_install(root, mod_path_arg(argv, i, src_buf), id, err, sizeof(err));
        if (!rc) printf("Installed %s (disabled)\n", id);
    } else if (!strcmp(cmd, "remove") && n == 1) {
        rc = sr_mods_remove(root, argv[i], err, sizeof(err));
    } else if (!strcmp(cmd, "order")) {
        rc = sr_mods_set_order(root, (const char *const *)(argv + i), (size_t)n, err, sizeof(err));
    } else if ((!strcmp(cmd, "enable") || !strcmp(cmd, "disable")) && n == 1) {
        rc = toggle(root, argv[i], !strcmp(cmd, "enable"), err, sizeof(err));
    } else if (((!strcmp(cmd, "list") || !strcmp(cmd, "list-json") || !strcmp(cmd, "gameplay")) && !n) ||
               (!strcmp(cmd, "resolve") && n == 1)) {
        SrMods *mods = sr_mods_open(root, err, sizeof(err));
        if (mods && n) {
            const char *resolved = sr_mods_resolve(mods, mod_path_arg(argv, i, src_buf));
            if (resolved) { puts(resolved); rc = 0; }
            else snprintf(err, sizeof(err), "No override");
        } else if (mods && !strcmp(cmd, "list-json")) {
            print_catalog(mods);
            rc = 0;
        } else if (mods && !strcmp(cmd, "gameplay")) {
            print_gameplay(mods);
            rc = 0;
        } else if (mods) {
            for (size_t j = 0; j < sr_mods_count(mods); j++) {
                const SrModInfo *m = sr_mods_get(mods, j);
                if (m->error[0]) printf("[!] %s %s: %s\n", m->folder, m->id, m->error);
                else printf("[%c] %s\t%s %s\t%s\t%d files, %d shadowed\t%s\n",
                            m->enabled ? '+' : '-', m->id, m->name, m->version, m->author,
                            m->files, m->shadowed, m->managed ? "installed" : "manual");
            }
            rc = 0;
        }
        sr_mods_close(mods);
    } else {
        puts("srdc_mod_cli [--mods DIR] list | list-json | gameplay | install ZIP_OR_FOLDER | remove ID | enable ID | disable ID\n"
             "                         order [ID ...] (replace enabled list, highest first) | resolve /cd/PATH");
        return strcmp(cmd, "--help") && strcmp(cmd, "-h") ? 2 : 0;
    }
    if (rc) fprintf(stderr, "mods: %s\n", err);
    return rc ? 1 : 0;
}
