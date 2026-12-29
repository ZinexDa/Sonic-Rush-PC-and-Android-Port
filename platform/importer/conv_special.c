/* Pure-C Sonic Rush special-stage data, BGs, scripts, sprites, and padart converter.
 * Exact port of dreamcast/game/special/tools/{spdata.py, padart.py} (2D/tables/scripts/sprites). */
#include "ds_prim.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * 1. EUR ASCP ov001 SpecialStage* function table (spdata.bin "funcs" blob)
 * ============================================================================ */
typedef struct { uint32_t addr; const char *name; } SpFuncSym;
static const SpFuncSym kSpFuncs[] = {
    {0x02306A20u, "SpecialStage_ActObjReleaseSlots"},
    {0x02306AA8u, "SpecialStage_ActObjSpawnGimmick"},
    {0x02306B18u, "SpecialStage_ActObjFollowParent"},
    {0x02306B90u, "SpecialStage_ActObjBounceMove"},
    {0x02306D04u, "SpecialStage_ActObjDestroyWhenDone"},
    {0x02306DB0u, "SpecialStageActObj_CreateByType"},
    {0x023070B0u, "SpecialStage_DrawObjects"},
    {0x023070D0u, "SpecialStage_UpdateObjects"},
    {0x023070F0u, "SpecialStageActObj_Destroy"},
    {0x023070FCu, "SpecialStageActObj_SpawnAt"},
    {0x02307148u, "SpecialStageGimmick_SpawnActObjAt"},
    {0x023071FCu, "SpecialStage_ReleaseActArchive"},
    {0x02307398u, "SpecialStage_LoadActArchive"},
    {0x02307760u, "SpecialStageActArchive_GetUncompressedSize"},
    {0x0230776Cu, "SpecialStageActArchive_GetCompressionType"},
    {0x02307778u, "SpecialStageHud_CalcCirclePos"},
    {0x02307890u, "SpecialStageHud_UpdateEmeraldCircle"},
    {0x02307990u, "SpecialStageHud_SpawnSparkle"},
    {0x02307AD0u, "SpecialStageHud_ToggleSubBg1Task"},
    {0x02307B44u, "SpecialStageHud_DrawEmeralds"},
    {0x02307D30u, "SpecialStageHud_UpdateClear"},
    {0x0230808Cu, "SpecialStageHud_InitGoalSequence"},
    {0x023081D8u, "SpecialStageHud_DrawPopDigits"},
    {0x0230832Cu, "SpecialStageHud_SetDigitAnims"},
    {0x02308430u, "SpecialStageHud_DrawRingCounterScaled"},
    {0x023085F4u, "SpecialStageHud_UpdateRingCounterThunk"},
    {0x02308600u, "SpecialStageHud_DrawDigits"},
    {0x02308630u, "SpecialStageHud_UpdateQuotaCounter"},
    {0x02308720u, "SpecialStageHud_DrawRingCounter"},
    {0x02308790u, "SpecialStageHud_UpdateRingCounter"},
    {0x02308884u, "SpecialStageHud_Unk_ov001_02308884"},
    {0x02308B74u, "SpecialStageHud_Unk_ov001_02308b74"},
    {0x02308CCCu, "SpecialStageHud_AnimateSprites"},
    {0x02308D40u, "SpecialStageHud_Unk_ov001_02308d40"},
    {0x02308D64u, "SpecialStageHud_UpdateFail"},
    {0x02308E44u, "SpecialStageHud_Unk_ov001_02308e44"},
    {0x02308E90u, "SpecialStageHud_UpdateGoal"},
    {0x02308FC8u, "SpecialStageHud_Unk_ov001_02308fc8"},
    {0x0230903Cu, "SpecialStageHud_UpdateCheckpoint"},
    {0x023091A0u, "SpecialStageHud_Unk_ov001_023091a0"},
    {0x02309228u, "SpecialStageHud_Unk_ov001_02309228"},
    {0x0230956Cu, "SpecialStageHud_FlushPaletteNow"},
    {0x023095E0u, "SpecialStageHud_Unk_ov001_023095e0"},
    {0x02309894u, "SpecialStage_Unk_ov001_02309894"},
    {0x023098B4u, "SpecialStageHud_EndTrickRating"},
    {0x023098CCu, "SpecialStageHud_ShowTrickRating"},
    {0x02309994u, "SpecialStageGimmick_Unk_ov001_02309994"},
    {0x023099C4u, "SpecialStageGimmick_Unk_ov001_023099c4"},
    {0x023099ECu, "SpecialStage_Unk_ov001_023099ec"},
    {0x02309C14u, "SpecialStageHud_Draw"},
    {0x02309E3Cu, "SpecialStageHud_Update"},
    {0x0230A438u, "SpecialStageHud_Destroy"},
    {0x0230A58Cu, "SpecialStageHud_Create"},
    {0x0230ABE4u, "SpecialStage_TestCollision"},
    {0x0230ADCCu, "SpecialStage_IsPointInCircle"},
    {0x0230AE34u, "SpecialStageGimmick_TestTouchCircle"},
    {0x0230AE4Cu, "SpecialStage_CheckGimmickCollisions"},
    {0x0230B094u, "SpecialStage_ShutdownDummy"},
    {0x0230B098u, "SpecialStage_InitDummy"},
    {0x0230B09Cu, "SpecialStage_FreeHudBlock"},
    {0x0230B11Cu, "SpecialStage_RelocateSsdHeader"},
    {0x0230B154u, "SpecialStage_LoadHudFile"},
    {0x0230B164u, "SpecialStage_StartPlay"},
    {0x0230B260u, "SpecialStage_DrawFadeQuad"},
    {0x0230B504u, "SpecialStageIntroBg_Destructor"},
    {0x0230B554u, "SpecialStageIntroBg_Main"},
    {0x0230B594u, "SpecialStage_State_IntroDraw"},
    {0x0230B658u, "SpecialStage_State_IntroUpdate"},
    {0x0230B848u, "SpecialStage_CreateIntroTasks"},
    {0x0230BA9Cu, "SpecialStage_State_PlayDraw"},
    {0x0230BBD8u, "SpecialStage_State_PlayUpdate"},
    {0x0230BC70u, "SpecialStage_State_Exit"},
    {0x0230BCA8u, "SpecialStage_RelocateCurrentSsdHeader"},
    {0x0230BCC4u, "SpecialStage_ReleaseHudAssets"},
    {0x0230BE84u, "SpecialStage_LoadHudAssets"},
    {0x0230C090u, "SpecialStage_GetGimmickManager"},
    {0x0230C0A4u, "SpecialStage_GetPlayer"},
    {0x0230C0B8u, "SpecialStage_GetEmeraldFlags"},
    {0x0230C0CCu, "SpecialStage_GetStageIndex"},
    {0x0230C0E0u, "SpecialStage_RequestExit"},
    {0x0230C104u, "SpecialStage_Shutdown"},
    {0x0230C364u, "SpecialStage_Init"},
    {0x0230C9F4u, "SpecialStage_Start"},
    {0x0230CA1Cu, "SpecialStageMap_Curve4DrawOffset"},
    {0x0230CA74u, "SpecialStageMap_Curve3DrawOffset"},
    {0x0230CAC8u, "SpecialStageMap_Curve2DrawOffset"},
    {0x0230CB1Cu, "SpecialStageMap_Curve1DrawOffset"},
    {0x0230CB74u, "SpecialStageMap_StraightDrawOffset"},
    {0x0230CBA0u, "SpecialStageMap_Curve4Advance"},
    {0x0230CBF8u, "SpecialStageMap_Curve3Advance"},
    {0x0230CC54u, "SpecialStageMap_Curve2Advance"},
    {0x0230CCB0u, "SpecialStageMap_Curve1Advance"},
    {0x0230CD08u, "SpecialStageMap_StraightAdvance"},
    {0x0230CD38u, "SpecialStageMap_Curve4PivotOffset"},
    {0x0230CD64u, "SpecialStageMap_Curve3PivotOffset"},
    {0x0230CD8Cu, "SpecialStageMap_Curve2PivotOffset"},
    {0x0230CDB4u, "SpecialStageMap_Curve1PivotOffset"},
    {0x0230CDE0u, "SpecialStageMap_StraightPivotOffset"},
    {0x0230CDE4u, "SpecialStageMap_DrawSegmentType4"},
    {0x0230CE38u, "SpecialStageMap_DrawSegmentType3"},
    {0x0230CE84u, "SpecialStageMap_DrawSegmentType2"},
    {0x0230CED0u, "SpecialStageMap_DrawSegmentType1"},
    {0x0230CF1Cu, "SpecialStageMap_DrawSegmentType6"},
    {0x0230CF70u, "SpecialStageMap_DrawSegmentType5"},
    {0x0230CFC4u, "SpecialStageMap_DrawSegmentType0"},
    {0x0230D010u, "SpecialStageMap_ScrollCurve4"},
    {0x0230D048u, "SpecialStageMap_ScrollCurve3"},
    {0x0230D084u, "SpecialStageMap_ScrollCurve2"},
    {0x0230D0B8u, "SpecialStageMap_ScrollCurve1"},
    {0x0230D0F8u, "SpecialStageMap_ScrollStraight"},
    {0x0230D134u, "SpecialStageMap_GetCurveLength"},
    {0x0230D148u, "SpecialStageMap_GetStraightLength"},
    {0x0230D150u, "SpecialStageMap_IsSegmentListEmpty"},
    {0x0230D17Cu, "SpecialStageMap_FreeSegment"},
    {0x0230D1E4u, "SpecialStageMap_AllocSegment"},
    {0x0230D28Cu, "SpecialStageGimmick_CalcPipeMatrix"},
    {0x0230D528u, "SpecialStage_RotateMtxXAroundPivot"},
    {0x0230D5BCu, "SpecialStage_RotateMtxYAroundPivot"},
    {0x0230D650u, "SpecialStage_ArcLengthToAngle"},
    {0x0230D6B8u, "SpecialStageMap_GetScrollDistance"},
    {0x0230D6CCu, "SpecialStageMap_GetCurrentSegment"},
    {0x0230D6E0u, "SpecialStageMap_GetScrollSpeed"},
    {0x0230D6F4u, "SpecialStageMap_SetScrollSpeed"},
    {0x0230D708u, "SpecialStageMap_Draw"},
    {0x0230D964u, "SpecialStageMap_Update"},
    {0x0230DB44u, "SpecialStageMap_AddSegment"},
    {0x0230DB5Cu, "SpecialStage_ReleaseMapModels"},
    {0x0230DE20u, "SpecialStage_LoadMapModels"},
    {0x0230E3C8u, "SpecialStage_Unk_ov001_0230e3c8"},
    {0x0230E554u, "SpecialStageGimmick_SwayX"},
    {0x0230E5C0u, "SpecialStageGimmick_SwayRotation"},
    {0x0230E634u, "SpecialStageGimmick_Unk_ov001_0230e634"},
    {0x0230E6C0u, "SpecialStageGimmick_Unk_ov001_0230e6c0"},
    {0x0230E710u, "SpecialStageGimmick_Unk_ov001_0230e710"},
    {0x0230E78Cu, "SpecialStageGimmick_Unk_ov001_0230e78c"},
    {0x0230E8FCu, "SpecialStageGimmick_Unk_ov001_0230e8fc"},
    {0x0230E94Cu, "SpecialStageGimmick_Unk_ov001_0230e94c"},
    {0x0230EA24u, "SpecialStageGimmick_OnDestroyGiveRings"},
    {0x0230EA6Cu, "SpecialStage_Unk_ov001_0230ea6c"},
    {0x0230ED48u, "SpecialStageGimmick_Unk_ov001_0230ed48"},
    {0x0230EE44u, "SpecialStageGimmick_Unk_ov001_0230ee44"},
    {0x0230EF64u, "SpecialStageGimmick_Unk_ov001_0230ef64"},
    {0x0230EF9Cu, "SpecialStageGimmick_Unk_ov001_0230ef9c"},
    {0x0230EFD4u, "SpecialStageTrickReward_Update"},
    {0x0230F0F4u, "SpecialStageGimmick_Unk_ov001_0230f0f4"},
    {0x0230F1DCu, "SpecialStageGimmick_OnAttacked"},
    {0x0230F284u, "SpecialStage_Unk_ov001_0230f284"},
    {0x0230F438u, "SpecialStageGimmick_Draw"},
    {0x0230F448u, "SpecialStageGimmick_Update"},
    {0x0230F4BCu, "SpecialStageGimmick_Destroy"},
    {0x0230F4C8u, "SpecialStageGimmick_SpawnTrickReward"},
    {0x0230F550u, "SpecialStageGimmick_Spawn"},
    {0x0230F77Cu, "SpecialStageGimmick_DestroyManager"},
    {0x0230F804u, "SpecialStageGimmick_CreateManager"},
    {0x0230F8B4u, "SpecialStage_ReleaseGimmickModels"},
    {0x0230FAE0u, "SpecialStage_LoadGimmickModels"},
    {0x0230FFD4u, "SpecialStageObjList_Free"},
    {0x02310054u, "SpecialStageObjList_IsCulled"},
    {0x02310144u, "SpecialStageGimmick_Unk_ov001_02310144"},
    {0x02310174u, "SpecialStageGimmick_FindTouched"},
    {0x02310248u, "SpecialStageObj_IsInReach"},
    {0x023102C4u, "SpecialStagePlayer_IsAngleWithin90"},
    {0x023102ECu, "SpecialStageObj_MarkDestroyed"},
    {0x023102FCu, "SpecialStageObjList_Alloc"},
    {0x0231039Cu, "SpecialStageObjList_Draw"},
    {0x0231066Cu, "SpecialStage_UpdateObject"},
    {0x02310AF4u, "SpecialStageObjList_Update"},
    {0x02310BF4u, "SpecialStageObjList_Destroy"},
    {0x02310D5Cu, "SpecialStageObjList_Create"},
    {0x02310F54u, "SpecialStagePlayer_SlowDownMap"},
    {0x02310F80u, "SpecialStagePlayer_State_Stopped"},
    {0x02310F84u, "SpecialStagePlayer_State_Brake"},
    {0x02310FB4u, "SpecialStagePlayer_State_GoalSlowDown"},
    {0x02310FE8u, "SpecialStagePlayer_State_CelebrateSpin"},
    {0x02311064u, "SpecialStagePlayer_State_Celebrate"},
    {0x02311098u, "SpecialStagePlayer_GetSpeedAnimRate"},
    {0x023110BCu, "SpecialStagePlayer_State_Fail3"},
    {0x02311130u, "SpecialStagePlayer_State_Fail2"},
    {0x0231120Cu, "SpecialStagePlayer_State_Fail"},
    {0x023112E8u, "SpecialStagePlayer_State_TrickChain"},
    {0x02311380u, "SpecialStagePlayer_State_TrickEnd"},
    {0x023113F8u, "SpecialStagePlayer_State_Trick"},
    {0x023115A4u, "SpecialStagePlayer_State_TrickInput"},
    {0x02311700u, "SpecialStagePlayer_State_TrickJump"},
    {0x0231184Cu, "SpecialStagePlayer_State_AttackRebound"},
    {0x023118D4u, "SpecialStagePlayer_State_TargetAttack"},
    {0x02311968u, "SpecialStagePlayer_State_HurtRecover"},
    {0x023119ACu, "SpecialStagePlayer_State_Hurt"},
    {0x02311A80u, "SpecialStagePlayer_State_Land"},
    {0x02311ABCu, "SpecialStagePlayer_State_WaitLand"},
    {0x02311AFCu, "SpecialStagePlayer_State_AttackFall"},
    {0x02311B28u, "SpecialStagePlayer_State_EdgeLand"},
    {0x02311B38u, "SpecialStagePlayer_State_EdgeJump"},
    {0x02311B74u, "SpecialStagePlayer_UpdateTurn"},
    {0x02311BCCu, "SpecialStagePlayer_State_Run"},
    {0x02311D94u, "SpecialStagePlayer_State_Start1"},
    {0x02311DFCu, "SpecialStagePlayer_State_Start0"},
    {0x02311E64u, "SpecialStagePlayer_RHandMtxCallback"},
    {0x02311EC8u, "SpecialStagePlayer_ClampTilt"},
    {0x02311EFCu, "SpecialStagePlayer_DrawModels"},
    {0x023120C8u, "SpecialStagePlayer_EndDash"},
    {0x023120ECu, "SpecialStagePlayer_StartDash"},
    {0x02312138u, "SpecialStagePlayer_IsGrounded"},
    {0x023121F0u, "SpecialStagePlayer_IsWithinTouchRadius"},
    {0x02312250u, "SpecialStagePlayer_Unk_ov001_02312250"},
    {0x02312258u, "SpecialStagePlayer_CheckTouchTarget"},
    {0x023122D8u, "SpecialStagePlayer_ChangeState"},
    {0x0231293Cu, "SpecialStage_TouchToPipeAngle"},
    {0x02312A0Cu, "SpecialStagePlayer_Action_StartTrick"},
    {0x02312A5Cu, "SpecialStage_PipeAngleToX"},
    {0x02312AACu, "SpecialStagePlayer_UpdateAngleFromX"},
    {0x02312AC8u, "SpecialStage_PipeXToAngle"},
    {0x02312B30u, "SpecialStagePlayer_UpdateTouchSteer"},
    {0x02312BCCu, "SpecialStagePlayer_TurnTowards"},
    {0x02312C18u, "SpecialStagePlayer_MoveToTarget"},
    {0x02312D7Cu, "SpecialStagePlayer_SetRHandCallback"},
    {0x02312DC8u, "SpecialStageGimmick_Unk_ov001_02312dc8"},
    {0x02312DD0u, "SpecialStage_Unk_ov001_02312dd0"},
    {0x02312DD8u, "SpecialStageHud_Unk_ov001_02312dd8"},
    {0x02312DE0u, "SpecialStagePlayer_Action_Fail"},
    {0x02312E04u, "SpecialStagePlayer_Action_Celebrate"},
    {0x02312E74u, "SpecialStagePlayer_Action_Start"},
    {0x02312E84u, "SpecialStagePlayer_OnHurt"},
    {0x02312F24u, "SpecialStagePlayer_OnTouchGimmick"},
    {0x0231314Cu, "SpecialStagePlayer_OnAttackHit"},
    {0x0231316Cu, "SpecialStagePlayer_Draw"},
    {0x0231323Cu, "SpecialStagePlayer_Update"},
    {0x02313900u, "SpecialStagePlayer_Destroy"},
    {0x0231398Cu, "SpecialStagePlayer_Create"},
    {0x02313B58u, "SpecialStage_ReleasePlayerArchive"},
    {0x02313CB4u, "SpecialStage_LoadPlayerArchive"},
    {0x02314014u, "SpecialStagePlayerArchive_GetUncompressedSize"},
    {0x02314020u, "SpecialStagePlayerArchive_GetCompressionType"},
    {0x0231402Cu, "SpecialStage_DisableTexture"},
    {0x02314058u, "SpecialStage_SetPolygonAlpha"},
    {0x02314088u, "SpecialStageData_RunCommand"},
    {0x0231414Cu, "SpecialStage_FreeStageDataBlock"},
    {0x023141CCu, "SpecialStage_RelocateSstHeader"},
    {0x02314204u, "SpecialStage_LoadStageDataFile"},
    {0x02314214u, "SpecialStageHud_Unk_ov001_02314214"},
    {0x02314368u, "SpecialStageHud_Unk_ov001_02314368"},
    {0x02314380u, "SpecialStage_GetRingQuota"},
    {0x02314398u, "SpecialStageData_AddStep"},
    {0x023143C4u, "SpecialStageData_Update"},
    {0x0231444Cu, "SpecialStage_ReleaseStageData"},
    {0x02314508u, "SpecialStage_LoadStageData"},
    {0x023145D8u, "SpecialStageTrick_Reset"},
    {0x02314614u, "SpecialStageTrick_GetRating"},
    {0x02314664u, "SpecialStageTrick_GetSequence"},
    {0x02314694u, "SpecialStagePlayer_Unk_ov001_02314694"},
    {0x023146B4u, "SpecialStageTrick_CheckTouch"},
    {0x023147C0u, "SpecialStageTrick_SetSequences"},
    {0x023147D8u, "SpecialStage_PlayUpdateDummy"},
    {0x023147DCu, "SpecialStageTrick_Shutdown"},
    {0x02314874u, "SpecialStageTrick_Init"},
    {0x02314914u, "SpecialStageCamera_Orbit"},
    {0x02314A48u, "SpecialStageCamera_SetPerspective"},
    {0x02314A98u, "SpecialStageCamera_SetTarget"},
    {0x02314AE0u, "SpecialStageCamera_SetPosition"},
    {0x02314B28u, "SpecialStageCamera_LoadProjection"},
    {0x02314BE8u, "SpecialStageCamera_LoadLookAt"},
    {0x02314C64u, "SpecialStageCamera_Unregister"},
    {0x02314C84u, "SpecialStageCamera_Register"},
    {0x02314DE8u, "SpecialStageCamera_FreeList"},
    {0x02314E7Cu, "SpecialStageCamera_CreateList"},
    {0x02314F70u, "SpecialStageCamera_UpdateOrbitAngles"},
    {0x02315020u, "SpecialStageCamera_SetupMode"},
    {0x023156A8u, "SpecialStageCamera_PopOrtho"},
    {0x02315714u, "SpecialStageCamera_PushOrtho"},
    {0x023157D8u, "SpecialStageCamera_Apply"},
    {0x02315900u, "SpecialStageCamera_GetVectors"},
    {0x0231599Cu, "SpecialStageCamera_SetMode"},
    {0x023159B4u, "SpecialStageCamera_Update"},
    {0x02315DC0u, "SpecialStageCamera_Shutdown"},
    {0x02315DE8u, "SpecialStageCamera_Init"},
};

