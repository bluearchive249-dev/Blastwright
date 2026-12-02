// Copyright (c) 2026 Grimsfrost. All rights reserved. No copying, editing or additions, by people or AI tools, without the author's written consent. See AI-POLICY.md.
// SoH: "Play as Ganondorf", the final battle with the roles swapped. At the top of Ganon's Tower the tower Ganondorf
// (Boss_Ganon) gives way to the Hero: Dark Link's actor (ovl_En_Torch2, a second Player that a made-up controller
// drives, so he moves with Link's own moveset) in Link's own look: green tunic, Master Sword, Mirror Shield. Dark Link's
// fencing (slashes, combos, rolls, backflips, side hops) is his, and on top of it, here:
//  - his sword arts: spin attacks (held and released) and jump attacks
//  - his bow: Fire, Ice and Light Arrows at range
//  - bombs, lit and thrown
//  - Din's Fire when Ganondorf crowds him, Nayru's Love when he's hurt (nothing gets through it while it lasts)
//  - potions (red: half his health back) and a fairy that brings him back once
//  - his hearts, and double defence (every hit on him halved)
// Beaten at the top of the tower, he isn't done: phase 2's turn (the Game Over screen, his, cracking into light; the
// six Sages' medallions taken into him; the Legendary Hero rising in white; the tower giving way) carries the fight to
// the Light arena. Beaten there, he falls and stays down, and the game ends as after Ganon. Every number is tunable
// (hero.*).
#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/frame_interpolation.h"
#include "soh/ShipInit.hpp"
#include "soh/cvar_prefixes.h"
#include <libultraship/bridge/consolevariablebridge.h>

extern "C" {
#include "z64.h"
#include "macros.h"
#include "functions.h"
#include "variables.h"
#include "overlays/actors/ovl_En_Arrow/z_en_arrow.h"
#include "overlays/actors/ovl_En_Bom/z_en_bom.h"
#include "overlays/actors/ovl_Magic_Fire/z_magic_fire.h"
#include "objects/gameplay_keep/gameplay_keep.h"
#include "objects/object_link_boy/object_link_boy.h"
#include "assets/objects/object_tw/object_tw.h"
#include "GanondorfTuning.h"
#include "PlayAsGanondorf.h"
#include "GanondorfLightArena.h"
#include "GanondorfDance.h"
#include "GanondorfHeroLink.h"
#include "GanondorfHeroTitle.h"
#include "soh/Enhancements/game-interactor/GameInteractor_Hooks.h"
extern PlayState* gPlayState;
s32 Player_InflictDamage(PlayState* play, s32 damage);
void BossGanon_Player_ResetHeroStates(void);
extern u8 gGdfHeroOrganAlpha;
u8 gGdfHeroFromMalon = false; // the fight was chosen from Malon's menu (GanondorfTravelMalon.cpp): won, back to her
void Player_DrawGameplay(PlayState* play, Player* this_, s32 lod, Gfx* cullDList, OverrideLimbDrawOpa overrideLimbDraw);
Actor* BossGanon_HeroIncomingBall(PlayState* play, Actor* hero, f32 range, s32* big);
void BossGanon_Player_HeroIntroSet(PlayState* play, s32 phase);
void PlayAsGanondorf_StartLevitating(void);
void BossGanon_Player_CsStagger(s16 frames);
void BossGanon_Player_StartLightStun(s16 frames);
void BossGanon_Player_StartBallShock(s16 frames);
s32 BossGanon_Player_LightStunned(void);
s32 PlayAsGanondorf_IsLevitating(void);
void PlayAsGanondorf_KnockOutOfAir(void);
void BossGanon_HeroReturnBall(PlayState* play, Actor* ball);
int16_t OTRGetRectDimensionFromLeftEdge(float v);
int16_t OTRGetRectDimensionFromRightEdge(float v);
#include "textures/icon_item_gameover_static/icon_item_gameover_static.h"
}

static void StunGanondorf(PlayState* play, bool light);

