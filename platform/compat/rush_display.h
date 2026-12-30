#ifndef SRPC_DISPLAY_H
#define SRPC_DISPLAY_H

/* Only the presentation layer uses these values. A DS window is 256 x 192,
 * with the original 640 x 480 logical UI canvas centred on top of it. */
enum { SR_CLASSIC, SR_AUTO, SR_16_9, SR_16_10, SR_21_9 };
enum { SR_ADAPTIVE, SR_DS, SR_CENTER };
typedef struct {
    int wide, camera, zoom, boss_zoom;
} RushDisplay;
extern RushDisplay srpc_display;
extern int srpc_boss_view;

static inline float srpc_aspect(int preset, int w, int h) {
    const float lo = 4.0f / 3, hi = 21.0f / 9;
    if (preset == SR_16_9) return 16.0f / 9;
    if (preset == SR_16_10) return 16.0f / 10;
    if (preset == SR_21_9) return hi;
    if (preset != SR_AUTO || w <= 0 || h <= 0) return lo;
    float aspect = (float)w / h;
    return aspect < lo ? lo : aspect > hi ? hi : aspect;
}

/* Read the actual drawable (also after resizing or Android resume). */
float srpc_stage_aspect(void);
int srpc_is_portrait(void);

typedef struct { float x, y, zoom, width, height; } RushView;
static inline float srpc_limit(float a, float lo, float hi) {
    return a < lo ? lo : a > hi ? hi : a;
}

/* Fit the regular camera first, then extend sideways. In a locked room
 * prefer narrower framing to cropping the player's vertical play area.
 * Reopen gradually after clearing the boundary. Never ease past a wall. */
static inline RushView srpc_frame_view(RushView old, int reset, float target, float aspect,
                                       float cx, float cy, float left, float top, float right, float bottom) {
    RushView v;
    float cap = (right - left) / 256.0f;
    if ((bottom - top) / 192.0f < cap) cap = (bottom - top) / 192.0f;
    if (cap < 1) cap = 1;
    v.zoom = target < cap ? target : cap;
    if (!reset) v.zoom = srpc_limit(v.zoom, old.zoom - 0.01f, old.zoom + 0.01f);
    if (v.zoom > cap) v.zoom = cap;
    float height = 192.0f * v.zoom;
    float width = srpc_limit(480.0f * aspect, 640.0f, 1120.0f);
    v.width = srpc_limit((right - left) * 480.0f / height, 640.0f, width);
    if (!reset && v.width > old.width + 8.0f) v.width = old.width + 8.0f;
    v.height = 480.0f;
    float world_w = v.width * (v.zoom / 2.5f);
    v.x = srpc_limit(cx - world_w * 0.5f, left, right - world_w);
    v.y = srpc_limit(cy - height * 0.5f, top, bottom - height);
    return v;
}

/* Continuous seamless portrait view: joins the two vertical DS play areas
 * into one uninterrupted 2:3 (640 x 960 logical, 256 x 384 world at 1.0x)
 * window with zero physical gap, narrowing vertically in low-ceiling rooms. */
static inline RushView srpc_frame_view_portrait(RushView old, int reset, float target,
                                                float cx, float cy, float left, float top, float right, float bottom) {
    RushView v;
    float cap = (right - left) / 256.0f;
    if ((bottom - top) / 192.0f < cap) cap = (bottom - top) / 192.0f;
    if (cap < 1) cap = 1;
    v.zoom = target < cap ? target : cap;
    if (!reset) v.zoom = srpc_limit(v.zoom, old.zoom - 0.01f, old.zoom + 0.01f);
    if (v.zoom > cap) v.zoom = cap;
    v.width = 640.0f;
    float world_w = 256.0f * v.zoom;
    float avail_h = (bottom - top) * (2.5f / v.zoom);
    v.height = srpc_limit(avail_h, 480.0f, 960.0f);
    if (!reset && old.height >= 480.0f && v.height > old.height + 8.0f) v.height = old.height + 8.0f;
    float world_h = v.height * (v.zoom / 2.5f);
    v.x = srpc_limit(cx - world_w * 0.5f, left, right - world_w);
    v.y = srpc_limit(cy - world_h * 0.5f, top, bottom - world_h);
    return v;
}
#endif