/* ============================================================================
 * 2. padart.py exact pure-C port
 * ============================================================================ */
typedef struct { uint8_t r, g, b, a; } Rgba;

static inline Rgba argb_to_rgba(uint16_t v) {
    Rgba c;
    c.r = (uint8_t)(((v >> 10) & 31u) * 255u / 31u);
    c.g = (uint8_t)(((v >> 5) & 31u) * 255u / 31u);
    c.b = (uint8_t)((v & 31u) * 255u / 31u);
    c.a = (v & 0x8000u) ? 255u : 0u;
    return c;
}

static inline uint16_t rgba_to_argb(Rgba c) {
    if (c.a < 128u) return 0u;
    return (uint16_t)(0x8000u |
        ((((uint32_t)c.r * 31u + 127u) / 255u) << 10) |
        ((((uint32_t)c.g * 31u + 127u) / 255u) << 5) |
        (((uint32_t)c.b * 31u + 127u) / 255u));
}

static int py_round(double x) {
    /* Round half to even (Python 3 round()) */
    double f = floor(x);
    double d = x - f;
    if (d > 0.5) return (int)f + 1;
    if (d < 0.5) return (int)f;
    int fi = (int)f;
    return (fi & 1) ? (fi + 1) : fi;
}

static void rgb_to_hsv(double r, double g, double b, double *oh, double *os, double *ov) {
    double mx = r; if (g > mx) mx = g; if (b > mx) mx = b;
    double mn = r; if (g < mn) mn = g; if (b < mn) mn = b;
    *ov = mx;
    if (mn == mx) { *oh = 0.0; *os = 0.0; return; }
    *os = (mx - mn) / mx;
    double rc = (mx - r) / (mx - mn);
    double gc = (mx - g) / (mx - mn);
    double bc = (mx - b) / (mx - mn);
    double h;
    if (r == mx) h = bc - gc;
    else if (g == mx) h = 2.0 + rc - bc;
    else h = 4.0 + gc - rc;
    h = fmod(h / 6.0, 1.0);
    if (h < 0.0) h += 1.0;
    *oh = h;
}