namespace {

enum HeroAct : u8 { HA_NONE, HA_BOW, HA_BOMB, HA_DIN, HA_NAYRU, HA_DRINK, HA_RUSH, HA_BEAM, HA_HOOK };

#define HERO_ARROWS 8

struct HeroState {
    u8 act = HA_NONE;
    s16 t = 0;
    s16 arrow = ARROW_LIGHT;
    s8 potions = 2;
    bool fairy = true;
    bool nayruUsed = false;
    s16 nayru = 0;     // frames of Nayru's Love left
    s16 cooldown = 90; // to the next bow or bomb
    s16 dinCd = 200;
    s16 jumpCd = 60;
    s16 spin = 0;      // frames into a held spin attack
    s16 fallenT = 0;
    u8 maxHealth = 48;
    Actor* bomb = nullptr;
    Actor* arrows[HERO_ARROWS] = {};
    s32 arrowNext = 0;
    Actor* din = nullptr;
    // Tennis
    Actor* swingBall = nullptr; // the light ball he's swinging at
    bool swingGood = false;     // and whether he hits it
    bool spinForBall = false;   // charging a spin attack for Ganondorf's Big Magic
    bool spinGood = false;
    s16 spinReflectT = 0;       // frames his released spin sends Big Magic back
    f32 bigDist = 9999.0f;      // the nearest Big Magic coming at him
    // The classic rules
    s16 stunT = 0;      // frames Ganondorf lies stunned, open to the sword
    s16 shockT = 0;     // frames Ganondorf hangs shocked by his own light, open to a Light Arrow
    u32 seenFrame = 0;  // the last frame he fought (he's here)
    bool engaged = false;
    s16 strafe = 0;     // his drift along the edge
    s16 closeT = 0;     // frames Ganondorf has been right on him
    // His own arts: the four-fold thrust, the Master Sword's beam, the Longshot up to Ganondorf
    s16 specialCd = 240;
    u8 melee = 0;       // up close: 0 coming in, 1 his combo, 2 stepping round
    s16 meleeT = 0, combo = 0;
    s16 hurtT = 0;      // frames he flashes red, struck (Dark Link's dodges make him untouchable too, but unhurt)
    Vec3f safe = {};    // the last floor he stood on (he's put back there if he ever falls off the arena)
    bool safeOk = false;
    Vec3f from = {}, to = {}; // a thrust's line
    bool struck = false;
    s16 lunge = 0;
    // the beam: where it starts, its way, how far it's reached, how wide it is
    Vec3f beamFrom = {};
    s16 beamYaw = 0, beamPitch = 0;
    f32 beamDist = 0.0f, beamMax = 0.0f, beamScale = 0.0f, beamRoll = 0.0f;
    bool beamOn = false;
    // the Longshot: its tip, and whether it's hooked in him
    Vec3f tip = {};
    bool hookOut = false, hooked = false;
    f32 fallVel = 0.0f;
};
HeroState sH;

// ---- Phase 2's turn: from his Game Over to the Light arena, in time with the author's intro track ----
// (seconds from the light breaking through, "0": the music's first beat; the fight starts as its loop does, at 22)
#define TURN_PRE 50 // frames of Game Over before the light (2.5 s)
struct Turn {
    bool on = false;
    s32 f = 0;          // frames since it began
    f32 sec = -99.0f;   // where it is (the music's own time once it plays)
    s16 cam = 0;
    s16 medal = -1;     // the last medallion taken in
    bool woke = false, stood = false, changed = false, entered = false, arrived = false, title = false;
    bool held = false;  // Ganondorf held, in the arena, till the fight
    f32 arriveSec = 0.0f;
    f32 floorY = 0.0f;
    s16 flash = 0;      // frames of a white flash
    s16 quake = -1;
    u16 shimmer = 0;
};
Turn sTurn;
bool sLightHero = false; // the Hero is the Legendary Hero: phase 2

// The six Sages' medallions, in the order he takes them in, and their colours
const s16 sMedalGid[6] = { GID_MEDALLION_LIGHT, GID_MEDALLION_FOREST, GID_MEDALLION_FIRE,
                           GID_MEDALLION_WATER, GID_MEDALLION_SHADOW, GID_MEDALLION_SPIRIT };
const Color_RGB8 sMedalColor[6] = { { 255, 255, 150 }, { 60, 255, 60 },  { 255, 80, 30 },
                                    { 60, 120, 255 },  { 180, 60, 255 }, { 255, 150, 40 } };
#define MEDAL_START 3.0f  // the first one
#define MEDAL_EVERY 1.8f  // one after another
#define MEDAL_FALL 1.3f   // from above him into his chest

#define ANIM(name) ((LinkAnimationHeader*)(void*)(name))

bool HeroOn() {
    return CVarGetInteger(CVAR_ENHANCEMENT("PlayAsGanondorf.Enabled"), 1) &&
           CVarGetInteger(CVAR_ENHANCEMENT("PlayAsGanondorf.VillainLink"), 1) &&
           CVarGetInteger(CVAR_ENHANCEMENT("PlayAsGanondorf.HeroBoss"), 1);
}

s32 Tune(const char* key, f32 def, s32 lo, s32 hi) {
    return CLAMP((s32)GdfTune(key, def), lo, hi);
}

bool Classic() {
    return Tune("hero.classic", 1.0f, 0, 1) != 0;
}

// Ganondorf aloft and not stunned: the Hero keeps to the edge, and nothing of his touches him but the rally and the
// Light Arrow
bool GanondorfAloft() {
    PlayState* play = gPlayState;
    bool aloft = PlayAsGanondorf_IsLevitating();

    if (!aloft && (play != nullptr)) {
        // (also floating down, or anywhere well off the floor)
        Player* player = GET_PLAYER(play);
        aloft = !(player->actor.bgCheckFlags & BGCHECKFLAG_GROUND) &&
                (player->actor.world.pos.y - player->actor.floorHeight > GdfTune("hero.aloft_height", 45.0f));
    }
    return Classic() && aloft && (sH.stunT == 0);
}

// (still there, and still the kind of thing it was: a gone actor's memory can be taken by a new one)
bool ActorStillThere(PlayState* play, Actor* a, s32 cat, s16 id = -1) {
    if (a == nullptr) {
        return false;
    }
    for (Actor* it = play->actorCtx.actorLists[cat].head; it != nullptr; it = it->next) {
        if (it == a) {
            return (it->update != nullptr) && ((id < 0) || (it->id == id));
        }
    }
    return false;
}

void Anim(PlayState* play, Player* hero, const char* anim, bool loop, f32 morph = -6.0f) {
    LinkAnimationHeader* a = ANIM(anim);
    LinkAnimation_Change(play, &hero->skelAnime, a, 1.0f, 0.0f, (f32)Animation_GetLastFrame(a),
                         (u8)(loop ? ANIMMODE_LOOP : ANIMMODE_ONCE), morph);
}

void Sparkles(PlayState* play, Vec3f* at, s32 count, u8 r, u8 g, u8 b) {
    static Vec3f accel = { 0.0f, 0.0f, 0.0f };
    Color_RGBA8 prim = { 255, 255, 255, 255 };
    Color_RGBA8 env = { r, g, b, 0 };

    for (s32 i = 0; i < count; i++) {
        Vec3f pos = { at->x + Rand_CenteredFloat(50.0f), at->y + Rand_ZeroFloat(70.0f), at->z + Rand_CenteredFloat(50.0f) };
        Vec3f vel = { 0.0f, 1.0f + Rand_ZeroFloat(1.5f), 0.0f };
        EffectSsKiraKira_SpawnDispersed(play, &pos, &vel, &accel, &prim, &env, 1200, 16);
    }
}

// The way he faces: to Ganondorf
void FaceFoe(Player* hero) {
    Math_SmoothStepToS(&hero->actor.shape.rot.y, hero->actor.yawTowardsPlayer, 2, 0x1800, 0x100);
    hero->actor.world.rot.y = hero->yaw = hero->actor.shape.rot.y;
}

Vec3f AheadOf(Player* hero, f32 up, f32 ahead) {
    s16 yaw = hero->actor.shape.rot.y;
    return { hero->actor.world.pos.x + Math_SinS(yaw) * ahead, hero->actor.world.pos.y + up,
             hero->actor.world.pos.z + Math_CosS(yaw) * ahead };
}

void StartAct(PlayState* play, Player* hero, u8 act) {
    sH.act = act;
    sH.t = 0;
    sH.spin = 0;
    hero->meleeWeaponState = 0;
    hero->linearVelocity = 0.0f;
    hero->stateFlags3 |= PLAYER_STATE3_PAUSE_ACTION_FUNC;
}

void EndAct(PlayState* play, Player* hero) {
    if (ActorStillThere(play, sH.bomb, ACTORCAT_EXPLOSIVE, ACTOR_EN_BOM) && (GET_PLAYER(play)->heldActor != sH.bomb)) {
        sH.bomb->velocity.y = 2.0f; // (dropped where he stands, still lit)
    }
    sH.bomb = nullptr;
    if ((sH.act == HA_RUSH) || (sH.act == HA_BEAM) || (sH.act == HA_HOOK)) {
        sH.specialCd = (s16)((f32)Tune("hero.special_wait", 360.0f, 30, 5000) + Rand_ZeroFloat(120.0f));
    }
    sH.hookOut = sH.hooked = false;
    sH.act = HA_NONE;
    hero->stateFlags3 &= ~PLAYER_STATE3_PAUSE_ACTION_FUNC;
    hero->itemAction = PLAYER_IA_SWORD_MASTER;
    hero->heldItemAction = PLAYER_IA_SWORD_MASTER;
    Player_SetModelGroup(hero, PLAYER_MODELGROUP_SWORD_AND_SHIELD);
    play->func_11D54(hero, play); // (back to standing ready)
    sH.cooldown = (s16)((f32)Tune("hero.item_wait", 100.0f, 10, 2000) + Rand_ZeroFloat(80.0f));
}

void ShootArrow(PlayState* play, Player* hero) {
    Player* player = GET_PLAYER(play);
    Vec3f from = AheadOf(hero, 52.0f, 22.0f);
    Vec3f to = player->actor.world.pos;
    f32 dx, dy, dz, dxz;
    EnArrow* arrow;

    to.y += 60.0f;
    dx = to.x - from.x;
    dy = to.y - from.y;
    dz = to.z - from.z;
    dxz = sqrtf(SQ(dx) + SQ(dz));
    player->unk_A73 = 4; // (an arrow only leaves the bow while the player has just shot one: see EnArrow_Shoot)
    arrow = (EnArrow*)Actor_Spawn(&play->actorCtx, play, ACTOR_EN_ARROW, from.x, from.y, from.z,
                                  RADF_TO_BINANG(Math_FAtan2F(-dy, dxz)), RADF_TO_BINANG(Math_FAtan2F(dx, dz)), 0,
                                  sH.arrow);
    if (arrow == nullptr) {
        return;
    }
    // His: it hurts Ganondorf, not the enemies
    arrow->collider.base.atFlags = AT_ON | AT_TYPE_ENEMY;
    arrow->collider.info.toucher.damage = (u8)Tune("hero.arrow_damage", 12.0f, 0, 255);
    switch (sH.arrow) {
        case ARROW_FIRE:
            arrow->collider.info.toucher.effect = HIT_SPECIAL_EFFECT_FIRE;
            break;
        case ARROW_ICE:
            arrow->collider.info.toucher.effect =
                Tune("hero.ice_freezes", 1.0f, 0, 1) ? HIT_SPECIAL_EFFECT_ICE : HIT_SPECIAL_EFFECT_NONE;
            break;
        default:
            arrow->collider.info.toucher.effect = HIT_SPECIAL_EFFECT_KNOCKBACK;
            arrow->collider.info.toucher.damage = (u8)Tune("hero.light_arrow_damage", 16.0f, 0, 255);
            break;
    }
    sH.arrows[sH.arrowNext] = &arrow->actor;
    sH.arrowNext = (sH.arrowNext + 1) % HERO_ARROWS;
}

// Is there floor there (not far below where he stands)? The Light arena's edge is open: nothing he does may carry him
// over it
bool FloorAt(PlayState* play, Vec3f at, f32 fromY) {
    CollisionPoly* poly;
    s32 bgId;
    f32 floorY;

    at.y = fromY + 50.0f;
    floorY = BgCheck_EntityRaycastFloor3(&play->colCtx, &poly, &bgId, &at);
    return (floorY > (BGCHECK_Y_MIN + 1.0f)) && (floorY > fromY - GdfTune("hero.max_drop", 120.0f));
}

// Ganondorf's chest (Link, under him, is where he is)
Vec3f GanonChest(PlayState* play) {
    Vec3f at = GET_PLAYER(play)->actor.world.pos;

    at.y += GdfTune("hero.ganon_chest", 70.0f);
    return at;
}

// One of his own arts strikes Ganondorf: a hit he feels even in the air (no stun). Only that hit: its damage, his
// flinch, nothing knocked out of the air and nothing else let through. His cape held up (R) turns it aside if it comes
// at him from the front (true: it struck)
bool StrikeGanondorf(PlayState* play, Player* hero, const char* dmgKey, f32 dmgDef) {
    Player* player = GET_PLAYER(play);
    Vec3f at = GanonChest(play);
    s16 from = (s16)(Math_Vec3f_Yaw(&player->actor.world.pos, &hero->actor.world.pos) - player->actor.shape.rot.y);

    if (PlayAsGanondorf_IsCapeShielding() && (ABS(from) < (s16)Tune("hero.cape_front", 16384.0f, 0, 32767))) {
        EffectSsHitMark_SpawnFixedScale(play, 1, &at);
        Audio_PlayActorSound2(&player->actor, NA_SE_IT_SHIELD_REFLECT_SW);
        return false;
    }
    if (player->invincibilityTimer <= 0) {
        Player_InflictDamage(play, -(s32)Tune(dmgKey, dmgDef, 0, 255));
        player->invincibilityTimer = (s8)Tune("hero.art_flinch", 20.0f, 1, 100); // (his flinch: z_boss_ganon.c sees it)
    }
    EffectSsHitMark_SpawnFixedScale(play, 0, &at);
    Audio_PlayActorSound2(&player->actor, NA_SE_IT_SWORD_STRIKE);
    return true;
}

// On the floor under him (or where he is, if there's none)
void ToFloor(PlayState* play, Player* hero) {
    Vec3f probe = hero->actor.world.pos;
    CollisionPoly* poly;
    s32 bgId;
    f32 floorY;

    probe.y += 60.0f;
    floorY = BgCheck_EntityRaycastFloor3(&play->colCtx, &poly, &bgId, &probe);
    if (floorY > (BGCHECK_Y_MIN + 1.0f)) {
        hero->actor.world.pos.y = floorY;
        hero->actor.velocity.y = 0.0f;
    }
}

// Not through a wall: as far along the way as the room allows
Vec3f ClampToRoom(PlayState* play, Vec3f from, Vec3f to) {
    Vec3f a = from;
    Vec3f b = to;
    Vec3f hit;
    CollisionPoly* poly;
    s32 bgId;

    a.y += 40.0f;
    b.y += 40.0f;
    if (BgCheck_EntityLineTest1(&play->colCtx, &a, &b, &hit, &poly, true, false, false, true, &bgId)) {
        f32 dx = hit.x - from.x;
        f32 dz = hit.z - from.z;
        f32 l = sqrtf(SQ(dx) + SQ(dz));
        f32 back = (l > 30.0f) ? (l - 30.0f) / l : 0.0f;

        to.x = from.x + dx * back;
        to.z = from.z + dz * back;
    }
    return to;
}

// The four-fold thrust: four lunges in a blink, each right through where Ganondorf stands and out the other side,
// criss-crossing the room, his sword thrust out ahead of him
void RunRush(PlayState* play, Player* hero, s16 t) {
    s16 len = (s16)Tune("hero.rush_lunge_frames", 14.0f, 6, 60);
    s16 i = t / len;
    s16 k = t % len;
    s16 dash = (s16)Tune("hero.rush_dash_frames", 5.0f, 2, 30);

    if (i >= (s16)Tune("hero.rush_count", 4.0f, 1, 8)) {
        EndAct(play, hero);
        return;
    }
    if (k == 0) {
        // Through him and on, at a new angle each time
        Vec3f foe = GET_PLAYER(play)->actor.world.pos;
        s16 yaw = Math_Vec3f_Yaw(&hero->actor.world.pos, &foe) + (s16)Rand_CenteredFloat(0x1800);
        f32 past = GdfTune("hero.rush_past", 140.0f);

        sH.from = hero->actor.world.pos;
        sH.to = foe;
        sH.to.x += Math_SinS(yaw) * past;
        sH.to.z += Math_CosS(yaw) * past;
        sH.to = ClampToRoom(play, sH.from, sH.to);
        // (not over the edge: shortened until there's floor where it ends)
        for (s32 n = 0; (n < 8) && !FloorAt(play, sH.to, sH.from.y); n++) {
            sH.to.x = sH.from.x + (sH.to.x - sH.from.x) * 0.7f;
            sH.to.z = sH.from.z + (sH.to.z - sH.from.z) * 0.7f;
        }
        sH.struck = false;
        hero->actor.shape.rot.y = hero->actor.world.rot.y = hero->yaw = yaw;
        Anim(play, hero, gPlayerAnim_link_fighter_pierce_kiru, false, -2.0f);
        Audio_PlayActorSound2(&hero->actor, NA_SE_IT_SWORD_SWING_HARD);
        Audio_PlayActorSound2(&hero->actor, (i == 0) ? NA_SE_VO_LI_SWORD_L : NA_SE_VO_LI_SWORD_N);
    }
    if (k <= dash) {
        f32 u = (f32)k / dash;
        Vec3f was = hero->actor.world.pos;
        Vec3f at = was;

        hero->actor.world.pos.x = sH.from.x + (sH.to.x - sH.from.x) * u;
        hero->actor.world.pos.z = sH.from.z + (sH.to.z - sH.from.z) * u;
        ToFloor(play, hero);
        // (a streak of light behind him)
        at.y += 40.0f;
        Sparkles(play, &at, 2, 255, 255, 170);
        // Through him: struck, once each lunge
        if (!sH.struck) {
            Vec3f foe = GET_PLAYER(play)->actor.world.pos;
            f32 ax = hero->actor.world.pos.x - was.x;
            f32 az = hero->actor.world.pos.z - was.z;
            f32 l2 = SQ(ax) + SQ(az);
            f32 v = (l2 > 0.01f) ? CLAMP(((foe.x - was.x) * ax + (foe.z - was.z) * az) / l2, 0.0f, 1.0f) : 0.0f;
            f32 dx = was.x + ax * v - foe.x;
            f32 dz = was.z + az * v - foe.z;

            if ((SQ(dx) + SQ(dz)) < SQ(GdfTune("hero.rush_reach", 60.0f))) {
                sH.struck = true;
                StrikeGanondorf(play, hero, "hero.rush_damage", 4.0f);
            }
        }
    }
}

// The Master Sword's beam: the blade raised and charged with light, then a beam of it straight at Ganondorf (Koume's
// beam, in the Light Arrow's gold). His cape held up (R) turns it aside; otherwise it strikes him, even in the air
void RunBeam(PlayState* play, Player* hero, s16 t) {
    s16 charge = (s16)Tune("hero.beam_charge", 24.0f, 4, 120);

    if (t == 0) {
        Anim(play, hero, gPlayerAnim_link_fighter_power_kiru_start, false);
        Audio_PlayActorSound2(&hero->actor, NA_SE_IT_SWORD_CHARGE);
    }
    if (t < charge) {
        Vec3f at = AheadOf(hero, 95.0f, 10.0f);

        Sparkles(play, &at, 1, 255, 230, 120);
        return;
    }
    if (t == charge) {
        Vec3f foe = GanonChest(play);
        f32 dx, dy, dz;

        Anim(play, hero, gPlayerAnim_link_fighter_Lpower_jump_kiru_end, false, -2.0f);
        sH.beamFrom = AheadOf(hero, 55.0f, 30.0f);
        dx = foe.x - sH.beamFrom.x;
        dy = foe.y - sH.beamFrom.y;
        dz = foe.z - sH.beamFrom.z;
        sH.beamYaw = RADF_TO_BINANG(Math_FAtan2F(dx, dz));
        sH.beamPitch = RADF_TO_BINANG(Math_FAtan2F(-dy, sqrtf(SQ(dx) + SQ(dz))));
        sH.beamMax = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));
        sH.beamDist = 0.0f;
        sH.beamScale = GdfTune("hero.beam_width", 0.01f);
        sH.beamOn = true;
        sH.struck = false;
        Audio_PlayActorSound2(&hero->actor, NA_SE_EN_TWINROBA_SHOOT_FIRE);
        Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_SWORD_L);
    }
    if (sH.beamOn) {
        sH.beamRoll += -0.3f;
        if (!sH.struck) {
            sH.beamDist = MIN(sH.beamDist + GdfTune("hero.beam_speed", 70.0f), sH.beamMax);
            Audio_PlayActorSound2(&hero->actor, NA_SE_EN_TWINROBA_MS_FIRE - SFX_FLAG);
            if (sH.beamDist >= sH.beamMax) {
                // It reaches where he was: still there, it strikes (or his cape turns it)
                Player* player = GET_PLAYER(play);
                Vec3f end = sH.beamFrom;
                Vec3f foe = GanonChest(play);
                f32 cp = Math_CosS(sH.beamPitch);

                end.x += Math_SinS(sH.beamYaw) * cp * sH.beamDist;
                end.y -= Math_SinS(sH.beamPitch) * sH.beamDist;
                end.z += Math_CosS(sH.beamYaw) * cp * sH.beamDist;
                sH.struck = true;
                if (Math_Vec3f_DistXYZ(&end, &foe) < GdfTune("hero.beam_hit_radius", 70.0f)) {
                    if (PlayAsGanondorf_IsCapeShielding()) {
                        EffectSsHitMark_SpawnFixedScale(play, 1, &end);
                        Audio_PlayActorSound2(&player->actor, NA_SE_IT_SHIELD_REFLECT_MG);
                        Sparkles(play, &end, 10, 255, 230, 120);
                    } else {
                        StrikeGanondorf(play, hero, "hero.beam_damage", 12.0f);
                        Audio_PlayActorSound2(&player->actor, NA_SE_IT_EXPLOSION_LIGHT);
                        Sparkles(play, &end, 14, 255, 255, 170);
                    }
                } else {
                    // Missed: on to the wall
                    sH.beamMax = GdfTune("hero.beam_length", 1400.0f);
                    sH.struck = false;
                    sH.beamDist += 1.0f;
                    if (sH.beamDist >= sH.beamMax) {
                        sH.struck = true;
                    }
                }
            }
        } else {
            Math_ApproachF(&sH.beamScale, 0.0f, 1.0f, 0.0008f);
            if (sH.beamScale <= 0.0f) {
                sH.beamOn = false;
            }
        }
        return;
    }
    if (t > charge + 30) {
        EndAct(play, hero);
    }
}

