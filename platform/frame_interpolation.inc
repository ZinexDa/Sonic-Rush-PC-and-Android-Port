/* Included by render_gl.c after draw_now(). Cache just the geometry. Texture
 * references in old frames are identities only and are never dereferenced.
 * The final pass is replayed before scene_finish frees the current textures. */
typedef struct {
    GlDrawState state;
    size_t first, count;
    pvr_list_t list;
} FrameBatch;

typedef struct {
    FrameBatch *batches;
    GlVert *vertices;
    size_t used, capacity, count, slots;
} Geometry;

static Geometry previous, current;
static GlVert *mid;
static size_t mid_size;
static int interpolate, previous_pair;
static unsigned moved, fast_ticks;

static void replay_endpoint(void) {
    for (size_t i = 0; i < current.count; ++i) {
        FrameBatch *b = &current.batches[i];
        draw_now(b->list, &b->state, current.vertices + b->first, b->count);
    }
}

/* A change of UVs usually means a different sprite or an animation cut.
 * Keep the new pose in that case. Reject large jumps and inverted triangles
 * so a camera cut or a newly visible tile cannot stretch across the stage. */
static int compatible(const GlVert *v, const GlVert *old) {
    for (int k = 0; k < 3; ++k) {
        if (v[k].u != old[k].u || v[k].v != old[k].v ||
            fabsf(v[k].x - old[k].x) > 64 || fabsf(v[k].y - old[k].y) > 64 ||
            fabsf(v[k].z - old[k].z) > 0.1f * fabsf(v[k].z)) return 0;
    }
    float a = (v[1].x-v[0].x)*(v[2].y-v[0].y) - (v[2].x-v[0].x)*(v[1].y-v[0].y);
    float b = (old[1].x-old[0].x)*(old[2].y-old[0].y) - (old[2].x-old[0].x)*(old[1].y-old[0].y);
    return a*b >= 0;
}

static const FrameBatch *find_old(pvr_list_t list, const GlDrawState *state, size_t index) {
    /* Newly visible objects can shift nearby batches. */
    for (int d = 0; d <= 16; ++d) {
        size_t i = (d & 1) ? index + (d+1)/2 : index - d/2;
        if (i >= previous.count) continue;
        const FrameBatch *b = &previous.batches[i];
        if (b->list == list && state_equal(state, &b->state)) return b;
    }
    return NULL;
}

static void gl_draw_verts(pvr_list_t list, const GlDrawState *state, const GlVert *verts, size_t n) {
    if (!interpolate || !n) { draw_now(list, state, verts, n); return; }
    size_t end = current.used + n;
    if (end > 262144 || current.count >= 16384) goto fallback;
    if (end > current.capacity) {
        size_t cap = end + 4096;
        GlVert *v = realloc(current.vertices, cap * sizeof(*v));
        if (!v) goto fallback;
        current.vertices = v;
        current.capacity = cap;
    }
    if (current.count == current.slots) {
        size_t slots = current.slots + 256;
        FrameBatch *b = realloc(current.batches, slots * sizeof(*b));
        if (!b) goto fallback;
        current.batches = b;
        current.slots = slots;
    }
    if (n > mid_size) {
        GlVert *v = realloc(mid, n * sizeof(*v));
        if (!v) goto fallback;
        mid = v;
        mid_size = n;
    }
    const FrameBatch *old = find_old(list, state, current.count);
    current.batches[current.count++] = (FrameBatch){*state, current.used, n, list};
    memcpy(current.vertices + current.used, verts, n * sizeof(*verts));
    current.used = end;
    if (!old) { draw_now(list, state, verts, n); return; }
    const GlVert *prior = previous.vertices + old->first;
    memcpy(mid, verts, n * sizeof(*verts));
    int offset = 0;
    for (int i = 0; i + 2 < (int)n; i += 3) {
        /* Try the previous offset first. Restrict the search on a mismatch
         * to neighbouring triangles in this material and this DS screen. */
        for (int j = 0; j <= 16; ++j) {
            int q = i + offset + 3 * ((j & 1) ? (j+1)/2 : -j/2);
            if (q < 0 || q+2 >= (int)old->count || !compatible(verts+i, prior+q)) continue;
            offset = q-i;
            for (int k = 0; k < 3; ++k) {
                GlVert *v = mid + i + k;
                const GlVert *a = prior + q + k;
                if (v->x != a->x || v->y != a->y) ++moved;
                v->x = (v->x + a->x) * 0.5f;
                v->y = (v->y + a->y) * 0.5f;
            }
            break;
        }
    }
    draw_now(list, state, mid, n);
    return;
fallback:
    /* Finish this frame with the original geometry on allocation failure. */
    interpolate = 0;
    clear_target();
    replay_endpoint();
    draw_now(list, state, verts, n);
}

static void finish_interpolation(void) {
    if (!interpolate) { previous.count = 0; return; }
    platform_midpoint();
    clear_target();
    replay_endpoint();
    Geometry old = previous;
    previous = current;
    current = old;
    if (++fast_ticks == 300) {
        diagnostics_write("120 FPS: 300 midpoint passes, %u moving vertices", moved);
        fast_ticks = moved = 0;
    }
    interpolate = 0;
}