static void hsv_to_rgb(double h, double s, double v, double *or_, double *og, double *ob) {
    if (s == 0.0) { *or_ = *og = *ob = v; return; }
    int i = (int)floor(h * 6.0);
    double f = h * 6.0 - i;
    double p = v * (1.0 - s);
    double q = v * (1.0 - s * f);
    double t = v * (1.0 - s * (1.0 - f));
    i = ((i % 6) + 6) % 6;
    switch (i) {
        case 0: *or_ = v; *og = t; *ob = p; break;
        case 1: *or_ = q; *og = v; *ob = p; break;
        case 2: *or_ = p; *og = v; *ob = t; break;
        case 3: *or_ = p; *og = q; *ob = v; break;
        case 4: *or_ = t; *og = p; *ob = v; break;
        default:*or_ = v; *og = p; *ob = q; break;
    }
}

typedef struct { uint16_t w, h; int16_t ox, oy; Rgba *px; } PadImg;

static PadImg pad_blank(uint16_t w, uint16_t h, int16_t ox, int16_t oy) {
    PadImg im = {w, h, ox, oy, NULL};
    size_t npx = (size_t)w * (size_t)h;
    im.px = (Rgba *)calloc(npx ? npx : 1u, sizeof(Rgba));
    return im;
}

static void pad_blit(PadImg *dst, const PadImg *src, int x0, int y0) {
    for (int y = 0; y < src->h; y++) {
        for (int x = 0; x < src->w; x++) {
            Rgba c = src->px[y * src->w + x];
            if (c.a && y0 + y >= 0 && y0 + y < dst->h && x0 + x >= 0 && x0 + x < dst->w)
                dst->px[(y0 + y) * dst->w + (x0 + x)] = c;
        }
    }
}

typedef struct {
    uint8_t *fb; uint32_t fb_len;
    uint16_t W, H;
    uint16_t *px;
    uint32_t off_imgs, off_anims, off_frames;
} SpDspr;

static void sp_dspr_free(SpDspr *d) { free(d->fb); free(d->px); memset(d, 0, sizeof(*d)); }

static int sp_dspr_open(const char *dir, SpDspr *d) {
    memset(d, 0, sizeof(*d));
    char fp[1024];
    ds_path_join(fp, sizeof(fp), dir, "frames.bin");
    int rc = ds_read_file(fp, &d->fb, &d->fb_len);
    if (rc != SRDC_OK) return rc;
    uint16_t np = ds_rd16(d->fb + 6), ni = ds_rd16(d->fb + 8), na = ds_rd16(d->fb + 10);
    d->W = ds_rd16(d->fb + 16); d->H = ds_rd16(d->fb + 18);
    d->off_imgs = 16u + 4u * np;
    d->off_anims = d->off_imgs + 16u * ni;
    d->off_frames = d->off_anims + 12u * na;
    ds_path_join(fp, sizeof(fp), dir, "atlas0.argb1555");
    uint8_t *raw = NULL; uint32_t rlen = 0;
    rc = ds_read_file(fp, &raw, &rlen);
    if (rc != SRDC_OK) { sp_dspr_free(d); return rc; }
    uint32_t npx = (uint32_t)d->W * d->H;
    d->px = (uint16_t *)malloc(npx * sizeof(uint16_t));
    for (uint32_t k = 0; k < npx; k++) d->px[k] = ds_rd16(raw + 2u * k);
    free(raw);
    return SRDC_OK;
}

static PadImg sp_dspr_image(const SpDspr *d, uint16_t img_i) {
    const uint8_t *im = d->fb + d->off_imgs + 16u * img_i;
    uint16_t x = ds_rd16(im + 2), y = ds_rd16(im + 4), w = ds_rd16(im + 6), h = ds_rd16(im + 8);
    int16_t ox = ds_rds16(im + 10), oy = ds_rds16(im + 12);
    PadImg out = pad_blank(w, h, ox, oy);
    for (uint32_t yy = 0; yy < h; yy++)
        for (uint32_t xx = 0; xx < w; xx++)
            out.px[yy * w + xx] = argb_to_rgba(d->px[(y + yy) * d->W + (x + xx)]);
    return out;
}

