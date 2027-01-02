#ifndef DCP_MOD_H
#define DCP_MOD_H

#include "dcp_types.h"

struct DcPlayer;

enum {
    DCP_MOD_TRIGGER_ANY = 0,    /* Select OR L+R */
    DCP_MOD_TRIGGER_SELECT = 1, /* Select only */
    DCP_MOD_TRIGGER_LR = 2      /* L+R chord only */
};

typedef struct {
    int active;
    int super_enabled;
    int super_require_clear;
    int super_ring_cost;
    int super_ring_drain;
    int super_speed_mult;
    int super_jump_mult;
    int super_allow_bosses;
    int super_invincible;
    int super_trigger;
    int air_boost;
    int homing_rush;
    int stomp;
    int special_stage_retry;
    int phys_top_mult;
    int phys_accel_mult;
    int phys_jump_mult;
} DcpModConfig;

typedef struct {
    int super_active;      /* 1 while Super Sonic / Burning Blaze is active */
    int super_drain_timer; /* counts down to 0, then drains 1 ring */
    int game_cleared;      /* synced from gSaveData.unk8 & 0x1000 */
    int air_boost_used;    /* 1 after using Air Boost in current airtime */
    int stomping;          /* 1 during active Stomp downward slam */
} DcpModState;

extern DcpModConfig g_dcp_mod;
extern DcpModState g_dcp_mod_state;

void dcp_mod_reset_state(void);
int dcp_mod_is_super(const struct DcPlayer *p);

#endif