// The Longshot: hooked into Ganondorf where he floats, it pulls him up to him; one slash, and down he drops
void RunHook(PlayState* play, Player* hero, s16 t) {
    Vec3f foe = GanonChest(play);
    Vec3f hand = (hero->unk_3C8.y != 0.0f) ? hero->unk_3C8 : AheadOf(hero, 45.0f, 15.0f);

    if (t == 0) {
        hero->itemAction = hero->heldItemAction = PLAYER_IA_LONGSHOT;
        Player_SetModelGroup(hero, PLAYER_MODELGROUP_HOOKSHOT);
        Anim(play, hero, gPlayerAnim_link_hook_shot_ready, false);
        Audio_PlayActorSound2(&hero->actor, NA_SE_IT_HOOKSHOT_READY);
        sH.hookOut = sH.hooked = false;
        sH.fallVel = 0.0f;
        sH.struck = false;
        sH.lunge = 0;
        return;
    }
    if (t < 12) {
        return;
    }
    if (t == 12) {
        sH.tip = hand;
        sH.hookOut = true;
        Audio_PlayActorSound2(&hero->actor, NA_SE_IT_HOOKSHOT_CHAIN);
    }
    if (!sH.hooked && !sH.struck && (sH.lunge == 0)) {
        // Out it flies (true to him: he can't dodge a Longshot so close)
        f32 d = Math_Vec3f_DistXYZ(&sH.tip, &foe);
        f32 step = GdfTune("hero.hook_speed", 66.0f);

        Audio_PlayActorSound2(&hero->actor, NA_SE_IT_HOOKSHOT_CHAIN - SFX_FLAG);
        if (d <= step) {
            sH.tip = foe;
            sH.hooked = true;
            Audio_PlayActorSound2(&GET_PLAYER(play)->actor, NA_SE_IT_HOOKSHOT_STICK_OBJ);
            Anim(play, hero, gPlayerAnim_link_hook_fly_start, false);
        } else {
            sH.tip.x += (foe.x - sH.tip.x) / d * step;
            sH.tip.y += (foe.y - sH.tip.y) / d * step;
            sH.tip.z += (foe.z - sH.tip.z) / d * step;
        }
        if (t > 40) {
            EndAct(play, hero); // (out of reach)
            sH.hookOut = false;
        }
        return;
    }
    if (sH.hooked) {
        // Pulled up along the chain to him
        Vec3f pos = hero->actor.world.pos;
        f32 dx = foe.x - pos.x;
        f32 dy = (foe.y - 45.0f) - pos.y;
        f32 dz = foe.z - pos.z;
        f32 d = sqrtf(SQ(dx) + SQ(dy) + SQ(dz));
        f32 step = GdfTune("hero.hook_pull", 26.0f);

        sH.tip = foe;
        hero->actor.velocity.y = 0.0f;
        Audio_PlayActorSound2(&hero->actor, NA_SE_IT_HOOKSHOT_RECEIVE - SFX_FLAG);
        if (d > GdfTune("hero.hook_slash_range", 60.0f)) {
            hero->actor.world.pos.x += dx / d * MIN(step, d);
            hero->actor.world.pos.y += dy / d * MIN(step, d);
            hero->actor.world.pos.z += dz / d * MIN(step, d);
            return;
        }
        // In reach: one slash
        sH.hooked = false;
        sH.hookOut = false;
        sH.struck = true;
        hero->itemAction = hero->heldItemAction = PLAYER_IA_SWORD_MASTER;
        Player_SetModelGroup(hero, PLAYER_MODELGROUP_SWORD_AND_SHIELD);
        Anim(play, hero, gPlayerAnim_link_fighter_Lpower_jump_kiru_hit, false, -2.0f);
        Audio_PlayActorSound2(&hero->actor, NA_SE_IT_SWORD_SWING_HARD);
        Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_SWORD_L);
        StrikeGanondorf(play, hero, "hero.hook_damage", 8.0f);
        sH.fallVel = 2.0f;
        sH.lunge = 2; // (falling)
        return;
    }
    if (sH.lunge == 2) {
        // Down he drops, and lands
        Vec3f probe = hero->actor.world.pos;
        CollisionPoly* poly;
        s32 bgId;
        f32 floorY;

        probe.y += 10.0f;
        floorY = BgCheck_EntityRaycastFloor3(&play->colCtx, &poly, &bgId, &probe);
        sH.fallVel = MAX(sH.fallVel - 1.6f, -30.0f);
        hero->actor.world.pos.y += sH.fallVel;
        hero->actor.velocity.y = 0.0f;
        if ((floorY > (BGCHECK_Y_MIN + 1.0f)) && (hero->actor.world.pos.y <= floorY)) {
            hero->actor.world.pos.y = floorY;
            Audio_PlayActorSound2(&hero->actor, NA_SE_PL_LAND);
            Anim(play, hero, gPlayerAnim_link_fighter_jump_kiru_finsh_end, false, -2.0f);
            sH.lunge = 3;
            sH.beamRoll = 0.0f; // (frames since he landed)
        } else if (sH.t > 200) {
            EndAct(play, hero); // (no floor under him: let the game take him)
        }
        return;
    }
    // Landed: a moment, then on
    sH.beamRoll += 1.0f;
    if (sH.beamRoll > 14.0f) {
        EndAct(play, hero);
    }
}

void RunAct(PlayState* play, Player* hero, Input* input) {
    Player* player = GET_PLAYER(play);
    s16 t = sH.t++;

    hero->stateFlags3 |= PLAYER_STATE3_PAUSE_ACTION_FUNC;
    hero->linearVelocity = 0.0f;
    input->cur.button = input->press.button = input->rel.button = 0;
    input->cur.stick_x = input->cur.stick_y = input->rel.stick_x = input->rel.stick_y = 0;
    FaceFoe(hero);
    LinkAnimation_Update(play, &hero->skelAnime);

    switch (sH.act) {
        case HA_BOW:
            if (t == 0) {
                static const s16 kinds[] = { ARROW_FIRE, ARROW_ICE, ARROW_LIGHT };
                // (at Ganondorf in the air only the Light Arrow will do)
                sH.arrow = (Classic() && (PlayAsGanondorf_IsLevitating() || (sH.shockT > 0))) ? ARROW_LIGHT
                                                                        : kinds[(s32)Rand_ZeroFloat(2.99f)];
                hero->itemAction = hero->heldItemAction = PLAYER_IA_BOW_LIGHT;
                Player_SetModelGroup(hero, PLAYER_MODELGROUP_BOW_SLINGSHOT);
                Anim(play, hero, gPlayerAnim_link_bow_bow_ready, false);
                Audio_PlayActorSound2(&hero->actor, NA_SE_IT_BOW_DRAW);
            } else if (t == 18) {
                ShootArrow(play, hero);
                Audio_PlayActorSound2(&hero->actor, NA_SE_IT_MAGIC_ARROW_SHOT);
                Anim(play, hero, gPlayerAnim_link_bow_bow_shoot_next, false, -2.0f);
            } else if (t == 32) {
                Anim(play, hero, gPlayerAnim_link_bow_bow_shoot_end, false);
            } else if (t >= 46) {
                EndAct(play, hero);
            }
            break;

        case HA_BOMB:
            if (t == 0) {
                hero->itemAction = hero->heldItemAction = PLAYER_IA_BOMB;
                Player_SetModelGroup(hero, PLAYER_MODELGROUP_EXPLOSIVES);
                Anim(play, hero, gPlayerAnim_link_normal_light_bom, false);
            } else if (t == 8) {
                Vec3f at = AheadOf(hero, 75.0f, 6.0f);
                EnBom* bomb = (EnBom*)Actor_Spawn(&play->actorCtx, play, ACTOR_EN_BOM, at.x, at.y, at.z, 0,
                                                  hero->actor.shape.rot.y, 0, BOMB_BODY);
                if (bomb != nullptr) {
                    bomb->timer = (s16)Tune("hero.bomb_fuse", 45.0f, 8, 70);
                    sH.bomb = &bomb->actor;
                }
            }
            if ((sH.bomb != nullptr) && (!ActorStillThere(play, sH.bomb, ACTORCAT_EXPLOSIVE, ACTOR_EN_BOM) ||
                                         (player->heldActor == sH.bomb))) {
                sH.bomb = nullptr; // (gone, or Ganondorf took it from him)
            }
            if ((sH.bomb != nullptr) && (t < 24)) {
                // Held up over his head
                sH.bomb->world.pos = AheadOf(hero, 75.0f, 6.0f);
                sH.bomb->velocity.y = 0.0f;
                sH.bomb->speedXZ = 0.0f;
            }
            if (t == 20) {
                Anim(play, hero, gPlayerAnim_link_normal_throw_free, false);
            } else if (t == 24) {
                if (sH.bomb != nullptr) {
                    sH.bomb->world.rot.y = hero->actor.shape.rot.y;
                    sH.bomb->speedXZ = CLAMP(hero->actor.xzDistToPlayer / 20.0f, 5.0f, 16.0f);
                    sH.bomb->velocity.y = 6.0f;
                    sH.bomb = nullptr;
                }
                Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_SWORD_N);
                Audio_PlayActorSound2(&hero->actor, NA_SE_PL_THROW);
            } else if (t >= 40) {
                EndAct(play, hero);
            }
            break;

        case HA_DIN:
            if (t == 0) {
                hero->itemAction = hero->heldItemAction = PLAYER_IA_NONE;
                Player_SetModelGroup(hero, PLAYER_MODELGROUP_DEFAULT);
                Anim(play, hero, gPlayerAnim_link_magic_honoo1, false);
                Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_SWORD_L);
            } else if (t == 12) {
                MagicFire* fire = (MagicFire*)Actor_SpawnAsChild(&play->actorCtx, &hero->actor, play,
                                                                 ACTOR_MAGIC_FIRE, hero->actor.world.pos.x,
                                                                 hero->actor.world.pos.y, hero->actor.world.pos.z, 0,
                                                                 0, 0, 0);
                if (fire != nullptr) {
                    fire->collider.base.atFlags = AT_ON | AT_TYPE_ENEMY;
                    fire->collider.info.toucher.effect = HIT_SPECIAL_EFFECT_FIRE;
                    sH.din = &fire->actor;
                }
                Anim(play, hero, gPlayerAnim_link_magic_honoo2, true);
            } else if (t == 54) {
                Anim(play, hero, gPlayerAnim_link_magic_honoo3, false);
            } else if (t >= 72) {
                sH.dinCd = (s16)Tune("hero.din_wait", 900.0f, 30, 5000);
                EndAct(play, hero);
            }
            break;

        case HA_NAYRU:
            if (t == 0) {
                hero->itemAction = hero->heldItemAction = PLAYER_IA_NONE;
                Player_SetModelGroup(hero, PLAYER_MODELGROUP_DEFAULT);
                Anim(play, hero, gPlayerAnim_link_magic_tamashii1, false);
            } else if (t == 14) {
                sH.nayru = (s16)Tune("hero.nayru_frames", 600.0f, 20, 30000);
                sH.nayruUsed = true;
                Audio_PlayActorSound2(&hero->actor, NA_SE_PL_MAGIC_SOUL_FLASH);
                Anim(play, hero, gPlayerAnim_link_magic_tamashii2, true);
            } else if (t == 40) {
                Anim(play, hero, gPlayerAnim_link_magic_tamashii3, false);
            } else if (t >= 56) {
                EndAct(play, hero);
            }
            break;

        case HA_RUSH:
            RunRush(play, hero, t);
            break;

        case HA_BEAM:
            RunBeam(play, hero, t);
            break;

        case HA_HOOK:
            RunHook(play, hero, t);
            break;

        case HA_DRINK:
            if (t == 0) {
                hero->itemAction = hero->heldItemAction = PLAYER_IA_BOTTLE_POTION_RED;
                Player_SetModelGroup(hero, PLAYER_MODELGROUP_BOTTLE);
                Anim(play, hero, gPlayerAnim_link_bottle_drink_demo_start, false);
            } else if (t == 18) {
                Anim(play, hero, gPlayerAnim_link_bottle_drink_demo_wait, true);
                Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_DRINK);
            } else if (t == 50) {
                s32 heal = (sH.maxHealth * Tune("hero.potion_heal_percent", 50.0f, 0, 100)) / 100;
                Vec3f at = hero->actor.world.pos;

                hero->actor.colChkInfo.health = (u8)MIN(sH.maxHealth, hero->actor.colChkInfo.health + heal);
                sH.potions--;
                Audio_PlayActorSound2(&hero->actor, NA_SE_SY_HP_RECOVER);
                Sparkles(play, &at, 10, 255, 60, 60);
                Anim(play, hero, gPlayerAnim_link_bottle_drink_demo_end, false);
            } else if (t >= 70) {
                EndAct(play, hero);
            }
            break;
    }
}

// The stick, from a way in the world to his controller's (camera-relative, as Dark Link's)
void SetStick(PlayState* play, Input* input, s16 worldYaw, f32 tilt) {
    s16 rel = Play_GetCamera(play, 0)->camDir.y - worldYaw;

    input->cur.stick_x = (s8)(tilt * Math_SinS(rel));
    input->cur.stick_y = (s8)(tilt * Math_CosS(rel));
    PadUtils_UpdateRelXY(input);
    if (CVarGetInteger(CVAR_ENHANCEMENT("MirroredWorld"), 0)) {
        input->rel.stick_x = (s8)-input->rel.stick_x;
    }
}

// The stick that way, unless that way is over the edge (then he holds where he is)
void SafeStick(PlayState* play, Input* input, Player* hero, s16 worldYaw, f32 tilt) {
    Vec3f ahead = hero->actor.world.pos;
    f32 look = GdfTune("hero.edge_look", 90.0f);

    ahead.x += Math_SinS(worldYaw) * look;
    ahead.z += Math_CosS(worldYaw) * look;
    if (FloorAt(play, ahead, hero->actor.world.pos.y)) {
        SetStick(play, input, worldYaw, tilt);
    } else {
        input->cur.stick_x = input->cur.stick_y = 0;
        PadUtils_UpdateRelXY(input);
    }
}

// Spin attacks and jump attacks, on top of Dark Link's fencing
void SwordArts(PlayState* play, Player* hero, Input* input, bool ready) {
    if (sH.spin > 0) {
        s16 hold = (s16)Tune("hero.spin_hold", 34.0f, 12, 120);

        sH.spin++;
        input->cur.stick_x = input->cur.stick_y = 0;
        PadUtils_UpdateRelXY(input);
        // (charged for the Big Magic: let go as it comes in)
        bool keep = sH.spinForBall ? ((sH.bigDist > GdfTune("hero.spin_release_range", 170.0f)) && (sH.spin < 80))
                                   : (sH.spin < hold);
        if (keep) {
            input->cur.button = BTN_B | BTN_Z;
            input->press.button = 0;
            input->rel.button = 0;
            input->prev.button = BTN_B | BTN_Z;
        } else {
            input->cur.button = BTN_Z;
            input->press.button = 0;
            input->rel.button = BTN_B; // let go: the spin
            input->prev.button = BTN_Z;
            sH.spin = 0;
            if (sH.spinForBall) {
                sH.spinForBall = false;
                sH.spinReflectT = 14;
                sH.spinGood = Rand_ZeroOne() < GdfTune("hero.tennis_skill", 0.8f);
                Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_SWORD_L);
            }
        }
        return;
    }
    if (!ready) {
        return;
    }
    f32 d = hero->actor.xzDistToPlayer;

    if ((d < 105.0f) && (Rand_ZeroOne() < GdfTune("hero.spin_chance", 0.006f))) {
        sH.spin = 1;
        input->cur.button = BTN_B | BTN_Z;
        input->press.button = BTN_B;
        input->prev.button = BTN_Z;
        return;
    }
    if ((sH.jumpCd == 0) && (d > 130.0f) && (d < 250.0f) && (Rand_ZeroOne() < GdfTune("hero.jump_chance", 0.012f))) {
        sH.jumpCd = (s16)Tune("hero.jump_wait", 150.0f, 10, 3000);
        hero->actor.world.rot.y = hero->actor.shape.rot.y = hero->actor.yawTowardsPlayer;
        input->cur.button = BTN_A | BTN_Z;
        input->press.button = BTN_A;
        input->prev.button = BTN_Z;
        SafeStick(play, input, hero, hero->actor.yawTowardsPlayer, 127.0f);
        Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_SWORD_L);
    }
}