static uint16_t sp_dspr_anim_count(const SpDspr *d, uint32_t a) {
    return ds_rd16(d->fb + d->off_anims + 12u * a + 2u);
}

static void sp_dspr_anim_frame(const SpDspr *d, uint32_t a, uint32_t k, uint16_t *img, uint16_t *dur) {
    uint16_t ff = ds_rd16(d->fb + d->off_anims + 12u * a);
    const uint8_t *fr = d->fb + d->off_frames + 4u * (ff + k);
    *img = ds_rd16(fr);
    *dur = ds_rd16(fr + 2);
}

/* Caption font: glyph[char][12][w] */
typedef struct { uint8_t has; uint8_t w; uint8_t px[12][16]; } CapGlyph;
#define CAP_BG    47u
#define CAP_WHITE 46u

static int cap_kern(char prev, char nxt) {
    if (prev == ' ' || nxt == ' ') return 0;
    if (prev == 'T' || prev == 'V' || nxt == 'V') return 1;
    return 2;
}

static int cap_text_w(const CapGlyph font[128], const char *s) {
    int w = 0;
    size_t n = strlen(s);
    for (size_t i = 0; i < n; i++) {
        w += (s[i] == ' ') ? 4 : font[(uint8_t)s[i]].w;
        if (i + 1 < n) w += cap_kern(s[i], s[i + 1]);
    }
    return w;
}

static int build_caption_font(const char *bg_dir, CapGlyph font[128]) {
    memset(font, 0, 128 * sizeof(CapGlyph));
    static const struct { const char *lang; const char *text; } kSrc[5] = {
        {"eng", "USE THE STYLUS TO MOVE SONIC"},
        {"fra", "BOUGER SONIC AVEC STYLET"},
        {"deu", "SONIC M. TOUCHPEN BEWEGEN"},
        {"spa", "LaPIZ TaCTIL:MOVER SONIC"}, /* 'a' stands in for Á so char count matches */
        {"ita", "STILO:MUOVERE SONIC"},
    };
    for (int si = 0; si < 5; si++) {
        char fn[64], fp[1024];
        snprintf(fn, sizeof(fn), "sp_stdm_caption_%s.mnbg", kSrc[si].lang);
        ds_path_join(fp, sizeof(fp), bg_dir, fn);
        uint8_t *d = NULL; uint32_t dlen = 0;
        int rc = ds_read_file(fp, &d, &dlen);
        if (rc != SRDC_OK) return rc;
        uint16_t W = ds_rd16(d + 4);
        const uint8_t *px = d + 528;
        int runs[64][2], nruns = 0, x = 0;
        while (x < W) {
            int any = 0;
            for (int y = 2; y < 14; y++) {
                uint8_t v = px[y * W + x];
                if (v != 0 && v != CAP_BG) { any = 1; break; }
            }
            if (any) {
                int s = x;
                while (x < W) {
                    int a2 = 0;
                    for (int y = 2; y < 14; y++) {
                        uint8_t v = px[y * W + x];
                        if (v != 0 && v != CAP_BG) { a2 = 1; break; }
                    }
                    if (!a2) break;
                    x++;
                }
                runs[nruns][0] = s; runs[nruns][1] = x; nruns++;
            } else {
                x++;
            }
        }
        int ci = 0;
        for (const char *p = kSrc[si].text; *p; p++) {
            if (*p == ' ') continue;
            if (ci >= nruns) { free(d); return SRDC_ERR_FORMAT; }
            uint8_t ch = (uint8_t)*p;
            if (ch < 128 && !font[ch].has) {
                int a = runs[ci][0], b = runs[ci][1];
                font[ch].has = 1;
                font[ch].w = (uint8_t)(b - a);
                for (int y = 0; y < 12; y++)
                    for (int xx = 0; xx < b - a && xx < 16; xx++) {
                        uint8_t v = px[(2 + y) * W + (a + xx)];
                        font[ch].px[y][xx] = v ? v : CAP_BG;
                    }
            }
            ci++;
        }
        free(d);
    }

    static const struct { char ch; const char *r[12]; } kExtra[5] = {
        {'K', {"##..##","##..##","##.##.","##.##.","####..","###...","###...","####..","##.##.","##.##.","##..##","##..##"}},
        {'X', {"##..##","##..##","##..##",".####.",".####.","..##..","..##..",".####.",".####.","##..##","##..##","##..##"}},
        {'<', {"....##","...###","..####",".#####","######","######","######","######",".#####","..####","...###","....##"}},
        {'>', {"##....","###...","####..","#####.","######","######","######","######","#####.","####..","###...","##...."}},
        {'/', {"....##","....##","...##.","...##.","..##..","..##..","..##..","..##..",".##...",".##...","##....","##...."}},
    };
    for (int i = 0; i < 5; i++) {
        uint8_t ch = (uint8_t)kExtra[i].ch;
        font[ch].has = 1;
        font[ch].w = 6;
        for (int y = 0; y < 12; y++)
            for (int x = 0; x < 6; x++) {
                char c = kExtra[i].r[y][x];
                font[ch].px[y][x] = (c == '#') ? CAP_WHITE : (c == '+' ? 43u : CAP_BG);
            }
    }
    return SRDC_OK;
}

static int is_dark(Rgba c) {
    if (!c.a) return 0;
    if (c.r == c.g && c.g == c.b) {
        if (c.r == 0 || c.r == 189 || c.r == 90 || c.r == 213 || c.r == 139) return 1;
    }
    return 0;
}

typedef struct { uint8_t has; uint8_t w; Rgba px[18][16]; } PlateGlyph;
typedef struct {
    PlateGlyph g[128];
    uint8_t lw, rw;
    Rgba left[18][16], right[18][16], gap[18];
} PlateFont;

static int build_plate_font(const char *spr_dir, PlateFont *pf) {
    memset(pf, 0, sizeof(*pf));
    static const struct { const char *lang; const char *lines[4]; int nlines; } kSrc[3] = {
        {"eng", {"TOUCHTHE", "TOUCHSCREEN", "TOCONTINUE", NULL}, 3},
        {"fra", {"TOUCHER", NULL, "TACTILEPOUR", "CONTINUER"}, 4},
        {"deu", {NULL, "TOUCH", "SCREEN", "BERUHREN"}, 4},
    };
    for (int si = 0; si < 3; si++) {
        char sub[64], dpath[1024];
        snprintf(sub, sizeof(sub), "act__ac_spst_%s", kSrc[si].lang);
        ds_path_join(dpath, sizeof(dpath), spr_dir, sub);
        SpDspr s;
        int rc = sp_dspr_open(dpath, &s);
        if (rc != SRDC_OK) return rc;
        uint16_t img_i = 0, dur = 0;
        sp_dspr_anim_frame(&s, 0, 0, &img_i, &dur);
        PadImg im = sp_dspr_image(&s, img_i);
        sp_dspr_free(&s);

        int bands[8][2], nb = 0, in_b = 0;
        for (int y = 0; y < im.h; y++) {
            int has_blk = 0;
            for (int x = 0; x < im.w; x++) {
                Rgba c = im.px[y * im.w + x];
                if (c.a && c.r == 0 && c.g == 0 && c.b == 0) { has_blk = 1; break; }
            }
            if (has_blk && !in_b) { bands[nb][0] = y; bands[nb][1] = y; in_b = 1; }
            else if (has_blk && in_b) { bands[nb][1] = y; }
            else if (!has_blk && in_b) { nb++; in_b = 0; }
        }
        if (in_b) nb++;

        for (int bi = 0; bi < nb && bi < kSrc[si].nlines; bi++) {
            const char *text = kSrc[si].lines[bi];
            if (!text) continue;
            int b0 = bands[bi][0], b1 = bands[bi][1];
            int runs[32][2], nruns = 0, x = 0;
            while (x < im.w) {
                int any = 0;
                for (int y = b0; y <= b1; y++) if (is_dark(im.px[y * im.w + x])) { any = 1; break; }
                if (any) {
                    int st = x;
                    while (x < im.w) {
                        int a2 = 0;
                        for (int y = b0; y <= b1; y++) if (is_dark(im.px[y * im.w + x])) { a2 = 1; break; }
                        if (!a2) break;
                        x++;
                    }
                    runs[nruns][0] = st; runs[nruns][1] = x; nruns++;
                } else x++;
            }
            for (int ci = 0; text[ci] && ci < nruns; ci++) {
                uint8_t ch = (uint8_t)text[ci];
                if (!pf->g[ch].has) {
                    int x0 = runs[ci][0], x1 = runs[ci][1];
                    pf->g[ch].has = 1;
                    pf->g[ch].w = (uint8_t)(x1 - x0);
                    for (int y = 0; y < 18; y++)
                        for (int xx = 0; xx < x1 - x0 && xx < 16; xx++)
                            pf->g[ch].px[y][xx] = im.px[(b0 - 2 + y) * im.w + (x0 + xx)];
                }
            }
            if (si == 0 && strcmp(text, "TOUCHSCREEN") == 0) {
                int sx0 = runs[5][0], ex1 = runs[10][1];
                int l0 = sx0;
                while (l0 > 0 && (im.px[(b0 - 2) * im.w + (l0 - 1)].a || im.px[(b0 + 6) * im.w + (l0 - 1)].a)) l0--;
                int r1 = ex1;
                while (r1 < im.w && (im.px[(b0 - 2) * im.w + r1].a || im.px[(b0 + 6) * im.w + r1].a)) r1++;
                int gap = runs[5][1];
                pf->lw = (uint8_t)(sx0 - l0);
                pf->rw = (uint8_t)(r1 - ex1);
                for (int y = 0; y < 18; y++) {
                    for (int k = 0; k < pf->lw; k++) pf->left[y][k] = im.px[(b0 - 2 + y) * im.w + (l0 + k)];
                    for (int k = 0; k < pf->rw; k++) pf->right[y][k] = im.px[(b0 - 2 + y) * im.w + (ex1 + k)];
                    pf->gap[y] = im.px[(b0 - 2 + y) * im.w + gap];
                }
            }
        }
        free(im.px);
    }
    return SRDC_OK;
}

