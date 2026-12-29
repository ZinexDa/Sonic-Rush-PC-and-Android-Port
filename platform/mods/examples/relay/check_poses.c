/* Regression test for trusted local importer output and the generated Relay rig.
 * Run with the original disc/player and the extracted mod's disc/player. */
#include "model.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The host model library also references the game's viewport globals. */
float g_view_x, g_view_y, g_view_w = 640, g_view_h = 480, g_view_scale = 2.5f;

static const char *resource, *clip;
static int frame;

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s %.16s frame %d: %s\n", resource, clip, frame, #expr); \
    exit(EXIT_FAILURE); \
} } while (0)

static void *read_file(const char *dir, size_t *size) {
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/%s", dir, resource);
    CHECK(n > 0 && (size_t)n < sizeof(path));
    FILE *fp = fopen(path, "rb");
    if (!fp) perror(path);
    CHECK(fp && !fseek(fp, 0, SEEK_END));
    long bytes = ftell(fp);
    CHECK(bytes > 0 && !fseek(fp, 0, SEEK_SET));
    *size = (size_t)bytes;
    void *data = malloc(*size);
    CHECK(data && fread(data, 1, *size, fp) == *size);
    CHECK(!fclose(fp));
    return data;
}

static void load_model(dcm_model_t *model, const char *dir, int joints) {
    size_t bytes;
    const dcm_header_t *h = read_file(dir, &bytes);
    CHECK(bytes >= DCM_HEADER_SIZE_V1 && h->file_size == bytes);
    CHECK(h->num_joints == joints && h->num_draws && h->num_strips && h->num_vertices >= 3);
    CHECK(h->ofs_vertices + sizeof(dcm_vertex_t) * h->num_vertices <= bytes);
    CHECK(h->ofs_joints + sizeof(dcm_joint_t) * h->num_joints <= bytes);
    CHECK(h->ofs_order + sizeof(uint16_t) * h->num_joints <= bytes);
    CHECK(h->ofs_palette + sizeof(dcm_palette_t) * h->num_palette <= bytes);
    CHECK(dcm_model_load(model, h, bytes, 0) == 0);
    for (uint32_t i = 0; i < h->num_vertices; i++)
        CHECK(model->vertices[i].palette < h->num_palette);
    int seen[DCM_MAX_JOINTS] = {0};
    for (int i = 0; i < joints; i++) {
        int j = model->order[i];
        CHECK(j < joints && !seen[j]);
        int parent = model->joints[j].parent;
        CHECK(parent == -1 || (parent >= 0 && parent < joints && seen[parent]));
        seen[j] = 1;
    }
    for (int i = 0; i < h->num_palette; i++) {
        const dcm_palette_t *p = &model->palette[i];
        CHECK((p->kind == DCM_PAL_JOINT && p->joint < joints) ||
              ((p->kind == DCM_PAL_BB || p->kind == DCM_PAL_BBY) && p->joint < i) ||
              p->kind == DCM_PAL_IDENTITY);
    }
}

static int check_rig(const dca_set_t *set, const char *base, const char *mod, int joints) {
    dcm_model_t original, replacement;
    dcm_local_t local[DCM_MAX_JOINTS];
    dcm_mtx_t ref[DCM_MAX_JOINTS], world[DCM_MAX_JOINTS], palette[DCM_MAX_PALETTE];
    int clips = 0, frames = 0;
    clip = "bind";
    frame = 0;
    load_model(&original, base, joints);
    load_model(&replacement, mod, joints);
    for (int j = 0; j < joints; j++)
        CHECK(original.joints[j].parent == replacement.joints[j].parent);
    uint32_t vertices = replacement.hdr->num_vertices;
    float *first = malloc(vertices * 3 * sizeof(float));
    CHECK(first);
    /* The runtime samples bind locals when the animation index is negative. */
    for (int a = -1; a < set->hdr->num_anims; a++) {
        if (a >= 0 && set->anims[a].num_joints != joints) continue;
        clip = a < 0 ? "bind" : set->anims[a].name;
        int count = a < 0 ? 1 : set->anims[a].num_frames;
        int moved = 0;
        CHECK(count > 0);
        for (frame = 0; frame < count; frame++) {
            dca_sample(set, a, frame, &original, local);
            dcm_world(&original, local, ref);
            dca_sample(set, a, frame, &replacement, local);
            dcm_world(&replacement, local, world);
            /* The custom bind pose may differ in proportions. Every animated
             * joint must still follow the original world-space transform. */
            for (int j = 0; j < joints; j++)
                for (int r = 0; r < 4; r++)
                    for (int c = 0; c < 3; c++) {
                        float value = world[j].m[r][c];
                        CHECK(isfinite(value));
                        if (a >= 0) CHECK(fabsf(value - ref[j].m[r][c]) <= 0.00001f);
                    }

            dcm_pose(&replacement, local, palette);
            for (uint32_t i = 0; i < vertices; i++) {
                const dcm_vertex_t *v = &replacement.vertices[i];
                const dcm_mtx_t *p = &palette[v->palette];
                for (int c = 0; c < 3; c++) {
                    float d = v->x * p->m[0][c] + v->y * p->m[1][c] + v->z * p->m[2][c] + p->m[3][c];
                    CHECK(isfinite(d));
                    if (!frame) first[3*i+c] = d;
                    else if (fabsf(d - first[3*i+c]) > 0.0001f) moved = 1;
                }
            }
        }
        if (a >= 0) {
            CHECK(moved);
            clips++;
            frames += count;
        }
    }
    CHECK(clips > 0);
    printf("%s: %d joints, %u vertices, bind + %d clips (%d frames), motion in every clip\n",
           resource, joints, vertices, clips, frames);
    free(first);
    const uint8_t *data = original.base, *mesh = replacement.base;
    dcm_model_free(&original);
    dcm_model_free(&replacement);
    free((void *)data);
    free((void *)mesh);
    return clips;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: check_poses ORIGINAL_PLAYER_DIR MOD_PLAYER_DIR\n");
        return EXIT_FAILURE;
    }
    size_t bytes;
    dca_set_t set;
    resource = "son.dca";
    clip = "load";
    void *data = read_file(argv[1], &bytes);
    CHECK(dca_set_load(&set, data, bytes) == 0 && set.hdr->kind == DCA_KIND_JOINT);
    resource = "son.dcm";
    int total = check_rig(&set, argv[1], argv[2], 36);
    resource = "son_ball.dcm";
    total += check_rig(&set, argv[1], argv[2], 21);
    printf("PASS %d compatible clips, %d other clips skipped\n", total, set.hdr->num_anims - total);
    free(data);
    return EXIT_SUCCESS;
}