// Ganondorf's magic: his light balls sent back with a slash (and back again, if Ganondorf's cape is up, R, as they
// reach him), his Big Magic with a spin attack. True when it took his controller this frame.
bool Tennis(PlayState* play, Player* hero, Input* input, u8 attacking) {
    s32 big = false;
    Actor* ball;
    f32 d;

    if (!Tune("hero.tennis", 1.0f, 0, 1)) {
        return false;
    }
    // His released spin: every Big Magic close enough goes back
    if (sH.spinReflectT > 0) {
        sH.spinReflectT--;
        for (s32 i = 0; (i < 5) && sH.spinGood; i++) {
            s32 isBig = false;
            Actor* b = BossGanon_HeroIncomingBall(play, &hero->actor, GdfTune("hero.spin_reflect_range", 230.0f), &isBig);

            if ((b == nullptr) || !isBig) {
                break;
            }
            BossGanon_HeroReturnBall(play, b);
        }
    }
    ball = (sH.act == HA_NONE) ? BossGanon_HeroIncomingBall(play, &hero->actor, 900.0f, &big) : nullptr;
    d = (ball != nullptr) ? Math_Vec3f_DistXYZ(&hero->actor.world.pos, &ball->world.pos) : 9999.0f;
    sH.bigDist = ((ball != nullptr) && big) ? d : 9999.0f;
    if ((ball == nullptr) || !attacking || (hero->knockbackType != 0) || (sH.fallenT > 0)) {
        return false;
    }
    if (big) {
        // A spin attack, charged as it comes
        if ((sH.spin == 0) && (d < GdfTune("hero.spin_charge_range", 520.0f)) &&
            (hero->actor.bgCheckFlags & BGCHECKFLAG_GROUND) && (hero->meleeWeaponState == 0)) {
            sH.spin = 1;
            sH.spinForBall = true;
            input->cur.button = BTN_B | BTN_Z;
            input->press.button = BTN_B;
            input->prev.button = BTN_Z;
            return true;
        }
        return false;
    }
    // A light ball: a slash to meet it, and back it goes
    f32 speed = MAX(ball->speedXZ, 10.0f);
    // (how far off it is along the floor, and how high above him: from up there it comes down steeply, and too close
    // under Ganondorf it would pass over his head)
    f32 hd = Math_Vec3f_DistXZ(&hero->actor.world.pos, &ball->world.pos);
    f32 dy = ball->world.pos.y - (hero->actor.world.pos.y + 40.0f);

    if ((sH.swingBall != ball) && (hero->actor.xzDistToPlayer < GdfTune("hero.rally_distance", 380.0f)) &&
        (hd > GdfTune("hero.swing_range", 170.0f)) && (hero->actor.bgCheckFlags & BGCHECKFLAG_GROUND)) {
        // Too close for a rally: he backs away from Ganondorf, facing him, ready, so the ball comes in at a slant he
        // can meet
        hero->actor.shape.rot.y = hero->actor.world.rot.y = hero->yaw = hero->actor.yawTowardsPlayer;
        SafeStick(play, input, hero, (s16)(hero->actor.yawTowardsPlayer + 0x8000), 127.0f);
        input->cur.button = BTN_Z;
        input->press.button = 0;
        return true;
    }
    if ((sH.swingBall != ball) && (hd < MAX(GdfTune("hero.swing_range", 170.0f), speed * 7.0f)) &&
        (dy < GdfTune("hero.swing_height", 160.0f))) {
        sH.swingBall = ball;
        sH.swingGood = Rand_ZeroOne() < GdfTune("hero.tennis_skill", 0.8f);
        sH.spin = 0;
        hero->actor.shape.rot.y = hero->actor.world.rot.y = hero->yaw =
            Math_Vec3f_Yaw(&hero->actor.world.pos, &ball->world.pos);
        input->cur.button = BTN_B;
        input->press.button = BTN_B;
        input->prev.button = 0;
        input->cur.stick_x = input->cur.stick_y = 0;
        PadUtils_UpdateRelXY(input);
        return true;
    }
    if ((sH.swingBall == ball) && sH.swingGood && (hd < MAX(110.0f, speed * 2.5f)) &&
        (fabsf(dy) < GdfTune("hero.swing_height", 160.0f))) {
        BossGanon_HeroReturnBall(play, ball);
        sH.swingBall = nullptr; // (ready for it when it comes back)
        return false;
    }
    // (swinging at it: no bow or bombs until it's dealt with)
    return sH.swingBall == ball;
}

// Ganondorf aloft: away from the middle, out along the edge of the floor, where his bow and his sword's returns do the
// work. (He comes in for the kill when Ganondorf is struck down, and duels him whenever he stands on the floor.)
void KeepToEdge(PlayState* play, Player* hero, Input* input) {
    f32 d = hero->actor.xzDistToPlayer;
    f32 keep = GdfTune("hero.keep_away", 380.0f);
    s16 away = (s16)(hero->actor.yawTowardsPlayer + 0x8000);

    input->cur.button &= (u16) ~(BTN_A | BTN_B);
    input->press.button &= (u16) ~(BTN_A | BTN_B);
    if (sH.spin > 0) {
        return;
    }
    if (d < keep) {
        SafeStick(play, input, hero, away, 127.0f); // back out
    } else {
        // Drifting round the edge, facing him
        if (--sH.strafe <= -90) {
            sH.strafe = 90;
        }
        if (d > keep + 160.0f) {
            input->cur.stick_x = input->cur.stick_y = 0;
            PadUtils_UpdateRelXY(input);
        } else {
            SafeStick(play, input, hero, (s16)(hero->actor.yawTowardsPlayer + ((sH.strafe > 0) ? 0x4000 : -0x4000)), 45.0f);
        }
        input->cur.button |= BTN_Z;
    }
}

// His Light Arrows reaching Ganondorf aloft (whom nothing touches then): struck down
// Where his arrow will be this frame, from where it is: does it reach Ganondorf's body (a column from his feet to his
// head)? (Arrows fly faster than his body is wide, so where it is now isn't enough)
bool ArrowReaches(Actor* a, Player* player) {
    Vec3f from = a->world.pos;
    Vec3f step = a->velocity;
    f32 len2;
    f32 t = 0.0f;
    f32 dx;
    f32 dz;
    f32 y;
    f32 r = GdfTune("hero.arrow_body_radius", 45.0f);

    if ((SQ(step.x) + SQ(step.y) + SQ(step.z)) < 1.0f) {
        f32 cp = Math_CosS(a->world.rot.x);

        step.x = Math_SinS(a->world.rot.y) * cp * a->speedXZ;
        step.y = -Math_SinS(a->world.rot.x) * a->speedXZ;
        step.z = Math_CosS(a->world.rot.y) * cp * a->speedXZ;
    }
    len2 = SQ(step.x) + SQ(step.z);
    if (len2 > 0.0001f) {
        t = ((player->actor.world.pos.x - from.x) * step.x + (player->actor.world.pos.z - from.z) * step.z) / len2;
        t = CLAMP(t, 0.0f, 1.0f);
    }
    dx = from.x + step.x * t - player->actor.world.pos.x;
    dz = from.z + step.z * t - player->actor.world.pos.z;
    y = from.y + step.y * t - player->actor.world.pos.y;
    return (SQ(dx) + SQ(dz) < SQ(r)) && (y > -10.0f) && (y < GdfTune("hero.arrow_body_height", 130.0f));
}

// His arrows at Ganondorf. The cape held up (R) stops every one of them; a Light Arrow stuns him (the classic rules);
// any other arrow, unless he's stunned already, glances off him harmlessly
void LightArrowsReach(PlayState* play) {
    Player* player = GET_PLAYER(play);
    Vec3f chest = player->actor.world.pos;

    chest.y += 60.0f;
    for (Actor*& a : sH.arrows) {
        if ((a == nullptr) || !ActorStillThere(play, a, ACTORCAT_ITEMACTION, ACTOR_EN_ARROW)) {
            a = nullptr;
            continue;
        }
        if (!ArrowReaches(a, player) && (Math_Vec3f_DistXYZ(&a->world.pos, &chest) >= 70.0f)) {
            continue;
        }
        if (PlayAsGanondorf_IsCapeShielding() && (Tune("hero.cape_blocks_arrows", 1.0f, 0, 1) != 0)) {
            // Turned aside by his cape
            Vec3f at = a->world.pos;

            EffectSsHitMark_SpawnFixedScale(play, 1, &at);
            Audio_PlayActorSound2(&player->actor, NA_SE_IT_SHIELD_REFLECT_SW);
            Actor_Kill(a);
            a = nullptr;
            continue;
        }
        if ((a->params != ARROW_LIGHT) && Classic() && (sH.stunT == 0)) {
            // It glances off him: only a stunned Ganondorf can be hurt
            Vec3f at = a->world.pos;

            EffectSsHitMark_SpawnFixedScale(play, 0, &at);
            Audio_PlayActorSound2(&player->actor, NA_SE_IT_SHIELD_BOUND);
            Actor_Kill(a);
            a = nullptr;
            continue;
        }
        if ((a->params == ARROW_LIGHT) && Classic() &&
            ((sH.stunT > 0) || BossGanon_Player_LightStunned() ||
             ((sH.shockT == 0) && (Tune("hero.light_needs_shock", 1.0f, 0, 1) != 0)))) {
            // Only while he hangs shocked by his own light does a Light Arrow bring him down (and not again while he's
            // down): otherwise he turns it aside
            Vec3f at = a->world.pos;

            EffectSsHitMark_SpawnFixedScale(play, 1, &at);
            Audio_PlayActorSound2(&player->actor, NA_SE_IT_SHIELD_REFLECT_SW);
            Actor_Kill(a);
            a = nullptr;
            continue;
        }
        if ((a->params == ARROW_LIGHT) && Classic()) {
            sH.shockT = 0;
            EffectSsHitMark_SpawnFixedScale(play, 3, &chest);
            Audio_PlayActorSound2(&player->actor, NA_SE_IT_EXPLOSION_LIGHT);
            StunGanondorf(play, true);
            Actor_Kill(a);
            a = nullptr;
        }
    }
}

void ResetState() {
    sH = HeroState();
}

s16 sPendingScene = -1; // the Hero is due here
bool sArenaHero = false;  // (and there it's the Light arena: no intro, the fight on at once)

void OnSpawnEntry(bool* should, va_list args) {
    ActorContext* actorCtx = va_arg(args, ActorContext*);
    ActorEntry* entry = va_arg(args, ActorEntry*);
    PlayState* play = va_arg(args, PlayState*);
    Actor** out = va_arg(args, Actor**);

    // (no other Dark Link where the Hero fights: they'd share Dark Link's own state, and both go wrong)
    if (*should && (play != nullptr) && HeroOn() && (entry->id == ACTOR_EN_TORCH2) && (entry->params != GDF_HERO_PARAMS) &&
        ((play->sceneNum == SCENE_GANONDORF_BOSS) || ((play->sceneNum == SCENE_SASATEST) && GdfArena_Active()))) {
        *should = false;
        return;
    }
    if (!*should || (play == nullptr) || (play->sceneNum != SCENE_GANONDORF_BOSS) || (entry->id != ACTOR_BOSS_GANON) ||
        (entry->params >= 0x64) || !HeroOn() || (gSaveContext.gameMode != GAMEMODE_NORMAL)) {
        return; // (the title screen is set in this room too: its Ganondorf stays)
    }
    // The tower Ganondorf's place: the Hero, waiting before the organ (its room, carpet and statues stay)
    *should = false;
    Flags_SetSwitch(play, 0x14);
    gGdfHeroOrganAlpha = 255;
    *out = Actor_Spawn(actorCtx, play, ACTOR_EN_GANON_ORGAN, 0.0f, 0.0f, 0.0f, 0, 0, 0, 2); // (fades as the fight starts)
    // He comes a moment later, once the room is loaded: Dark Link's actor needs an object this room doesn't load, and
    // while a room is loading the game spawns nothing without its object
    sPendingScene = play->sceneNum;
}

// ---- The intro: the tower's own opening with the roles swapped ----
// Ganondorf at the tower's organ, playing, seen as from his organ's close-up camera (the camera of his "ocarina")
// but turned on the room behind him: the Hero walks in up the carpet and stops, "Hero of Time / Link". Ganondorf stops
// playing, stands, and rises into the middle laughing, as the tower Ganondorf does; then the fight.
struct HeroIntro {
    bool active = false;
    bool finished = false; // played to its end: the fight is on
    const void* anim = nullptr; // the animation he's meant to be in (the walk, then standing ready)
    s16 t = 0;
    s16 reachT = -1; // when the Hero stopped
    s16 cam = 0;
    Vec3f linkFrom, linkTo; // where Link (under Ganondorf) is held: the bench, then the middle
};
HeroIntro sIntro;

Vec3f TuneVec(const char* key, f32 x, f32 y, f32 z) {
    return { GdfTuneAt(key, 0, x), GdfTuneAt(key, 1, y), GdfTuneAt(key, 2, z) };
}

void StartIntro(PlayState* play) {
    sIntro = HeroIntro();
    sIntro.active = true;
    sIntro.linkFrom = { 0.0f, 112.0f, -333.0f };
    sIntro.linkTo = TuneVec("hero.intro_rise_to", 0.0f, 110.0f, -80.0f);
    Player_SetCsAction(play, nullptr, 8); // (Link, and so Ganondorf, held for the scene)
    BossGanon_Player_HeroIntroSet(play, 0);
}

// The fight's start, as the game's: the organ fades away and Ganondorf's battle theme strikes up (straight onto the
// main BGM: the game's own call for a fight's music won't replace the tower's)
bool sFightStarted = false;
bool sOrganFading = false;

void StartFight() {
    if (sFightStarted) {
        return;
    }
    sFightStarted = true;
    sOrganFading = true;
    Audio_QueueSeqCmd(SEQ_PLAYER_BGM_MAIN << 24 | (u16)Tune("hero.music", (f32)NA_BGM_GANONDORF_BOSS, 0, 0x7F));
}

void EndIntro(PlayState* play) {
    sIntro.finished = true;
    StartFight();
    if (sIntro.cam != 0) {
        Play_ChangeCameraStatus(play, CAM_ID_MAIN, CAM_STAT_ACTIVE);
        Play_ClearCamera(play, sIntro.cam);
        sIntro.cam = 0;
    }
    BossGanon_Player_HeroIntroSet(play, 3); // (floating as usual, if not already)
    PlayAsGanondorf_StartLevitating();     // (aloft where he rose to)
    Player_SetCsAction(play, nullptr, 7);
    sIntro.active = false;
}