static PadImg plate_word(const PlateFont *pf, const CapGlyph cf[128], const char *word) {
    Rgba cols[256][18];
    int nc = 0;
    for (int k = 0; k < pf->lw; k++) {
        for (int y = 0; y < 18; y++) cols[nc][y] = pf->left[y][k];
        nc++;
    }
    size_t wl = strlen(word);
    for (size_t i = 0; i < wl; i++) {
        uint8_t ch = (uint8_t)word[i];
        if (pf->g[ch].has) {
            for (int k = 0; k < pf->g[ch].w; k++) {
                for (int y = 0; y < 18; y++) cols[nc][y] = pf->gap[y];
                for (int y = 2; y < 14; y++) {
                    Rgba c = pf->g[ch].px[y][k];
                    if (is_dark(c)) cols[nc][y] = c;
                }
                nc++;
            }
        } else {
            for (int k = 0; k < cf[ch].w; k++) {
                for (int y = 0; y < 18; y++) cols[nc][y] = pf->gap[y];
                for (int y = 0; y < 12; y++) {
                    uint8_t v = cf[ch].px[y][k];
                    if (v != CAP_BG) {
                        uint8_t s = (v == 46) ? 0 : (v == 45 ? 90 : (v == 43 ? 139 : (v == 42 ? 189 : 0)));
                        cols[nc][2 + y] = (Rgba){s, s, s, 255};
                    }
                }
                nc++;
            }
        }
        if (i + 1 < wl) {
            int kn = cap_kern(word[i], word[i + 1]);
            for (int kk = 0; kk < kn; kk++) {
                for (int y = 0; y < 18; y++) cols[nc][y] = pf->gap[y];
                nc++;
            }
        }
    }
    for (int k = 0; k < pf->rw; k++) {
        for (int y = 0; y < 18; y++) cols[nc][y] = pf->right[y][k];
        nc++;
    }
    PadImg out = pad_blank((uint16_t)nc, 18, 0, 0);
    for (int y = 0; y < 18; y++)
        for (int x = 0; x < nc; x++) out.px[y * nc + x] = cols[x][y];
    return out;
}

static PadImg make_prompt(const PlateFont *pf, const CapGlyph cf[128], uint16_t w, uint16_t h,
                          int16_t ox, int16_t oy) {
    static const char *const kLines[3][2] = {{"PRESS", NULL}, {"START", NULL}, {"TO", "BEGIN"}};
    PadImg out = pad_blank(w, h, ox, oy);
    int total = 18 * 3 + 6 * 2;
    int y = ((int)h - total) / 2;
    for (int li = 0; li < 3; li++) {
        PadImg wds[2];
        int nw = 0, lw = 0;
        for (int wi = 0; wi < 2 && kLines[li][wi]; wi++) {
            wds[nw] = plate_word(pf, cf, kLines[li][wi]);
            lw += wds[nw].w;
            nw++;
        }
        lw += 4 * (nw - 1);
        int x = ((int)w - lw) / 2;
        for (int wi = 0; wi < nw; wi++) {
            pad_blit(&out, &wds[wi], x, y);
            x += wds[wi].w + 4;
            free(wds[wi].px);
        }
        y += 24;
    }
    return out;
}

/* Target badges & recolouring */
enum { BTN_A=0, BTN_B, BTN_X, BTN_Y, BTN_L, BTN_R, BTN_UP, BTN_RIGHT, BTN_DOWN, BTN_LEFT, BTN_STICK };

static Rgba recolour(Rgba c, int btn) {
    if (!c.a) return c;
    static const double kHue[10] = {0.0, 225.0, 50.0, 125.0, -1.0, -1.0, -1.0, -1.0, -1.0, -1.0};
    static const double kVal[10] = {1.0, 1.0, 1.0, 1.0, 0.80, 0.80, 0.62, 0.62, 0.62, 0.62};
    double h, s, v;
    rgb_to_hsv(c.r / 255.0, c.g / 255.0, c.b / 255.0, &h, &s, &v);
    if (s < 0.12) return c;
    if (kHue[btn] < 0.0) {
        s *= 0.10;
        v *= kVal[btn];
    } else {
        double dh = h * 360.0 - 240.0;
        double nh = fmod(kHue[btn] + dh * 0.5, 360.0);
        if (nh < 0.0) nh += 360.0;
        h = nh / 360.0;
        if (btn == BTN_X) { v *= 1.05; if (v > 1.0) v = 1.0; }
    }
    double r2, g2, b2;
    hsv_to_rgb(h, s, v, &r2, &g2, &b2);
    return (Rgba){(uint8_t)(int)(r2 * 255.0 + 0.5), (uint8_t)(int)(g2 * 255.0 + 0.5),
                  (uint8_t)(int)(b2 * 255.0 + 0.5), 255u};
}

static PadImg clean_disc(const PadImg *src, uint8_t fr, uint8_t fg, uint8_t fb) {
    int w = src->w, h = src->h;
    double cx = (w - 1) / 2.0, cy = (h - 1) / 2.0;
    uint8_t fill[64][64], mask[64][64];
    memset(fill, 0, sizeof(fill));
    memset(mask, 0, sizeof(mask));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            Rgba c = src->px[y * w + x];
            if (c.a && c.r == fr && c.g == fg && c.b == fb) fill[y][x] = 1;
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            for (int dy = -3; dy <= 3; dy++)
                for (int dx = -3; dx <= 3; dx++)
                    if (y + dy >= 0 && y + dy < h && x + dx >= 0 && x + dx < w && fill[y + dy][x + dx])
                        mask[y][x] = 1;

    /* Radial colour histogram bins */
    typedef struct { Rgba col[64]; int cnt[64]; int n; } Bin;
    Bin bins[128];
    memset(bins, 0, sizeof(bins));
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            if (mask[y][x]) continue;
            int r = py_round(hypot(x - cx, y - cy) * 2.0);
            if (r < 0 || r >= 128) continue;
            Rgba c = src->px[y * w + x];
            Bin *bn = &bins[r];
            int k = 0;
            for (; k < bn->n; k++) if (memcmp(&bn->col[k], &c, 4) == 0) break;
            if (k == bn->n && bn->n < 64) { bn->col[bn->n] = c; bn->cnt[bn->n] = 0; bn->n++; }
            if (k < bn->n) bn->cnt[k]++;
        }
    }

    PadImg out = pad_blank((uint16_t)w, (uint16_t)h, src->ox, src->oy);
    memcpy(out.px, src->px, (size_t)w * h * sizeof(Rgba));
    static const int kOffs[7] = {0, -1, 1, -2, 2, -3, 3};
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            if (!mask[y][x]) continue;
            int r = py_round(hypot(x - cx, y - cy) * 2.0);
            for (int oi = 0; oi < 7; oi++) {
                int rr = r + kOffs[oi];
                if (rr >= 0 && rr < 128 && bins[rr].n > 0) {
                    int best = 0;
                    for (int k = 1; k < bins[rr].n; k++)
                        if (bins[rr].cnt[k] > bins[rr].cnt[best]) best = k;
                    out.px[y * w + x] = bins[rr].col[best];
                    break;
                }
            }
        }
    }
    return out;
}

static void get_btn_glyph(int btn, char rows[16][16], int *gh, int *gw) {
    static const char *const kG[6][16] = {
        {"..#######..",".#########.","###.....###","###.....###","###.....###","###.....###","###.....###",
         "###########","###########","###########","###.....###","###.....###","###.....###","###.....###",
         "###.....###","###.....###"},
        {"#########..","##########.","###....####","###.....###","###.....###","###....####","#########..",
         "##########.","###....####","###.....###","###.....###","###.....###","###....####","###########",
         "##########.","#########.."},
        {"###.....###","###.....###",".###...###.",".###...###.","..###.###..","..###.###..","...#####...",
         "....###....","....###....","...#####...","..###.###..","..###.###..",".###...###.",".###...###.",
         "###.....###","###.....###"},
        {"###.....###","###.....###",".###...###.",".###...###.","..###.###..","..###.###..","...#####...",
         "....###....","....###....","....###....","....###....","....###....","....###....","....###....",
         "....###....","....###...."},
        {"###........","###........","###........","###........","###........","###........","###........",
         "###........","###........","###........","###........","###........","###........","###########",
         "###########","###########"},
        {"#########..","##########.","###....####","###.....###","###.....###","###....####","##########.",
         "#########..","###..###...","###...###..","###...###..","###....###.","###....###.","###.....###",
         "###.....###","###.....###"}
    };
    memset(rows, '.', 16 * 16);
    if (btn < 6) {
        *gh = 16; *gw = 11;
        for (int y = 0; y < 16; y++) memcpy(rows[y], kG[btn][y], 11);
        return;
    }
    char up[14][15];
    for (int i = 0; i < 14; i++) {
        int half = (i * 7 + 6) / 13;
        for (int x = 0; x < 15; x++) up[i][x] = (abs(x - 7) <= half) ? '#' : '.';
    }
    if (btn == BTN_UP) {
        *gh = 14; *gw = 15;
        for (int y = 0; y < 14; y++) memcpy(rows[y], up[y], 15);
    } else if (btn == BTN_DOWN) {
        *gh = 14; *gw = 15;
        for (int y = 0; y < 14; y++) memcpy(rows[y], up[13 - y], 15);
    } else if (btn == BTN_LEFT) {
        *gh = 15; *gw = 14;
        for (int y = 0; y < 15; y++)
            for (int x = 0; x < 14; x++) rows[y][x] = up[x][y];
    } else {
        *gh = 15; *gw = 14;
        for (int y = 0; y < 15; y++)
            for (int x = 0; x < 14; x++) rows[y][x] = up[13 - x][y];
    }
}

static PadImg make_badge(const PadImg *disc, int btn) {
    int w = disc->w, h = disc->h;
    double cx = (w - 1) / 2.0, cy = (h - 1) / 2.0;
    PadImg out = pad_blank((uint16_t)w, (uint16_t)h, disc->ox, disc->oy);
    for (int k = 0; k < w * h; k++) out.px[k] = recolour(disc->px[k], btn);

    char g[16][16];
    int gh = 0, gw = 0;
    get_btn_glyph(btn, g, &gh, &gw);
    int gx = py_round(cx - (gw - 1) / 2.0);
    int gy = py_round(cy - (gh - 1) / 2.0);
    uint8_t on[64][64];
    memset(on, 0, sizeof(on));
    for (int yy = 0; yy < gh; yy++)
        for (int xx = 0; xx < gw; xx++)
            if (g[yy][xx] == '#') on[gy + yy][gx + xx] = 1;

    Rgba dark = recolour((Rgba){0, 41, 156, 255}, btn);
    if (btn <= BTN_Y) {
        dark.r = (uint8_t)(int)(dark.r * 0.75);
        dark.g = (uint8_t)(int)(dark.g * 0.75);
        dark.b = (uint8_t)(int)(dark.b * 0.75);
    }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            if (on[y][x]) continue;
            int near = 0;
            for (int dy = -2; dy <= 2 && !near; dy++)
                for (int dx = -2; dx <= 2; dx++)
                    if (abs(dy) + abs(dx) <= 3 && y + dy >= 0 && y + dy < h && x + dx >= 0 && x + dx < w && on[y + dy][x + dx])
                        { near = 1; break; }
            if (near && out.px[y * w + x].a) out.px[y * w + x] = dark;
        }
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (on[y][x]) out.px[y * w + x] = (Rgba){255, 255, 255, 255};
    return out;
}

static PadImg small_badge(int btn, const CapGlyph cf[128]) {
    const int n = 18;
    static const uint8_t kBase[11][3] = {
        {220,40,40}, {40,90,230}, {240,200,30}, {40,170,60}, {170,170,180}, {170,170,180},
        {80,80,90}, {80,80,90}, {80,80,90}, {80,80,90}, {120,120,130}
    };
    const uint8_t *bs = kBase[btn];
    Rgba base = {bs[0], bs[1], bs[2], 255};
    Rgba rim  = {(uint8_t)(int)(bs[0] * 0.45), (uint8_t)(int)(bs[1] * 0.45), (uint8_t)(int)(bs[2] * 0.45), 255};
    int hr = (int)(bs[0] * 0.6 + 255.0 * 0.4); if (hr > 255) hr = 255;
    int hg = (int)(bs[1] * 0.6 + 255.0 * 0.4); if (hg > 255) hg = 255;
    int hb = (int)(bs[2] * 0.6 + 255.0 * 0.4); if (hb > 255) hb = 255;
    Rgba hi = {(uint8_t)hr, (uint8_t)hg, (uint8_t)hb, 255};

    PadImg im = pad_blank(n, n, 0, 0);
    double c = (n - 1) / 2.0;
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            double d = hypot(x - c, y - c);
            if (d <= 8.6)
                im.px[y * n + x] = (d > 7.4) ? rim : (((y - c) < -3.5 && d > 4.5) ? hi : base);
        }
    }
    if (btn == BTN_STICK) {
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                double d = hypot(x - c, y - c - 0.5);
                if (d <= 4.6)
                    im.px[y * n + x] = (d > 3.4) ? (Rgba){60,60,66,255} : (Rgba){200,200,210,255};
            }
        return im;
    }
    if (btn >= BTN_UP && btn <= BTN_LEFT) {
        char g[16][16]; int gh = 0, gw = 0;
        get_btn_glyph(btn, g, &gh, &gw);
        int ah = (gh + 1) / 2, aw = (gw + 1) / 2;
        int ox = (n - aw) / 2, oy = (n - ah) / 2;
        for (int y = 0; y < ah; y++)
            for (int x = 0; x < aw; x++)
                if (g[y * 2][x * 2] == '#') im.px[(oy + y) * n + (ox + x)] = (Rgba){255,255,255,255};
        return im;
    }
    static const char kBCh[6] = {'A','B','X','Y','L','R'};
    const CapGlyph *cg = &cf[(uint8_t)kBCh[btn]];
    int ox = (n - cg->w) / 2, oy = (n - 12) / 2;
    Rgba mid = {(uint8_t)((bs[0] + 255) / 2), (uint8_t)((bs[1] + 255) / 2), (uint8_t)((bs[2] + 255) / 2), 255};
    for (int y = 0; y < 12; y++) {
        for (int x = 0; x < cg->w; x++) {
            uint8_t v = cg->px[y][x];
            if (v == CAP_WHITE || v == 45u)
                im.px[(oy + y) * n + (ox + x)] = (btn == BTN_X) ? rim : (Rgba){255,255,255,255};
            else if (v != CAP_BG)
                im.px[(oy + y) * n + (ox + x)] = mid;
        }
    }
    return im;
}

typedef struct { int is_badge; int btn; const char *text; } LegItem;

static PadImg make_legend_line(const LegItem *items, int nitems, const CapGlyph cf[128], const uint16_t pal[256]) {
    const int H = 20;
    PadImg parts[16];
    int total_w = 0;
    for (int pi = 0; pi < nitems; pi++) {
        if (items[pi].is_badge) {
            parts[pi] = small_badge(items[pi].btn, cf);
        } else {
            const char *s = items[pi].text;
            int w = cap_text_w(cf, s);
            parts[pi] = pad_blank((uint16_t)w, H, 0, 0);
            int x = 0;
            size_t sl = strlen(s);
            for (size_t i = 0; i < sl; i++) {
                if (s[i] == ' ') { x += 4; }
                else {
                    const CapGlyph *cg = &cf[(uint8_t)s[i]];
                    for (int y = 0; y < 12; y++)
                        for (int xx = 0; xx < cg->w; xx++) {
                            uint8_t v = cg->px[y][xx];
                            if (v != CAP_BG)
                                parts[pi].px[(4 + y) * w + (x + xx)] = argb_to_rgba(pal[v] | 0x8000u);
                        }
                    x += cg->w;
                }
                if (i + 1 < sl) x += cap_kern(s[i], s[i + 1]);
            }
        }
        total_w += parts[pi].w;
    }
    total_w += 3 * (nitems - 1);
    PadImg out = pad_blank((uint16_t)total_w, H, 0, 0);
    int x = 0;
    for (int pi = 0; pi < nitems; pi++) {
        pad_blit(&out, &parts[pi], x, (H - parts[pi].h) / 2);
        x += parts[pi].w + 3;
        free(parts[pi].px);
    }
    return out;
}