void ShowTitleCard(PlayState* play, bool legendary = false) {
    TitleCardContext* tc = &play->actorCtx.titleCtx;

    tc->texture = legendary ? sGdfHeroTitle2Tex : sGdfHeroTitleTex;
    tc->isBossCard = true;
    tc->hasTranslation = false;
    tc->x = 160;
    tc->y = 180;
    tc->width = GDF_HERO_TITLE_W;
    tc->height = GDF_HERO_TITLE_H;
    tc->durationTimer = 80;
    tc->delayTimer = 0;
}

// ---- Phase 2's turn ----
bool Phase2Due(PlayState* play) {
    return (play->sceneNum == SCENE_GANONDORF_BOSS) && !GdfArena_Active() && (Tune("hero.phase2", 1.0f, 0, 1) != 0);
}

f32 Smooth(f32 k) {
    k = CLAMP(k, 0.0f, 1.0f);
    return k * k * (3.0f - 2.0f * k);
}

void BeginTurn(PlayState* play, Player* hero) {
    sTurn = Turn();
    sTurn.on = true;
    sTurn.floorY = hero->actor.world.pos.y;
    Player_SetCsAction(play, nullptr, 8); // (Ganondorf held for it)
    // His Game Over: the game's own Game Over music, the screen going dark
    Audio_QueueSeqCmd(SEQ_PLAYER_BGM_MAIN << 24 | NA_BGM_GAME_OVER);
    GanondorfBossMusic_Preload("phase2");
}

// Each frame, wherever it is (the tower, then the arena): its clock, the music, the HUD hidden, the move to the
// arena, and the fight's start
void TurnUpdate(PlayState* play) {
    if (!sTurn.on) {
        return;
    }
    sTurn.f++;
    sTurn.shimmer += 2;
    if (sTurn.flash > 0) {
        sTurn.flash--;
    }
    f32 prev = sTurn.sec;
    f32 sec = (f32)(sTurn.f - TURN_PRE) / 20.0f;
    if (sTurn.f >= TURN_PRE) {
        GanondorfBossMusic_Keep("phase2");
        f32 music = GanondorfBossMusic_Time();
        if (music >= 0.0f) {
            sec = music; // (in time with the track itself)
        }
    }
    sTurn.sec = MAX(sTurn.sec, sec);
    sec = sTurn.sec;
    Interface_ChangeHudVisibilityMode(HUD_VISIBILITY_NOTHING);

    if (play->sceneNum == SCENE_GANONDORF_BOSS) {
        // 0-3: his Game Over cracks, and the light bursts through
        for (f32 at : { 0.0f, 0.8f, 1.5f }) {
            if ((prev < at) && (sec >= at)) {
                Sfx_PlaySfxCentered(NA_SE_EV_ICE_BROKEN);
            }
        }
        if ((prev < 2.0f) && (sec >= 2.0f)) {
            Sfx_PlaySfxCentered(NA_SE_IT_EXPLOSION_LIGHT);
        }
        // 17-20: the tower gives way
        if ((sec >= 17.0f) && (sTurn.quake < 0) && (sTurn.cam != 0)) {
            sTurn.quake = Quake_Add(Play_GetCamera(play, sTurn.cam), 3);
            Quake_SetSpeed(sTurn.quake, 22000);
            Quake_SetQuakeValues(sTurn.quake, 7, 0, 0, 0);
            Quake_SetCountdown(sTurn.quake, 80);
        }
        if ((sec >= 17.0f) && (sec < 20.0f) && ((sTurn.f % 12) == 0)) {
            Sfx_PlaySfxCentered((sTurn.f % 24) ? NA_SE_EV_TOWER_PARTS_BROKEN : NA_SE_EV_EARTHQUAKE);
        }
        // 20: the Light arena
        // (its fade under the white, so he's there for the title at 20.6)
        if ((sec >= 19.5f) && !sTurn.entered && (play->transitionTrigger == TRANS_TRIGGER_OFF)) {
            sTurn.entered = true;
            GdfArena_Enter(play, true);
        }
        return;
    }
    if ((play->sceneNum != SCENE_SASATEST) || !GdfArena_Active()) {
        sTurn.on = false; // (somewhere else: over)
        return;
    }
    if (!sTurn.arrived) {
        sTurn.arrived = true;
        sTurn.arriveSec = sec;
    }
    Player* player = GET_PLAYER(play);
    if (!sTurn.held && (play->transitionMode == TRANS_MODE_OFF)) {
        sTurn.held = true;
        Player_SetCsAction(play, nullptr, 8);
    }
    // "Legendary Hero / LINK"
    if (!sTurn.title && (sec >= MAX(20.6f, sTurn.arriveSec + 0.4f))) {
        sTurn.title = true;
        ShowTitleCard(play, true);
    }
    // 22: the loop strikes up, and the fight is on
    if (sec >= GdfTune("hero.phase2_fight_at", 22.0f)) {
        sTurn.on = false;
        if (sTurn.held) {
            Player_SetCsAction(play, nullptr, 7);
        }
        Interface_ChangeHudVisibilityMode(HUD_VISIBILITY_ALL);
        StartFight();
    }
    (void)player;
}

// The Hero through it, from his fallen state each frame (the tower)
void TurnHero(PlayState* play, Player* hero) {
    f32 sec = sTurn.sec;
    Vec3f chest = hero->actor.world.pos;

    chest.y += sTurn.stood ? 50.0f : 15.0f;
    // 3-14: the medallions, one by one into him, a twitch at each
    if ((sec >= MEDAL_START) && (sTurn.medal < 5)) {
        s32 i = sTurn.medal + 1;
        if (sec >= MEDAL_START + MEDAL_EVERY * (f32)i + MEDAL_FALL) {
            const Color_RGB8& c = sMedalColor[i];

            sTurn.medal = (s16)i;
            sTurn.flash = 5;
            Anim(play, hero, gPlayerAnim_link_normal_front_downB, false, -2.0f);
            Audio_PlayActorSound2(&hero->actor, (i % 2) ? NA_SE_VO_LI_DAMAGE_S : NA_SE_VO_LI_FREEZE);
            Sfx_PlaySfxCentered(NA_SE_EV_LIGHT_GATHER);
            Sparkles(play, &chest, 20, c.r, c.g, c.b);
        }
    }
    if ((sec >= MEDAL_START) && (sec < 14.0f)) {
        hero->actor.shape.rot.z = ((sTurn.f % 3) == 0) ? (s16)Rand_CenteredFloat(900.0f) : hero->actor.shape.rot.z;
        if ((sTurn.medal >= 0) && ((sTurn.f % 4) == 0)) {
            const Color_RGB8& c = sMedalColor[sTurn.medal];
            Sparkles(play, &chest, 1, c.r, c.g, c.b);
        }
    } else {
        hero->actor.shape.rot.z = 0;
    }
    // 14-17: he rises, the Legendary Hero
    if ((sec >= 14.0f) && !sTurn.woke) {
        sTurn.woke = true;
        Anim(play, hero, gPlayerAnim_link_normal_front_down_wake, false, -4.0f);
        Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_HANG);
    }
    if ((sec >= 14.9f) && !sTurn.stood) {
        sTurn.stood = true;
        Anim(play, hero, gPlayerAnim_link_fighter_wait_long, true, -8.0f);
    }
    if (sec >= 14.9f) {
        hero->actor.gravity = 0.0f;
        hero->actor.velocity.y = 0.0f;
        hero->actor.world.pos.y = sTurn.floorY + GdfTune("hero.phase2_rise", 70.0f) * Smooth((sec - 14.9f) / 1.6f);
        hero->actor.shape.rot.y = hero->actor.world.rot.y = hero->actor.yawTowardsPlayer;
    }
    if ((sec >= 15.6f) && !sTurn.changed) {
        sTurn.changed = true;
        sLightHero = true;
        sTurn.flash = 14;
        hero->actor.colChkInfo.health = (u8)Tune("hero.phase2_health", 64.0f, 1, 255);
        Sfx_PlaySfxCentered(NA_SE_EV_TRIFORCE_FLASH);
        Sfx_PlaySfxCentered(NA_SE_SY_HP_RECOVER);
        Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_SWORD_L);
        Sparkles(play, &chest, 40, 255, 255, 200);
    }
    if (sTurn.changed && ((sTurn.f % 2) == 0)) {
        Sparkles(play, &chest, 1, 255, 240, 170);
    }

    // The camera: round him, low, slowly
    if ((sTurn.cam == 0) && (sec >= -1.0f)) {
        sTurn.cam = Play_CreateSubCamera(play);
        if (sTurn.cam != 0) {
            Play_ChangeCameraStatus(play, CAM_ID_MAIN, CAM_STAT_WAIT);
            Play_ChangeCameraStatus(play, sTurn.cam, CAM_STAT_ACTIVE);
        }
    }
    if (sTurn.cam != 0) {
        f32 a = (f32)((hero->actor.shape.rot.y + 0x6000) * (M_PI / 0x8000)) + MAX(sec, 0.0f) * 0.12f;
        f32 dist = sTurn.stood ? 260.0f : 200.0f - CLAMP(sec - MEDAL_START, 0.0f, 11.0f) * 6.0f;
        Vec3f at = chest;
        Vec3f eye = { at.x + sinf(a) * dist, at.y + (sTurn.stood ? 30.0f : 70.0f), at.z + cosf(a) * dist };

        Play_CameraSetAtEye(play, sTurn.cam, &at, &eye);
        Play_CameraSetFov(play, sTurn.cam, 60.0f);
    }
}

// The medallions, falling into him (drawn with him)
void DrawMedallions(PlayState* play, Player* hero) {
    if (!sTurn.on || (play->sceneNum != SCENE_GANONDORF_BOSS)) {
        return;
    }
    for (s32 i = sTurn.medal + 1; i < 6; i++) {
        f32 start = MEDAL_START + MEDAL_EVERY * (f32)i;
        if (sTurn.sec < start) {
            break;
        }
        f32 k = Smooth((sTurn.sec - start) / MEDAL_FALL);
        f32 a = (f32)i * (2.0f * (f32)M_PI / 6.0f) + sTurn.sec * 2.0f;
        f32 r = 110.0f * (1.0f - k);

        Matrix_Push();
        Matrix_Translate(hero->actor.world.pos.x + sinf(a) * r, hero->actor.world.pos.y + 15.0f + 150.0f * (1.0f - k),
                         hero->actor.world.pos.z + cosf(a) * r, MTXMODE_NEW);
        Matrix_RotateY(sTurn.sec * 4.0f, MTXMODE_APPLY);
        Matrix_Scale(0.5f * (1.0f - 0.6f * k), 0.5f * (1.0f - 0.6f * k), 0.5f * (1.0f - 0.6f * k), MTXMODE_APPLY);
        GetItem_Draw(play, sMedalGid[i]);
        Matrix_Pop();
    }
}

} // namespace (the draw macros below can't be inside it)

// The screen: his Game Over going dark, cracking, the light breaking through; the white flashes; the white the tower
// goes to, and the arena coming out of it
static void FillRect(Gfx** gfx, s32 x0, s32 y0, s32 x1, s32 y1, u8 r, u8 g, u8 b, u8 a) {
    if ((x1 <= x0) || (y1 <= y0) || (a == 0)) {
        return;
    }
    gDPPipeSync((*gfx)++);
    gDPSetPrimColor((*gfx)++, 0, 0, r, g, b, a);
    gDPFillRectangle((*gfx)++, x0, y0, x1, y1);
}