static int run_padart(const char *sp_dir) {
    char spr_dir[1024], bg_dir[1024], fp[1024];
    ds_path_join(spr_dir, sizeof(spr_dir), sp_dir, "sprites");
    ds_path_join(bg_dir, sizeof(bg_dir), sp_dir, "bg");

    CapGlyph cfont[128];
    PlateFont pfont;
    int rc = build_caption_font(bg_dir, cfont);
    if (rc != SRDC_OK) return rc;
    rc = build_plate_font(spr_dir, &pfont);
    if (rc != SRDC_OK) return rc;

    /* Load caption palette from sp_stdm_caption_eng.mnbg */
    ds_path_join(fp, sizeof(fp), bg_dir, "sp_stdm_caption_eng.mnbg");
    uint8_t *cap_raw = NULL; uint32_t cap_len = 0;
    rc = ds_read_file(fp, &cap_raw, &cap_len);
    if (rc != SRDC_OK) return rc;
    uint16_t cap_pal[256];
    for (int i = 0; i < 256; i++) cap_pal[i] = ds_rd16(cap_raw + 16 + 2 * i);

    SpDspr spst, eng;
    ds_path_join(fp, sizeof(fp), spr_dir, "act__ac_spst");
    rc = sp_dspr_open(fp, &spst);
    if (rc != SRDC_OK) { free(cap_raw); return rc; }
    ds_path_join(fp, sizeof(fp), spr_dir, "act__ac_spst_eng");
    rc = sp_dspr_open(fp, &eng);
    if (rc != SRDC_OK) { sp_dspr_free(&spst); free(cap_raw); return rc; }

    PadImg imgs[128];
    uint32_t nimg = 0;
    struct { uint16_t img, dur; } frames[256];
    uint32_t nfr = 0;
    struct { uint16_t first, count; int16_t loop, next; } anims[80];
    for (int i = 0; i < 80; i++) { anims[i].first = 0; anims[i].count = 0; anims[i].loop = 0; anims[i].next = -1; }

    /* anim 0: PRESS START TO BEGIN */
    {
        uint16_t i0 = 0, d0 = 0;
        sp_dspr_anim_frame(&eng, 0, 0, &i0, &d0);
        PadImg e0 = sp_dspr_image(&eng, i0);
        PadImg pr = make_prompt(&pfont, cfont, e0.w, e0.h, e0.ox, e0.oy);
        free(e0.px);
        anims[0].first = (uint16_t)nfr; anims[0].count = 1;
        imgs[nimg] = pr;
        frames[nfr].img = (uint16_t)nimg; frames[nfr].dur = d0;
        nimg++; nfr++;
    }

    /* Clean discs for lit=0 (1 frame) and lit=1 (4 frames) */
    PadImg discs[2][4];
    uint16_t disc_dur[2][4];
    memset(discs, 0, sizeof(discs));
    for (int lit = 0; lit <= 1; lit++) {
        uint16_t fc = sp_dspr_anim_count(&spst, (uint32_t)(42 + lit));
        for (uint16_t n = 0; n < fc && n < 4; n++) {
            uint16_t ii = 0, dd = 0;
            sp_dspr_anim_frame(&spst, (uint32_t)(42 + lit), n, &ii, &dd);
            PadImg raw_im = sp_dspr_image(&spst, ii);
            discs[lit][n] = clean_disc(&raw_im, lit ? 255 : 189, lit ? 255 : 189, 255);
            disc_dur[lit][n] = dd;
            free(raw_im.px);
        }
    }

    for (int k = 0; k < 10; k++) {
        for (int lit = 0; lit <= 1; lit++) {
            int ai = (k < 8) ? (42 + 2 * k + lit) : (65 + 2 * (k - 8) + lit);
            int cnt = lit ? 4 : 1;
            anims[ai].first = (uint16_t)nfr; anims[ai].count = (uint16_t)cnt;
            for (int n = 0; n < cnt; n++) {
                imgs[nimg] = make_badge(&discs[lit][n], k);
                frames[nfr].img = (uint16_t)nimg; frames[nfr].dur = disc_dur[lit][n];
                nimg++; nfr++;
            }
        }
    }
    for (int lit = 0; lit <= 1; lit++)
        for (int n = 0; n < 4; n++) free(discs[lit][n].px);

    /* anim 62: target burst */
    {
        uint16_t fc = sp_dspr_anim_count(&spst, 62);
        anims[62].first = (uint16_t)nfr; anims[62].count = fc;
        for (uint16_t k = 0; k < fc; k++) {
            uint16_t ii = 0, dd = 0;
            sp_dspr_anim_frame(&spst, 62, k, &ii, &dd);
            if (ii == 0xFFFFu) {
                frames[nfr].img = 0xFFFFu; frames[nfr].dur = dd; nfr++;
            } else {
                imgs[nimg] = sp_dspr_image(&spst, ii);
                frames[nfr].img = (uint16_t)nimg; frames[nfr].dur = dd;
                nimg++; nfr++;
            }
        }
    }

    /* anims 70..79: legend lines */
    {
        static const LegItem l0[] = {{0,0,"CONTROLS"}};
        static const LegItem l1[] = {{1,BTN_STICK,NULL},{0,0,"OR"},{1,BTN_LEFT,NULL},{1,BTN_RIGHT,NULL},{0,0,": MOVE SONIC"}};
        static const LegItem l2[] = {{1,BTN_A,NULL},{0,0,": ATTACK"}};
        static const LegItem l3[] = {{0,0,"TRICK : PRESS THE BUTTONS SHOWN"}};
        static const LegItem l4[] = {{1,0,NULL},{1,1,NULL},{1,2,NULL},{1,3,NULL},{1,4,NULL},{1,5,NULL},{1,6,NULL},{1,7,NULL},{1,8,NULL},{1,9,NULL}};
        static const LegItem l5[] = {{0,0,"START : PAUSE"}};
        static const LegItem l6[] = {{0,0,"PRESS START TO BEGIN"}};
        static const LegItem l7[] = {{0,0,"PAUSE"}};
        static const LegItem l8[] = {{0,0,"START OR"},{1,BTN_A,NULL},{0,0,": CONTINUE"}};
        static const LegItem l9[] = {{1,BTN_B,NULL},{0,0,": GO BACK"}};
        static const struct { const LegItem *it; int n; } kLeg[10] = {
            {l0,1},{l1,5},{l2,2},{l3,1},{l4,10},{l5,1},{l6,1},{l7,1},{l8,3},{l9,2}
        };
        for (int i = 0; i < 10; i++) {
            anims[70 + i].first = (uint16_t)nfr; anims[70 + i].count = 1;
            imgs[nimg] = make_legend_line(kLeg[i].it, kLeg[i].n, cfont, cap_pal);
            frames[nfr].img = (uint16_t)nimg; frames[nfr].dur = 1;
            nimg++; nfr++;
        }
    }

    sp_dspr_free(&spst);
    sp_dspr_free(&eng);

    /* Pack & write act__ac_spst_pad (512x256 shelf packer, exact match to padart.py) */
    {
        const uint32_t W = 512, H = 256;
        char padd[1024];
        ds_path_join(padd, sizeof(padd), spr_dir, "act__ac_spst_pad");
        rc = ds_mkdir_p(padd);
        if (rc == SRDC_OK) {
            uint8_t *argb = (uint8_t *)calloc((size_t)W * H * 2u, 1);
            DsBuf fb = {0};
            ds_buf_append(&fb, "DSPR", 4);
            ds_buf_u16(&fb, 1); ds_buf_u16(&fb, 1);
            ds_buf_u16(&fb, (uint16_t)nimg); ds_buf_u16(&fb, 80); ds_buf_u16(&fb, (uint16_t)nfr);
            ds_buf_u16(&fb, 0);
            ds_buf_u16(&fb, (uint16_t)W); ds_buf_u16(&fb, (uint16_t)H);

            uint32_t x = 1, y = 1, sh = 0;
            for (uint32_t i = 0; i < nimg; i++) {
                uint32_t iw = imgs[i].w, ih = imgs[i].h;
                if (x + iw + 1u > W) { x = 1; y += sh + 2u; sh = 0; }
                for (uint32_t yy = 0; yy < ih; yy++)
                    for (uint32_t xx = 0; xx < iw; xx++)
                        ds_wr16(argb + ((size_t)(y + yy) * W + (x + xx)) * 2u,
                                rgba_to_argb(imgs[i].px[yy * iw + xx]));
                ds_buf_u8(&fb, 0); ds_buf_u8(&fb, 0);
                ds_buf_u16(&fb, (uint16_t)x); ds_buf_u16(&fb, (uint16_t)y);
                ds_buf_u16(&fb, (uint16_t)iw); ds_buf_u16(&fb, (uint16_t)ih);
                ds_buf_u16(&fb, (uint16_t)imgs[i].ox); ds_buf_u16(&fb, (uint16_t)imgs[i].oy);
                ds_buf_u16(&fb, 0);
                x += iw + 2u;
                if (ih > sh) sh = ih;
            }
            for (int i = 0; i < 80; i++) {
                ds_buf_u16(&fb, anims[i].first); ds_buf_u16(&fb, anims[i].count);
                ds_buf_u16(&fb, (uint16_t)anims[i].loop); ds_buf_u16(&fb, (uint16_t)anims[i].next);
                ds_buf_u8(&fb, 0); ds_buf_u8(&fb, 0); ds_buf_u16(&fb, 0);
            }
            for (uint32_t i = 0; i < nfr; i++) {
                ds_buf_u16(&fb, frames[i].img); ds_buf_u16(&fb, frames[i].dur);
            }
            ds_path_join(fp, sizeof(fp), padd, "frames.bin");
            rc = ds_write_file(fp, fb.data, fb.len);
            if (rc == SRDC_OK) {
                ds_path_join(fp, sizeof(fp), padd, "atlas0.argb1555");
                rc = ds_write_file(fp, argb, (size_t)W * H * 2u);
            }
            if (rc == SRDC_OK) rc = ds_atlas_dir_to_pal4(padd);
            ds_buf_free(&fb);
            free(argb);
        }
    }

    for (uint32_t i = 0; i < nimg; i++) free(imgs[i].px);

    /* Redraw bg/sp_stdm_caption_eng.mnbg */
    if (rc == SRDC_OK) {
        uint16_t W = ds_rd16(cap_raw + 4), H = ds_rd16(cap_raw + 6);
        uint8_t *px = cap_raw + 528;
        for (uint32_t i = 0; i < (uint32_t)W * H; i++) if (px[i] != 0) px[i] = CAP_BG;
        const char *text = "USE STICK OR < > TO MOVE SONIC";
        int tw = cap_text_w(cfont, text);
        int x = ((int)W - tw) / 2;
        size_t sl = strlen(text);
        for (size_t i = 0; i < sl; i++) {
            if (text[i] == ' ') { x += 4; }
            else {
                const CapGlyph *cg = &cfont[(uint8_t)text[i]];
                for (int y = 0; y < 12; y++)
                    for (int xx = 0; xx < cg->w; xx++)
                        px[(2 + y) * W + (x + xx)] = cg->px[y][xx];
                x += cg->w;
            }
            if (i + 1 < sl) x += cap_kern(text[i], text[i + 1]);
        }
        ds_path_join(fp, sizeof(fp), bg_dir, "sp_stdm_caption_eng.mnbg");
        rc = ds_write_file(fp, cap_raw, cap_len);
    }

    free(cap_raw);
    return rc;
}