static void DrawTurnOverlay() {
    PlayState* play = gPlayState;

    if (!sTurn.on || (play == nullptr)) {
        return;
    }
    f32 sec = sTurn.sec;
    bool tower = play->sceneNum == SCENE_GANONDORF_BOSS;
    s32 L = OTRGetRectDimensionFromLeftEdge(0.0f);
    s32 R = OTRGetRectDimensionFromRightEdge((f32)SCREEN_WIDTH);
    f32 black = !tower ? 0.0f : (sec < 0.0f) ? Smooth((sec + 2.5f) / 1.5f) : (sec < 2.6f) ? 1.0f : 0.0f;
    f32 text = !tower ? 0.0f : (sec < 0.0f) ? Smooth((sec + 1.5f) / 1.0f) : Smooth(1.0f - sec / 2.2f);
    // the crack's half width (pixels): a hairline that splits, then bursts open
    f32 crack = (sec < 0.0f) ? 0.0f : (sec < 2.0f) ? 1.0f + sec * 6.0f : 13.0f + (sec - 2.0f) * 420.0f;
    f32 white = 0.0f;

    if (tower) {
        if ((sec >= 2.6f) && (sec < 3.4f)) {
            white = 1.0f - Smooth((sec - 2.6f) / 0.8f);
        }
        if (sec >= 18.5f) {
            white = Smooth((sec - 18.5f) / 1.5f);
        }
    } else if (sTurn.arrived) {
        white = 1.0f - Smooth((sec - sTurn.arriveSec) / 0.6f);
    }
    white = MAX(white, (f32)sTurn.flash / 14.0f * 0.8f);

    OPEN_DISPS(play->state.gfxCtx);
    if (black > 0.0f) {
        u8 a = (u8)(black * 255.0f);
        s32 shake = ((sec >= 0.0f) && (sec < 2.6f)) ? (s32)Rand_CenteredFloat(4.0f) : 0;

        OVERLAY_DISP = Gfx_SetupDL_57(OVERLAY_DISP);
        gDPSetAlphaDither(OVERLAY_DISP++, G_AD_DISABLE);
        gDPSetColorDither(OVERLAY_DISP++, G_CD_DISABLE);
        for (s32 y = 0; y < SCREEN_HEIGHT; y += 4) {
            // (a jagged line down the screen, the same each frame)
            f32 cx = 160.0f + 22.0f * sinf((f32)y * 0.031f) + 9.0f * sinf((f32)y * 0.17f + 1.3f) + (((y / 12) % 2) ? 5.0f : -5.0f) +
                     (f32)shake;
            s32 x0 = (s32)(cx - crack), x1 = (s32)(cx + crack);
            FillRect(&OVERLAY_DISP, L, y, MAX(x0, L), y + 4, 0, 0, 0, a);
            FillRect(&OVERLAY_DISP, MIN(x1, R), y, R, y + 4, 0, 0, 0, a);
        }
        // "GAME OVER", as the game draws it (its own letters, shimmering)
        if (text > 0.0f) {
            s32 tx = 64 + shake, ty = 98;

            Gfx_SetupDL_39Overlay(play->state.gfxCtx);
            gDPSetCycleType(OVERLAY_DISP++, G_CYC_2CYCLE);
            gDPSetRenderMode(OVERLAY_DISP++, G_RM_PASS, G_RM_XLU_SURF2);
            gDPSetCombineLERP(OVERLAY_DISP++, TEXEL1, TEXEL0, PRIM_LOD_FRAC, TEXEL0, 0, 0, 0, TEXEL0, PRIMITIVE,
                              ENVIRONMENT, COMBINED, ENVIRONMENT, COMBINED, 0, PRIMITIVE, 0);
            gDPSetPrimColor(OVERLAY_DISP++, 0, 80, 0, 0, 0, (u8)(text * 255.0f));
            gDPSetEnvColor(OVERLAY_DISP++, 255, 0, 0, 255);
            gDPLoadMultiBlock(OVERLAY_DISP++, gGameOverP1Tex, 0, 0, G_IM_FMT_IA, G_IM_SIZ_8b, 64, 32, 0,
                              G_TX_WRAP | G_TX_NOMIRROR, G_TX_WRAP | G_TX_NOMIRROR, G_TX_NOMASK, G_TX_NOMASK,
                              G_TX_NOLOD, G_TX_NOLOD);
            gDPLoadMultiBlock(OVERLAY_DISP++, gGameOverMaskTex, 256, 1, G_IM_FMT_IA, G_IM_SIZ_8b, 64, 32, 0,
                              G_TX_WRAP | G_TX_NOMIRROR, G_TX_WRAP | G_TX_NOMIRROR, G_TX_NOMASK, 5, G_TX_NOLOD,
                              G_TX_NOLOD);
            gDPSetTileSize(OVERLAY_DISP++, 1, 0, (u16)(-sTurn.shimmer) & 0x7F, 252, ((u16)(-sTurn.shimmer) & 0x7F) + 0x7C);
            gSPTextureRectangle(OVERLAY_DISP++, tx << 2, ty << 2, (tx + 64) << 2, (ty + 32) << 2, G_TX_RENDERTILE, 0,
                                0, 1 << 10, 1 << 10);
            gDPLoadMultiBlock(OVERLAY_DISP++, gGameOverP2Tex, 0, 0, G_IM_FMT_IA, G_IM_SIZ_8b, 64, 32, 0,
                              G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK,
                              G_TX_NOLOD, G_TX_NOLOD);
            gSPTextureRectangle(OVERLAY_DISP++, (tx + 64) << 2, ty << 2, (tx + 128) << 2, (ty + 32) << 2,
                                G_TX_RENDERTILE, 0, 0, 1 << 10, 1 << 10);
            gDPLoadMultiBlock(OVERLAY_DISP++, gGameOverP3Tex, 0, 0, G_IM_FMT_IA, G_IM_SIZ_8b, 64, 32, 0,
                              G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK,
                              G_TX_NOLOD, G_TX_NOLOD);
            gSPTextureRectangle(OVERLAY_DISP++, (tx + 128) << 2, ty << 2, (tx + 192) << 2, (ty + 32) << 2,
                                G_TX_RENDERTILE, 0, 0, 1 << 10, 1 << 10);
        }
        // The light, through the crack (over the letters: it splits them)
        if (sec >= 0.0f) {
            OVERLAY_DISP = Gfx_SetupDL_57(OVERLAY_DISP);
            for (s32 y = 0; y < SCREEN_HEIGHT; y += 4) {
                f32 cx = 160.0f + 22.0f * sinf((f32)y * 0.031f) + 9.0f * sinf((f32)y * 0.17f + 1.3f) +
                         (((y / 12) % 2) ? 5.0f : -5.0f) + (f32)shake;
                FillRect(&OVERLAY_DISP, MAX((s32)(cx - crack), L), y, MIN((s32)(cx + crack), R), y + 4, 255, 255, 235,
                         a);
            }
        }
    }
    if (white > 0.0f) {
        OVERLAY_DISP = Gfx_SetupDL_57(OVERLAY_DISP);
        FillRect(&OVERLAY_DISP, L, 0, R, SCREEN_HEIGHT, 255, 255, 255, (u8)(MIN(white, 1.0f) * 255.0f));
    }
    CLOSE_DISPS(play->state.gfxCtx);
}

// The Legendary Hero's white tunic, set as the game sets a tunic's colour
static void SetLightTunic(PlayState* play) {
    OPEN_DISPS(play->state.gfxCtx);
    gDPSetEnvColor(POLY_OPA_DISP++, (u8)GdfTuneAt("hero.phase2_tunic", 0, 235.0f),
                   (u8)GdfTuneAt("hero.phase2_tunic", 1, 238.0f), (u8)GdfTuneAt("hero.phase2_tunic", 2, 250.0f), 0);
    CLOSE_DISPS(play->state.gfxCtx);
}

namespace {

// A frame of it, from the Hero's update (true while it runs: he's the scene's, not the fight's)
bool IntroFrame(PlayState* play, Player* hero, Input* input) {
    if (!sIntro.active) {
        return false;
    }
    Player* player = GET_PLAYER(play);
    s16 t = sIntro.t++;
    s16 hold = (s16)Tune("hero.intro_hold", 50.0f, 0, 400);

    hero->stateFlags3 |= PLAYER_STATE3_PAUSE_ACTION_FUNC;
    hero->linearVelocity = 0.0f;
    input->cur.button = input->press.button = input->rel.button = 0;
    input->cur.stick_x = input->cur.stick_y = 0;
    LinkAnimation_Update(play, &hero->skelAnime);

    // The Hero: up the carpet toward the organ, then stands ready
    f32 stopZ = GdfTune("hero.intro_stop_z", 90.0f);
    hero->actor.shape.rot.y = hero->actor.world.rot.y = hero->yaw = (s16)0x8000;
    if (sIntro.reachT < 0) {
        // (walking: kept in his walk, whatever his own update would put him in, and on the floor)
        if ((t == 0) || (hero->skelAnime.animation != sIntro.anim)) {
            Anim(play, hero, gPlayerAnim_link_normal_walk, true, (t == 0) ? 0.0f : -3.0f);
            sIntro.anim = hero->skelAnime.animation;
        }
        hero->actor.world.pos.z -= GdfTune("hero.intro_walk_speed", 3.0f);
        if (hero->actor.world.pos.z <= stopZ) {
            hero->actor.world.pos.z = stopZ;
            sIntro.reachT = t;
            Anim(play, hero, gPlayerAnim_link_fighter_wait_long, true, -8.0f);
            sIntro.anim = hero->skelAnime.animation;
            Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_SWORD_L);
            ShowTitleCard(play);
        }
    } else if (hero->skelAnime.animation != sIntro.anim) {
        Anim(play, hero, gPlayerAnim_link_fighter_wait_long, true, -3.0f);
        sIntro.anim = hero->skelAnime.animation;
    }
    // (held level with the room's floor, as the game holds Link in its own intro: the floor under the top of the
    // stairs, where he comes in, isn't the room's)
    hero->actor.world.pos.y = GdfTune("hero.intro_y", 0.0f);
    hero->actor.velocity.y = 0.0f;
    hero->actor.bgCheckFlags |= BGCHECKFLAG_GROUND;
    hero->actor.home.pos = hero->actor.world.pos;

    // Ganondorf: playing; stopping; standing up; rising into the middle, laughing
    s16 since = (sIntro.reachT < 0) ? -1 : (s16)(t - sIntro.reachT);
    s32 phase = (since < hold) ? 0 : (since < hold + 25) ? 1 : (since < hold + 60) ? 2 : 3;
    s16 rise = (s16)Tune("hero.intro_rise_frames", 60.0f, 10, 400);
    Vec3f linkAt = sIntro.linkFrom;

    if (phase < 3) {
        BossGanon_Player_HeroIntroSet(play, phase);
    } else {
        f32 k = CLAMP((f32)(since - hold - 60) / (f32)rise, 0.0f, 1.0f);

        if (since == hold + 60) {
            BossGanon_Player_HeroIntroSet(play, 3); // (the laugh)
            PlayAsGanondorf_StartLevitating();
        }
        k = k * k * (3.0f - 2.0f * k);
        linkAt.x = sIntro.linkFrom.x + (sIntro.linkTo.x - sIntro.linkFrom.x) * k;
        linkAt.y = sIntro.linkFrom.y + (sIntro.linkTo.y - sIntro.linkFrom.y) * k;
        linkAt.z = sIntro.linkFrom.z + (sIntro.linkTo.z - sIntro.linkFrom.z) * k;
    }
    player->actor.world.pos = linkAt;
    player->actor.prevPos = linkAt;
    player->actor.velocity.y = 0.0f;
    player->linearVelocity = 0.0f;
    // (his facing at the organ, as the game's own intro has it: the organ animations turn him to the keys)
    player->actor.shape.rot.y = player->actor.world.rot.y =
        (phase < 3) ? (s16)GdfTune("hero.intro_organ_yaw", 0.0f) : (s16)0;

    // The camera
    if (sIntro.cam == 0) {
        sIntro.cam = Play_CreateSubCamera(play);
        if (sIntro.cam != 0) {
            Play_ChangeCameraStatus(play, CAM_ID_MAIN, CAM_STAT_WAIT);
            Play_ChangeCameraStatus(play, sIntro.cam, CAM_STAT_ACTIVE);
        }
    }
    if (sIntro.cam != 0) {
        Vec3f eye, at;

        if (phase < 3) {
            // From beside his head, between him and the keys (the keys start at z -373: further in is inside the organ),
            // turned on the Hero over his shoulder
            eye = TuneVec("hero.intro_eye", -60.0f, 215.0f, -355.0f);
            at = hero->actor.world.pos;
            at.y += 45.0f;
        } else {
            // From over the Hero's shoulder, up at Ganondorf rising
            eye = hero->actor.world.pos;
            eye.x += 55.0f;
            eye.y += 60.0f;
            eye.z += 120.0f;
            at = linkAt;
            at.y += 110.0f;
        }
        Play_CameraSetAtEye(play, sIntro.cam, &at, &eye);
        Play_CameraSetFov(play, sIntro.cam, 60.0f);
    }

    if ((phase == 3) && (since >= hold + 60 + rise + 15)) {
        EndIntro(play);
    }
    return true;
}

void SpawnPendingHero() {
    PlayState* play = gPlayState;

    if ((play == nullptr) || (sPendingScene < 0)) {
        return;
    }
    if ((play->transitionTrigger != TRANS_TRIGGER_OFF) || (play->transitionMode != TRANS_MODE_OFF)) {
        return; // (on the way there)
    }
    if (play->sceneNum != sPendingScene) {
        sPendingScene = -1; // (gone before he came)
        sArenaHero = false;
        return;
    }
    sPendingScene = -1;
    if (sArenaHero) {
        // The Light arena: he stands across from Ganondorf, and the fight is on
        sArenaHero = false;
        Actor* hero = Actor_Spawn(&play->actorCtx, play, ACTOR_EN_TORCH2, GdfTuneAt("arena.hero_start", 0, 0.0f),
                                  GdfTuneAt("arena.hero_start", 1, 20.0f), GdfTuneAt("arena.hero_start", 2, -900.0f),
                                  0, 0, 0, GDF_HERO_PARAMS);
        if (hero != nullptr) {
            sIntro.finished = true;
            if (!sTurn.on) {
                ShowTitleCard(play, true); // (straight here, from Malon's menu: no turn, just his card)
            }
        }
        return;
    }
    bool intro = Tune("hero.intro", 1.0f, 0, 1) != 0;
    Actor* hero = Actor_Spawn(&play->actorCtx, play, ACTOR_EN_TORCH2, 0.0f, 0.0f,
                              intro ? GdfTune("hero.intro_from_z", 430.0f) : GdfTune("hero.start_z", -150.0f), 0,
                              intro ? (s16)0x8000 : (s16)0, 0, GDF_HERO_PARAMS);
    if ((hero != nullptr) && intro) {
        StartIntro(play);
    }
}

void RegisterHeroLink() {
    REGISTER_VB_SHOULD(VB_SPAWN_ACTOR_ENTRY, { OnSpawnEntry(should, args); });
    // The Legendary Hero's tunic: white
    REGISTER_VB_SHOULD(VB_APPLY_TUNIC_COLOR, {
        Actor* actor = va_arg(args, Actor*);
        if (sLightHero && *should && GdfHero_Is(actor) && (gPlayState != nullptr)) {
            SetLightTunic(gPlayState);
            *should = false;
        }
    });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPlayDrawEnd>([]() { DrawTurnOverlay(); });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSceneInit>([](int16_t scene) {
        ResetState();
        sFightStarted = false;
        sOrganFading = false;
        gGdfHeroOrganAlpha = 255;
        BossGanon_Player_ResetHeroStates(); // (no stun or shock from the last fight carried into this area)
        if ((scene != SCENE_GANONDORF_BOSS) && (scene != SCENE_SASATEST)) {
            gGdfHeroFromMalon = false;
            sArenaHero = false;
        }
        sIntro = HeroIntro(); // (its camera went with the old scene)
        sTurn.cam = 0;
        sTurn.quake = -1;
        if ((scene != SCENE_GANONDORF_BOSS) && (scene != SCENE_SASATEST)) {
            sTurn = Turn();
            sLightHero = false;
        }
    });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPlayerUpdate>([]() {
        SpawnPendingHero();
        if (gPlayState != nullptr) {
            TurnUpdate(gPlayState);
        }
        // (the intro can't outlive him: if he's gone, or it runs far too long, it ends and the fight is on)
        static s32 sIntroFrames = 0;
        PlayState* play = gPlayState;

        if (!sIntro.active || (play == nullptr)) {
            sIntroFrames = 0;
            return;
        }
        sIntroFrames++;
        if (((sIntroFrames > 30) && ((u32)(play->gameplayFrames - sH.seenFrame) > 20)) ||
            (sIntroFrames > Tune("hero.intro_max", 900.0f, 100, 5000))) {
            sIntroFrames = 0;
            EndIntro(play);
        }
    });
}

RegisterShipInitFunc initFunc(RegisterHeroLink, {});

} // namespace