/* ============================================================================
 * 3. Main special-stage converter entry point (srdc_convert_special)
 * ============================================================================ */
int srdc_convert_special(const SrdcNdsRom *rom, const char *out_dir) {
    if (!rom || !out_dir) return SRDC_ERR_ARG;

    uint8_t *a9 = NULL, *ov1 = NULL;
    uint32_t a9len = 0, ov1len = 0;
    int rc = srdc_nds_read_arm9(rom, &a9, &a9len);
    if (rc != SRDC_OK) return rc;
    rc = srdc_nds_read_overlay(rom, 1, &ov1, &ov1len);
    if (rc != SRDC_OK) { free(a9); return rc; }

    char sp_dir[1024], ss_dir[1024], bg_dir[1024], spr_dir[1024], fp[1024];
    ds_path_join(sp_dir, sizeof(sp_dir), out_dir, "special");
    ds_path_join(ss_dir, sizeof(ss_dir), sp_dir, "ss");
    ds_path_join(bg_dir, sizeof(bg_dir), sp_dir, "bg");
    ds_path_join(spr_dir, sizeof(spr_dir), sp_dir, "sprites");
    if ((rc = ds_mkdir_p(ss_dir)) != SRDC_OK ||
        (rc = ds_mkdir_p(bg_dir)) != SRDC_OK ||
        (rc = ds_mkdir_p(spr_dir)) != SRDC_OK) goto cleanup;

    /* 1. spdata.bin ("SPD1" v1) */
    {
        DsBuf funcs = {0}, son_nodes = {0};
        for (size_t i = 0; i < sizeof(kSpFuncs) / sizeof(kSpFuncs[0]); i++) {
            ds_buf_u32(&funcs, kSpFuncs[i].addr);
            uint8_t nb[60];
            memset(nb, 0, sizeof(nb));
            size_t l = strlen(kSpFuncs[i].name);
            if (l > 59) l = 59;
            memcpy(nb, kSpFuncs[i].name, l);
            ds_buf_append(&funcs, nb, 60);
        }

        /* son_nodes from narc/ss_player_lz7.narc:son.nsbmd */
        DsNarc pln;
        rc = ds_narc_open_rom(rom, "narc/ss_player_lz7.narc", 1, &pln);
        if (rc == SRDC_OK) {
            int idx = ds_narc_find(&pln, "son.nsbmd");
            if (idx >= 0) {
                uint8_t *dec = NULL; uint32_t dlen = 0;
                rc = ds_maybe_decompress(pln.buf + pln.entries[idx].offset, pln.entries[idx].size, &dec, &dlen);
                if (rc == SRDC_OK) {
                    DsG3dModelMeta *mm = NULL; uint32_t nm = 0;
                    rc = ds_g3d_bmd_meta(dec, dlen, &mm, &nm);
                    if (rc == SRDC_OK) {
                        for (uint32_t m = 0; m < nm; m++) {
                            for (uint32_t k = 0; k < mm[m].num_nodes; k++) {
                                uint8_t nb[16];
                                memset(nb, 0, sizeof(nb));
                                size_t l = strlen(mm[m].nodes[k]);
                                if (l > 15) l = 15;
                                memcpy(nb, mm[m].nodes[k], l);
                                ds_buf_append(&son_nodes, nb, 16);
                            }
                            ds_buf_zeros(&son_nodes, 16);
                        }
                        ds_g3d_bmd_meta_free(mm, nm);
                    }
                    free(dec);
                }
            }
            ds_narc_free(&pln);
        }
        if (rc != SRDC_OK) { ds_buf_free(&funcs); ds_buf_free(&son_nodes); goto cleanup; }

        struct { const char *name; uint32_t addr; const uint8_t *data; uint32_t size; } blobs[5] = {
            {"ov1",       0x02316FE0u, ds_vmem_ptr(ov1, ov1len, SRDC_OV_BASE, 0x02316FE0u, 0x02318010u - 0x02316FE0u), 0x02318010u - 0x02316FE0u},
            {"ov1",       0x0231DF70u, ds_vmem_ptr(ov1, ov1len, SRDC_OV_BASE, 0x0231DF70u, 0x0231F040u - 0x0231DF70u), 0x0231F040u - 0x0231DF70u},
            {"arm9",      0x0206E470u, ds_vmem_ptr(a9,  a9len,  SRDC_ARM9_BASE, 0x0206E470u, 0x4000u + 0x102u),         0x4000u + 0x102u},
            {"funcs",     0u,          funcs.data, funcs.len},
            {"son_nodes", 0u,          son_nodes.data, son_nodes.len}
        };

        uint32_t hdr = 16u, table = hdr + 36u * 5u;
        DsBuf data = {0}, out = {0};
        uint32_t offs[5];
        for (int i = 0; i < 5; i++) {
            while (((table + data.len) & 3u) != 0) ds_buf_u8(&data, 0);
            offs[i] = table + data.len;
            ds_buf_append(&data, blobs[i].data, blobs[i].size);
        }
        ds_buf_append(&out, "SPD1", 4);
        ds_buf_u32(&out, 1); ds_buf_u32(&out, 5); ds_buf_u32(&out, hdr);
        for (int i = 0; i < 5; i++) {
            uint8_t nb[24];
            memset(nb, 0, sizeof(nb));
            snprintf((char *)nb, sizeof(nb), "%s", blobs[i].name);
            ds_buf_append(&out, nb, 24);
            ds_buf_u32(&out, blobs[i].addr);
            ds_buf_u32(&out, offs[i]);
            ds_buf_u32(&out, blobs[i].size);
        }
        ds_buf_append(&out, data.data, data.len);
        ds_path_join(fp, sizeof(fp), sp_dir, "spdata.bin");
        rc = ds_write_file(fp, out.data, out.len);
        ds_buf_free(&out); ds_buf_free(&data);
        ds_buf_free(&funcs); ds_buf_free(&son_nodes);
        if (rc != SRDC_OK) goto cleanup;
    }

    /* 2. Copy ss files, convert bg/sp_*.bbg, convert act/ac_spst*.bac */
    {
        uint32_t nf = srdc_nds_file_count(rom);
        for (uint32_t i = 0; i < nf; i++) {
            SrdcNdsFileEntry e;
            if (srdc_nds_get_file_entry(rom, i, &e) != SRDC_OK) continue;
            if (strncmp(e.path, "ss/", 3) == 0 && !strchr(e.path + 3, '/')) {
                uint8_t *raw = NULL; uint32_t rlen = 0;
                rc = srdc_nds_read_file_id(rom, e.file_id, &raw, &rlen);
                if (rc != SRDC_OK) goto cleanup;
                ds_path_join(fp, sizeof(fp), ss_dir, e.path + 3);
                rc = ds_write_file(fp, raw, rlen);
                free(raw);
                if (rc != SRDC_OK) goto cleanup;
            } else if (strncmp(e.path, "bg/sp_", 6) == 0 && strlen(e.path) > 10 &&
                       strcmp(e.path + strlen(e.path) - 4, ".bbg") == 0) {
                uint8_t *raw = NULL; uint32_t rlen = 0;
                rc = srdc_nds_read_file_id(rom, e.file_id, &raw, &rlen);
                if (rc != SRDC_OK) goto cleanup;
                DsBbgEx b;
                rc = ds_bbg_load_ex(raw, rlen, 0, 0, &b);
                free(raw);
                if (rc != SRDC_OK) goto cleanup;
                uint16_t pal256[256];
                memset(pal256, 0, sizeof(pal256));
                for (uint32_t k = 0; k < b.npal; k++)
                    if ((uint32_t)b.pofs + k < 256u) pal256[b.pofs + k] = b.pal[k];
                char outn[128];
                size_t bl = strlen(e.path + 3);
                snprintf(outn, sizeof(outn), "%.*s.mnbg", (int)(bl - 4), e.path + 3);
                ds_path_join(fp, sizeof(fp), bg_dir, outn);
                rc = ds_write_mnbg(fp, b.w, b.h, b.type, b.pofs, b.pslot, pal256, b.px);
                ds_bbg_ex_free(&b);
                if (rc != SRDC_OK) goto cleanup;
            } else if (strncmp(e.path, "act/ac_spst", 11) == 0 && strlen(e.path) >= 15 &&
                       strcmp(e.path + strlen(e.path) - 4, ".bac") == 0) {
                uint8_t *raw = NULL; uint32_t rlen = 0;
                rc = srdc_nds_read_file_id(rom, e.file_id, &raw, &rlen);
                if (rc != SRDC_OK) goto cleanup;
                char ident[128], sdir[1024];
                size_t bl = strlen(e.path + 4);
                snprintf(ident, sizeof(ident), "act__%.*s", (int)(bl - 4), e.path + 4);
                ds_path_join(sdir, sizeof(sdir), spr_dir, ident);
                /* Write argb1555 too because padart reads act__ac_spst & act__ac_spst_<lang> */
                rc = ds_bac_convert_mem(raw, rlen, ident, sdir, 1, 1, NULL);
                free(raw);
                if (rc != SRDC_OK) goto cleanup;
            }
        }
    }

    /* 3. padart (act__ac_spst_pad + redrawn sp_stdm_caption_eng.mnbg) */
    rc = run_padart(sp_dir);

cleanup:
    free(a9);
    free(ov1);
    return rc;
}