// The Light arena (GanondorfLightArena.cpp): the Hero is to be waiting there
void GdfHero_ArenaArrival(s32 withHero) {
    if (withHero) {
        sPendingScene = SCENE_SASATEST;
        sArenaHero = true;
        sLightHero = true; // (the arena is phase 2's: the Legendary Hero)
    }
}

extern "C" s32 GdfHero_Is(Actor* actor) {
    return (actor != nullptr) && (actor->id == ACTOR_EN_TORCH2) && (actor->params == GDF_HERO_PARAMS);
}

extern "C" void GdfHero_Init(Player* hero, PlayState* play) {
    ResetState();
    sH.maxHealth = sLightHero ? (u8)Tune("hero.phase2_health", 64.0f, 1, 255) : (u8)Tune("hero.health", 48.0f, 1, 255);
    sH.potions = (s8)Tune("hero.potions", 2.0f, 0, 9);
    sH.fairy = Tune("hero.fairy", 1.0f, 0, 1) != 0;
    hero->currentShield = PLAYER_SHIELD_MIRROR;
    hero->currentTunic = PLAYER_TUNIC_KOKIRI;
    hero->currentBoots = PLAYER_BOOTS_KOKIRI;
    Player_SetModelGroup(hero, PLAYER_MODELGROUP_SWORD_AND_SHIELD);
    hero->actor.colChkInfo.health = sH.maxHealth;
    hero->meleeWeaponQuads[0].info.toucher.damage = hero->meleeWeaponQuads[1].info.toucher.damage =
        (u8)Tune("hero.sword_damage", 8.0f, 0, 255);
    hero->actor.shape.rot.y = hero->actor.world.rot.y = 0;
    hero->actor.naviEnemyId = 0xFF; // (not Dark Link's)
}

// Struck (and not killed): he's back to the fight once he's back on his feet. (Dark Link sinks into the floor and
// comes up elsewhere: not the Hero)
extern "C" s32 GdfHero_Recovered(Player* hero) {
    return !(hero->stateFlags1 & PLAYER_STATE1_DAMAGED) && (hero->actor.bgCheckFlags & BGCHECKFLAG_GROUND) &&
           (hero->knockbackType == 0);
}

extern "C" s32 GdfHero_Engages(Player* hero, PlayState* play) {
    if (sTurn.on) {
        return false; // (phase 2's turn still on: he waits for the music)
    }
    // (straight from his intro: the fight is on, wherever he stands)
    if (!sIntro.finished && (hero->actor.xzDistToPlayer > GdfTune("hero.notice_range", 520.0f))) {
        return false;
    }
    StartFight();
    Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_SWORD_L);
    return true;
}

extern "C" u16 GdfHero_Music(void) {
    return (u16)Tune("hero.music", (f32)NA_BGM_GANONDORF_BOSS, 0, 0x7F);
}

extern "C" void GdfHero_Brain(Player* hero, PlayState* play, Input* input, u8 attacking) {
    sH.seenFrame = play->gameplayFrames;
    // Phase 2's own music, the player's (ganondorf_songs/hero/phase2_intro and phase2_loop), while the fight is on in
    // the Light arena; without the files, the game's own
    if (GdfArena_Active() && sFightStarted && (sH.fallenT == 0)) {
        GanondorfBossMusic_Keep("phase2");
    }
    if (sOrganFading && (gGdfHeroOrganAlpha > 0)) {
        gGdfHeroOrganAlpha = (u8)MAX((s32)gGdfHeroOrganAlpha - (s32)Tune("hero.organ_fade", 5.0f, 1, 255), 0);
    }
    // Z-targeting him holds: a long reach (he keeps to the arena's edge while Ganondorf is aloft), and no dropping the
    // lock when he's struck or leaps as Dark Link did; only when he falls for good
    hero->actor.targetMode = (u8)Tune("hero.target_mode", 4, 0, 9);
    if ((sH.fallenT == 0) && (hero->actor.colChkInfo.health > 0)) {
        hero->actor.flags |= ACTOR_FLAG_ATTENTION_ENABLED;
    }
    if (IntroFrame(play, hero, input)) {
        return;
    }
    // Phase 2's turn, in the arena: he stands, facing Ganondorf, in his light, till the fight
    if (sTurn.on && (sH.fallenT == 0)) {
        input->cur.button = input->press.button = input->rel.button = 0;
        input->cur.stick_x = input->cur.stick_y = 0;
        hero->actor.shape.rot.y = hero->actor.world.rot.y = hero->yaw = hero->actor.yawTowardsPlayer;
        if ((play->gameplayFrames % 2) == 0) {
            Vec3f at = hero->actor.world.pos;
            at.y += 50.0f;
            Sparkles(play, &at, 1, 255, 240, 170);
        }
        return;
    }
    if (sLightHero && (sH.fallenT == 0) && ((play->gameplayFrames % 5) == 0)) {
        Vec3f at = hero->actor.world.pos;
        at.y += 40.0f;
        Sparkles(play, &at, 1, 255, 240, 170); // (his light about him)
    }
    sH.closeT = (hero->actor.xzDistToPlayer < 150.0f) ? (s16)MIN(sH.closeT + 1, 3000) : 0;
    sH.engaged = attacking && (sH.fallenT == 0);
    if (sH.stunT > 0) {
        sH.stunT--;
    }
    // (down with the Light Arrow's light on him: his window lasts until he's up again)
    if (BossGanon_Player_LightStunned()) {
        sH.stunT = MAX(sH.stunT, 1);
    }
    if (sH.shockT > 0) {
        sH.shockT--;
    }
    // Never lost over the edge: on his feet, where he stands is noted; fallen far below it, he's put back (in a flash)
    if ((hero->actor.bgCheckFlags & BGCHECKFLAG_GROUND) && (hero->actor.floorHeight > (BGCHECK_Y_MIN + 1.0f))) {
        sH.safe = hero->actor.world.pos;
        sH.safeOk = true;
    } else if (sH.safeOk && (sH.act != HA_HOOK) &&
               (hero->actor.world.pos.y < sH.safe.y - GdfTune("hero.rescue_drop", 300.0f))) {
        Vec3f at = sH.safe;

        hero->actor.world.pos = hero->actor.prevPos = sH.safe;
        hero->actor.velocity.y = 0.0f;
        hero->linearVelocity = 0.0f;
        Sparkles(play, &at, 12, 255, 255, 170);
        Audio_PlayActorSound2(&hero->actor, NA_SE_EV_FAIRY_DASH);
    }
    if ((sH.din != nullptr) && !ActorStillThere(play, sH.din, ACTORCAT_ITEMACTION, ACTOR_MAGIC_FIRE)) {
        sH.din = nullptr;
    }
    if ((sH.specialCd > 0) && (sH.act == HA_NONE)) {
        sH.specialCd--;
    }
    LightArrowsReach(play);
    if (sH.nayru > 0) {
        sH.nayru--;
        if ((sH.nayru % 5) == 0) {
            Vec3f at = hero->actor.world.pos;
            Sparkles(play, &at, 1, 60, 120, 255);
        }
    }
    if (sH.cooldown > 0) {
        sH.cooldown--;
    }
    if (sH.dinCd > 0) {
        sH.dinCd--;
    }
    if (sH.jumpCd > 0) {
        sH.jumpCd--;
    }
    if (sH.fallenT > 0) {
        return;
    }
    if (Tennis(play, hero, input, attacking)) {
        return;
    }
    if (sH.act != HA_NONE) {
        // Struck (or the fight paused): he lets it go
        if (!attacking || (hero->knockbackType != 0) || (hero->stateFlags2 & PLAYER_STATE2_FROZEN)) {
            EndAct(play, hero);
            return;
        }
        RunAct(play, hero, input);
        return;
    }
    if (!attacking) {
        return;
    }

    bool ready = (hero->actor.bgCheckFlags & BGCHECKFLAG_GROUND) && (hero->meleeWeaponState == 0) &&
                 (hero->knockbackType == 0) && (hero->invincibilityTimer <= 0) &&
                 !(hero->stateFlags1 & (PLAYER_STATE1_DAMAGED | PLAYER_STATE1_IN_CUTSCENE)) &&
                 !(hero->stateFlags2 & PLAYER_STATE2_FROZEN) && !(hero->stateFlags3 & PLAYER_STATE3_PAUSE_ACTION_FUNC) &&
                 (sH.spin == 0);
    f32 d = hero->actor.xzDistToPlayer;
    s32 hp = hero->actor.colChkInfo.health;

    if (ready) {
        if ((hp * 4 <= sH.maxHealth) && (sH.potions > 0) && (d > 200.0f)) {
            StartAct(play, hero, HA_DRINK);
            RunAct(play, hero, input);
            return;
        }
        if ((hp * 2 <= sH.maxHealth) && !sH.nayruUsed && Tune("hero.nayru", 1.0f, 0, 1)) {
            StartAct(play, hero, HA_NAYRU);
            RunAct(play, hero, input);
            return;
        }
        if ((d < 150.0f) && (sH.dinCd == 0) && Tune("hero.din", 1.0f, 0, 1) && !GanondorfAloft() &&
            (sH.closeT >= Tune("hero.din_crowded", 75.0f, 0, 2000)) &&
            (Rand_ZeroOne() < GdfTune("hero.din_chance", 0.006f))) {
            StartAct(play, hero, HA_DIN);
            RunAct(play, hero, input);
            return;
        }
        // Ganondorf hangs shocked by his own light: his chance. The Light Arrow, at once
        if ((sH.shockT > 0) && Tune("hero.bow", 1.0f, 0, 1)) {
            StartAct(play, hero, HA_BOW);
            RunAct(play, hero, input);
            return;
        }
        // His own arts, now and then: the Longshot up to Ganondorf aloft, the sword's beam from afar, and the four-fold
        // thrust when he stands on the floor
        if ((sH.specialCd == 0) && (sH.stunT == 0) && (sH.shockT == 0) && Tune("hero.specials", 1.0f, 0, 1)) {
            u8 art = HA_NONE;

            if (GanondorfAloft()) {
                if ((d > 200.0f) && (d < GdfTune("hero.hook_range", 900.0f)) &&
                    FloorAt(play, GET_PLAYER(play)->actor.world.pos, hero->actor.world.pos.y) &&
                    (Rand_ZeroOne() < GdfTune("hero.hook_chance", 0.006f))) {
                    art = HA_HOOK;
                } else if ((d > 220.0f) && (Rand_ZeroOne() < GdfTune("hero.beam_chance", 0.004f))) {
                    art = HA_BEAM;
                }
            } else if ((d > 150.0f) && (d < 450.0f) && (Rand_ZeroOne() < GdfTune("hero.rush_chance", 0.006f))) {
                art = HA_RUSH;
            } else if ((d > 260.0f) && (Rand_ZeroOne() < GdfTune("hero.beam_chance", 0.004f))) {
                art = HA_BEAM;
            }
            if (art != HA_NONE) {
                StartAct(play, hero, art);
                RunAct(play, hero, input);
                return;
            }
        }
        if ((d > GdfTune("hero.ranged_from", 300.0f)) && (sH.cooldown == 0)) {
            bool bomb = (d < 650.0f) && Tune("hero.bombs", 1.0f, 0, 1) && !GanondorfAloft() && (Rand_ZeroOne() < 0.4f);
            if (bomb || Tune("hero.bow", 1.0f, 0, 1)) {
                StartAct(play, hero, bomb ? HA_BOMB : HA_BOW);
                RunAct(play, hero, input);
                return;
            }
        }
    }
    if (GanondorfAloft()) {
        sH.melee = 0;
        KeepToEdge(play, hero, input);
        return;
    }
    // Ganondorf on the floor: the Hero fights him himself. (Dark Link's own fencing is made for a foe his own size: it
    // backflips away whenever it's within 70 and only swings with the foe facing it, so against Ganondorf it ran up and
    // back and hardly struck.) In to his sword's reach, a combo of two to four slashes, a step round to one side, and in
    // again
    {
        f32 reach = GdfTune("hero.sword_range", 100.0f);

        // (none of Dark Link's own buttons: no backflips, no guard; Z held, facing him)
        if (sH.spin == 0) {
            input->cur.button = BTN_Z;
            input->press.button = 0;
        }
        hero->actor.shape.rot.y = hero->actor.yawTowardsPlayer;
        if (sH.spin == 0) {
            switch (sH.melee) {
                case 0: // in
                    if (d > reach * GdfTune("hero.close_in", 0.8f)) {
                        s16 to = hero->actor.yawTowardsPlayer;

                        if (d < 220.0f) {
                            to += (s16)((sH.strafe > 0) ? 0x1400 : -0x1400); // (in at an angle, round his guard)
                        }
                        SafeStick(play, input, hero, to, (d > 250.0f) ? 127.0f : GdfTune("hero.close_in_speed", 90.0f));
                    } else {
                        input->cur.stick_x = input->cur.stick_y = 0;
                        PadUtils_UpdateRelXY(input);
                        sH.melee = 1;
                        sH.meleeT = 0;
                        sH.combo = (s16)(2 + (s32)Rand_ZeroFloat(2.99f));
                    }
                    break;
                case 1: // the combo
                    input->cur.stick_x = input->cur.stick_y = 0;
                    PadUtils_UpdateRelXY(input);
                    if (ready && ((sH.meleeT % (s16)Tune("hero.combo_gap", 9.0f, 3, 60)) == 0)) {
                        input->cur.button |= BTN_B;
                        input->press.button |= BTN_B;
                        input->prev.button &= (u16)~BTN_B;
                        sH.combo--;
                    }
                    sH.meleeT++;
                    if ((sH.combo <= 0) && ready) {
                        sH.melee = 2;
                        sH.meleeT = (s16)(10 + Rand_ZeroFloat(14.0f));
                        sH.strafe = (Rand_ZeroOne() < 0.5f) ? 60 : -60;
                    } else if (d > reach * 1.6f) {
                        sH.melee = 0; // (he got away)
                    }
                    break;
                default: // a step round to one side, then in again
                    SafeStick(play, input, hero, (s16)(hero->actor.yawTowardsPlayer + ((sH.strafe > 0) ? 0x5000 : -0x5000)),
                             GdfTune("hero.step_speed", 80.0f));
                    if (--sH.meleeT <= 0) {
                        sH.melee = 0;
                    }
                    break;
            }
        }
    }
    SwordArts(play, hero, input, ready);
}

extern "C" s32 GdfHero_TakeHit(Player* hero, PlayState* play) {
    Vec3f at = hero->actor.world.pos;
    s32 dmg = hero->actor.colChkInfo.damage;
    s32 div = Tune("hero.defence", 2.0f, 1, 16);

    if (sH.nayru > 0) {
        // Nayru's Love: nothing gets through
        Audio_PlayActorSound2(&hero->actor, NA_SE_IT_SHIELD_REFLECT_SW);
        Sparkles(play, &at, 6, 60, 120, 255);
        hero->actor.colChkInfo.damage = 0;
        return false;
    }
    if (dmg > 0) {
        dmg = MAX(1, (dmg + div - 1) / div); // double defence
    }
    if ((dmg >= hero->actor.colChkInfo.health) && sH.fairy) {
        // The fairy in his bottle brings him back
        sH.fairy = false;
        hero->actor.colChkInfo.health =
            (u8)MAX(1, (sH.maxHealth * Tune("hero.fairy_heal_percent", 50.0f, 1, 100)) / 100);
        hero->actor.colChkInfo.damage = 0;
        hero->invincibilityTimer = 40;
        Audio_PlayActorSound2(&hero->actor, NA_SE_EV_BUTTERFRY_TO_FAIRY); // (the fairy's heal sound loops)
        Audio_PlayActorSound2(&hero->actor, NA_SE_SY_HP_RECOVER);
        Sparkles(play, &at, 16, 255, 160, 255);
        return false;
    }
    hero->actor.colChkInfo.damage = (u8)dmg;
    if (dmg > 0) {
        sH.hurtT = 20;
    }
    return true;
}

extern "C" s32 GdfHero_Fallen(Player* hero, PlayState* play) {
    s16 t = ++sH.fallenT;
    bool turn = Phase2Due(play); // (beaten in the tower: phase 2's turn, not the end)

    if (sH.act != HA_NONE) {
        sH.act = HA_NONE;
        Player_SetModelGroup(hero, PLAYER_MODELGROUP_SWORD_AND_SHIELD);
    }
    hero->meleeWeaponQuads[0].base.atFlags &= ~AT_ON;
    hero->meleeWeaponQuads[1].base.atFlags &= ~AT_ON;
    hero->shieldQuad.base.atFlags &= ~AT_ON;
    hero->cylinder.base.acFlags &= ~AC_ON;
    if ((t == 1) && !turn) {
        GameInteractor_ExecuteOnEnemyDefeat(&hero->actor);
    }
    if ((t == 1) && turn) {
        GanondorfBossMusic_Preload("phase2");
    }
    if (t == 26) {
        Anim(play, hero, gPlayerAnim_link_normal_front_downA, false, -4.0f);
        Audio_PlayActorSound2(&hero->actor, NA_SE_VO_LI_DOWN);
    }
    if (t >= 26) {
        hero->stateFlags3 |= PLAYER_STATE3_PAUSE_ACTION_FUNC;
        hero->linearVelocity = 0.0f;
        LinkAnimation_Update(play, &hero->skelAnime);
    }
    if (t == 50) {
        Audio_PlayActorSound2(&GET_PLAYER(play)->actor, NA_SE_EN_GANON_LAUGH);
    }
    if (turn) {
        if ((t == 60) && !sTurn.on) {
            BeginTurn(play, hero);
        }
        if (sTurn.on) {
            TurnHero(play, hero);
        }
        if (t > 30000) {
            sH.fallenT = 100;
        }
        return true;
    }
    if (t == 70) {
        Audio_QueueSeqCmd(SEQ_PLAYER_BGM_MAIN << 24 | NA_BGM_BOSS_CLEAR);
    }
    // And the game's ending (as after Ganon: the Chamber of Sages, then the credits)
    if ((t == (s16)Tune("hero.ending_after", 300.0f, 80, 3000)) && Tune("hero.ending", 1.0f, 0, 1) &&
        (play->transitionTrigger == TRANS_TRIGGER_OFF)) {
        // (a fight from Malon's menu: back to Link's house, the playthrough going on. Ganondorf's age is left as it is)
        if (gGdfHeroFromMalon) {
            play->nextEntranceIndex = ENTR_LINKS_HOUSE_CHILD_SPAWN;
            gSaveContext.nextCutsceneIndex = 0;
        } else {
            play->nextEntranceIndex = ENTR_CHAMBER_OF_THE_SAGES_0;
            gSaveContext.nextCutsceneIndex = 0xFFF2;
        }
        gGdfHeroFromMalon = false;
        play->transitionTrigger = TRANS_TRIGGER_START;
        play->transitionType = TRANS_TYPE_FADE_WHITE;
    }
    if (t > 30000) {
        sH.fallenT = 100;
    }
    return true;
}

// The beam of light, and the Longshot's chain and tip
static void GdfHero_DrawArts(Player* hero, PlayState* play) {
    if (!sH.beamOn && !sH.hookOut) {
        return;
    }
    OPEN_DISPS(play->state.gfxCtx);
    Matrix_Push();
    if (sH.beamOn && (sH.beamDist > 1.0f)) {
        FrameInterpolation_RecordOpenChild(&sH.beamFrom, 0); // (its own, so the smoothing between frames knows it)
        u8 alpha = (u8)CLAMP(sH.beamScale * 100.0f * 255.0f, 0.0f, 255.0f);

        Gfx_SetupDL_25Xlu(play->state.gfxCtx);
        gSPSegment(POLY_XLU_DISP++, 0xC,
                   (uintptr_t)Gfx_TexScrollEx(play->state.gfxCtx, 0, (u8)(play->gameplayFrames * -0xF), 0x20, 0x40, 0,
                                              -0xF));
        // (the Light Arrow's gold)
        gDPSetPrimColor(POLY_XLU_DISP++, 0, 0, 255, 255, 190, alpha);
        gDPSetEnvColor(POLY_XLU_DISP++, 255, 190, 0, 128);
        Matrix_Translate(sH.beamFrom.x, sH.beamFrom.y, sH.beamFrom.z, MTXMODE_NEW);
        Matrix_RotateY(BINANG_TO_RAD(sH.beamYaw), MTXMODE_APPLY);
        Matrix_RotateX(BINANG_TO_RAD(sH.beamPitch), MTXMODE_APPLY);
        Matrix_RotateZ(sH.beamRoll, MTXMODE_APPLY);
        Matrix_Scale(sH.beamScale, sH.beamScale, (sH.beamDist * 0.01f * 98.0f) / 20000.0f, MTXMODE_APPLY);
        gSPMatrix(POLY_XLU_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_LOAD | G_MTX_MODELVIEW | G_MTX_NOPUSH);
        gSPDisplayList(POLY_XLU_DISP++, (Gfx*)gTwinrovaBeamDL);
        FrameInterpolation_RecordCloseChild();
    }
    if (sH.hookOut) {
        FrameInterpolation_RecordOpenChild(&sH.tip, 0);
        Vec3f hand = (hero->unk_3C8.y != 0.0f) ? hero->unk_3C8 : hero->actor.world.pos;
        f32 dx = hand.x - sH.tip.x;
        f32 dy = hand.y - sH.tip.y;
        f32 dz = hand.z - sH.tip.z;
        f32 xz = sqrtf(SQ(dx) + SQ(dz));

        Gfx_SetupDL_25Opa(play->state.gfxCtx);
        // The tip, pointing along the chain away from him
        Matrix_Translate(sH.tip.x, sH.tip.y, sH.tip.z, MTXMODE_NEW);
        Matrix_RotateY(Math_FAtan2F(-dx, -dz), MTXMODE_APPLY);
        Matrix_RotateX(Math_FAtan2F(dy, xz), MTXMODE_APPLY);
        Matrix_Scale(0.01f, 0.01f, 0.01f, MTXMODE_APPLY);
        gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(POLY_OPA_DISP++, (Gfx*)gLinkAdultHookshotTipDL);
        // The chain, from the tip back to his hand (as the game's hookshot draws it)
        Matrix_Translate(sH.tip.x, sH.tip.y, sH.tip.z, MTXMODE_NEW);
        Matrix_RotateY(Math_FAtan2F(dx, dz), MTXMODE_APPLY);
        Matrix_RotateX(Math_FAtan2F(-dy, xz), MTXMODE_APPLY);
        Matrix_Scale(0.015f, 0.015f, sqrtf(SQ(dy) + SQ(xz)) * 0.01f, MTXMODE_APPLY);
        gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(POLY_OPA_DISP++, (Gfx*)gLinkAdultHookshotChainDL);
        FrameInterpolation_RecordCloseChild();
    }
    Matrix_Pop();
    CLOSE_DISPS(play->state.gfxCtx);
}

extern "C" void GdfHero_Draw(Player* hero, PlayState* play) {
    s32 age = gSaveContext.linkAge;
    u8 bItem = gSaveContext.equips.buttonItems[0];
    bool fog = false;

    OPEN_DISPS(play->state.gfxCtx);
    func_80093C80(play);
    Gfx_SetupDL_25Xlu(play->state.gfxCtx);
    if (sH.hurtT > 0) {
        sH.hurtT--;
        hero->damageFlickerAnimCounter = (u8)(hero->damageFlickerAnimCounter + CLAMP(30 + sH.hurtT, 8, 40));
        POLY_OPA_DISP = Gfx_SetFog2(POLY_OPA_DISP, 255, 0, 0, 0, 0,
                                    4000 - (s32)(Math_CosS(hero->damageFlickerAnimCounter * 256) * 2000.0f));
        fog = true;
    } else if (sH.nayru > 0) {
        // Nayru's Love: a blue glow
        POLY_OPA_DISP = Gfx_SetFog2(POLY_OPA_DISP, 70, 130, 255, 0, 0,
                                    4300 - (s32)(Math_CosS((s16)(play->gameplayFrames * 0x600)) * 900.0f));
        fog = true;
    } else if (sLightHero) {
        // The Legendary Hero: the Light Arrow's gold about him, breathing
        POLY_OPA_DISP = Gfx_SetFog2(POLY_OPA_DISP, 255, 235, 150, 0, 0,
                                    4600 - (s32)(Math_CosS((s16)(play->gameplayFrames * 0x400)) * 500.0f));
        fog = true;
    }
    func_8002EBCC(&hero->actor, play, 0);
    func_8002ED80(&hero->actor, play, 0);
    gSPClearGeometryMode(POLY_OPA_DISP++, G_CULL_BOTH);
    gSPClearGeometryMode(POLY_XLU_DISP++, G_CULL_BOTH);
    // (adult Link's parts and the Master Sword, whatever the player is and has)
    gSaveContext.linkAge = LINK_AGE_ADULT;
    gSaveContext.equips.buttonItems[0] = ITEM_SWORD_MASTER;
    Player_DrawGameplay(play, hero, 0, gCullBackDList, Player_OverrideLimbDrawGameplayDefault);
    gSaveContext.equips.buttonItems[0] = bItem;
    gSaveContext.linkAge = age;
    if (fog) {
        POLY_OPA_DISP = Play_SetFog(play, POLY_OPA_DISP);
    }
    CLOSE_DISPS(play->state.gfxCtx);
    GdfHero_DrawArts(hero, play);
    DrawMedallions(play, hero);
}

extern "C" s32 GdfHero_OwnsMagic(Actor* magicParent) {
    if (magicParent == nullptr) {
        return false;
    }
    if (GdfHero_Is(magicParent)) {
        return true;
    }
    // (his spell and his arrows, still the things he cast and shot: their memory may be someone else's by now)
    if ((magicParent == sH.din) && (magicParent->id == ACTOR_MAGIC_FIRE) && (magicParent->update != nullptr)) {
        return true;
    }
    if (magicParent->id == ACTOR_EN_ARROW) {
        for (Actor* a : sH.arrows) {
            if ((a == magicParent) && (a->update != nullptr)) {
                return true;
            }
        }
    }
    return false;
}

extern "C" u8 GdfHero_DinDamage(void) {
    return (u8)Tune("hero.din_damage", 16.0f, 0, 255);
}

extern "C" s32 GdfHero_GanondorfStunned(void) {
    PlayState* play = gPlayState;

    return (play != nullptr) && ((u32)(play->gameplayFrames - sH.seenFrame) < 3) && ((sH.stunT > 0) || (sH.shockT > 0));
}

extern "C" s32 GdfHero_ShieldsGanondorf(PlayState* play) {
    return (play != nullptr) && ((u32)(play->gameplayFrames - sH.seenFrame) < 3) && sH.engaged && GanondorfAloft();
}

// Stunned: by a rally he loses or his own Big Magic, down on his knees once he lands; by a Light Arrow, the game's
// light show on him as he sinks to the floor (BossGanon_Player_LightStun), down for longer
static void StunGanondorf(PlayState* play, bool light) {
    Player* player = GET_PLAYER(play);
    Vec3f chest = player->actor.world.pos;

    if (!Classic() || (sH.stunT > 0) || BossGanon_Player_LightStunned()) {
        return;
    }
    chest.y += 60.0f;
    // His own light (a rally lost, his Big Magic returned): as in the game, he hangs there shocked, and only now
    // can a Light Arrow bring him down
    if (!light && (Tune("hero.light_needs_shock", 1.0f, 0, 1) != 0)) {
        if (sH.shockT == 0) {
            sH.shockT = (s16)Tune("hero.shock_frames", 90.0f, 10, 2000);
            EffectSsHitMark_SpawnFixedScale(play, 3, &chest);
            BossGanon_Player_StartBallShock(sH.shockT);
        }
        return;
    }
    EffectSsHitMark_SpawnFixedScale(play, 3, &chest);
    PlayAsGanondorf_KnockOutOfAir();
    if (light && (Tune("hero.light_show", 1.0f, 0, 1) != 0)) {
        s16 down = (s16)Tune("hero.light_stun_frames", 90.0f, 10, 2000); // (panting on the floor)

        // (the Hero's window: the fall, the time down, and the rise)
        sH.stunT = (s16)(down + Tune("hero.light_stun_extra", 100.0f, 0, 2000));
        BossGanon_Player_StartLightStun(down);
        return;
    }
    sH.stunT = (s16)Tune("hero.stun_frames", 170.0f, 20, 2000);
    Audio_PlayActorSound2(&player->actor, NA_SE_EN_GANON_DAMAGE2);
    BossGanon_Player_CsStagger(sH.stunT); // (down on his knees once he lands)
}

extern "C" void GdfHero_StunGanondorf(PlayState* play) {
    StunGanondorf(play, false);
}

extern "C" s32 GdfHero_IntroRunning(void) {
    return sIntro.active;
}
