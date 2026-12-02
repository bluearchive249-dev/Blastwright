// Copyright (c) 2026 Grimsfrost. All rights reserved. No copying, editing or additions, by people or AI tools, without the author's written consent. See AI-POLICY.md.
// SoH: "Play as Ganondorf", the Light arena (the Hero's second phase). In the blank area the Map Editor's custom areas
// use (SCENE_SASATEST), built from the game's own pieces:
//  - the ground and the six Sages' daises: the Chamber of Sages' own collision, spread five times as wide (x and z;
//    heights as they are), its slopes and walls given their new facing;
//  - drawn: the Chamber's platform (its room's model) spread the same way, the Chamber's sky round it all, and a ring
//    of the Temple of Time's pillars (from its entrance hall) round the rim.
// Every size and place is a "arena.*" tuning key.
#include "soh/ActorDB.h"
#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/ResourceManagerHelpers.h"
#include "soh/ShipInit.hpp"
#include "soh/frame_interpolation.h"
#include <vector>
#include <cmath>

extern "C" {
#include "z64.h"
#include "macros.h"
#include "functions.h"
#include "variables.h"
#include "GanondorfTuning.h"
#include "GanondorfLightArena.h"
extern PlayState* gPlayState;
}

// The game's own pieces (resource names)
#define ARENA_COL "__OTR__scenes/shared/kenjyanoma_scene/kenjyanoma_sceneCollisionHeader_00359C"
#define ARENA_PLATFORM_DL "__OTR__scenes/shared/kenjyanoma_scene/kenjyanoma_room_0DL_001608"
#define ARENA_SKY_DL "__OTR__scenes/shared/kenjyanoma_scene/kenjyanoma_room_0DL_010CD8"
#define ARENA_PILLAR_DL "__OTR__scenes/shared/tokinoma_scene/tokinoma_room_1DL_0010E0"
// (that pillar stands in the Temple's entrance hall, its foot at x -400, y -40, z 1761)
#define PILLAR_X -400.0f
#define PILLAR_Y -40.0f
#define PILLAR_Z 1761.5f

namespace {
bool sActive = false;
bool sWithHero = false;
s16 sActorId = -1;
bool sSpawned = false;

std::vector<Vec3s> sVtx;
std::vector<CollisionPoly> sPolys;

f32 Spread() {
    return GdfTune("arena.spread", 5.0f);
}
} // namespace

extern "C" s32 GdfArena_Active(void) {
    return sActive;
}

// The Chamber's collision, spread out: its points moved, each poly's facing and distance worked out again
extern "C" void GdfArena_MakeCollision(CollisionHeader* header) {
    CollisionHeader* src = ResourceMgr_LoadColByName(ARENA_COL);
    f32 k = Spread();

    if ((header == nullptr) || (src == nullptr)) {
        return;
    }
    sVtx.assign(src->vtxList, src->vtxList + src->numVertices);
    for (Vec3s& v : sVtx) {
        v.x = (s16)CLAMP(v.x * k, -32000.0f, 32000.0f);
        v.z = (s16)CLAMP(v.z * k, -32000.0f, 32000.0f);
    }
    sPolys.assign(src->polyList, src->polyList + src->numPolygons);
    for (CollisionPoly& p : sPolys) {
        const Vec3s& a = sVtx[p.flags_vIA & 0x1FFF];
        // (its facing, spread with it: the original's, its x and z divided by the spread, so floors stay floors
        // facing up and walls keep facing out)
        f32 nx = (f32)p.normal.x / k, ny = (f32)p.normal.y, nz = (f32)p.normal.z / k;
        f32 l = sqrtf(SQ(nx) + SQ(ny) + SQ(nz));

        if (l < 0.0001f) {
            continue;
        }
        nx /= l;
        ny /= l;
        nz /= l;
        p.normal.x = (s16)(nx * 32767.0f);
        p.normal.y = (s16)(ny * 32767.0f);
        p.normal.z = (s16)(nz * 32767.0f);
        p.dist = (s16)CLAMP(-(nx * a.x + ny * a.y + nz * a.z), -32768.0f, 32767.0f);
    }
    header->vtxList = sVtx.data();
    header->numVertices = (u16)sVtx.size();
    header->polyList = sPolys.data();
    header->numPolygons = (u16)sPolys.size();
    header->surfaceTypeList = src->surfaceTypeList;
    header->numWaterBoxes = 0;
    header->minBounds = { (s16)CLAMP(src->minBounds.x * k - 200.0f, -32000.0f, 0.0f), (s16)(src->minBounds.y - 2000),
                          (s16)CLAMP(src->minBounds.z * k - 200.0f, -32000.0f, 0.0f) };
    header->maxBounds = { (s16)CLAMP(src->maxBounds.x * k + 200.0f, 0.0f, 32000.0f), (s16)(src->maxBounds.y + 4000),
                          (s16)CLAMP(src->maxBounds.z * k + 200.0f, 0.0f, 32000.0f) };
}

// (outside the namespace: the draw macros)
static void Arena_Draw(Actor* thisx, PlayState* play) {
    f32 k = Spread();
    f32 sky = GdfTune("arena.sky_scale", 4.0f);
    s32 n = (s32)GdfTune("arena.pillars", 16.0f);
    f32 r = GdfTune("arena.pillar_radius", 7300.0f);
    f32 ps = GdfTune("arena.pillar_scale", 3.0f);

    u32 frames = play->gameplayFrames;

    OPEN_DISPS(play->state.gfxCtx);
    // The Chamber of Sages' own animation and colours (its scene sets them, z_scene_table.c func_8009A798): its glowing
    // water rolling, its sky drifting
    gSPSegment(POLY_XLU_DISP++, 0x08, (uintptr_t)Gfx_TexScrollEx(play->state.gfxCtx, 0, (frames * 2) % 256, 64, 64, 0, 2));
    gSPSegment(POLY_OPA_DISP++, 0x08, (uintptr_t)Gfx_TexScrollEx(play->state.gfxCtx, 0, (frames * 2) % 256, 64, 64, 0, 2));
    gSPSegment(POLY_OPA_DISP++, 0x0A,
               (uintptr_t)Gfx_TwoTexScrollEx(play->state.gfxCtx, 0, 127 - frames % 128, frames % 128, 32, 32, 1,
                                             frames % 128, frames % 128, 32, 32, -1, 1, 1, 1));
    gSPSegment(POLY_XLU_DISP++, 0x0A,
               (uintptr_t)Gfx_TwoTexScrollEx(play->state.gfxCtx, 0, 127 - frames % 128, frames % 128, 32, 32, 1,
                                             frames % 128, frames % 128, 32, 32, -1, 1, 1, 1));
    gSPSegment(POLY_XLU_DISP++, 0x09,
               (uintptr_t)Gfx_TwoTexScrollEx(play->state.gfxCtx, 0, 127 - frames % 128, frames % 256, 32, 64, 1, 0, 0,
                                             32, 128, -1, 1, 0, 0));
    gSPSegment(POLY_OPA_DISP++, 0x09,
               (uintptr_t)Gfx_TwoTexScrollEx(play->state.gfxCtx, 0, 127 - frames % 128, frames % 256, 32, 64, 1, 0, 0,
                                             32, 128, -1, 1, 0, 0));
    gDPPipeSync(POLY_OPA_DISP++);
    gDPSetEnvColor(POLY_OPA_DISP++, 128, 128, 128, 128);
    gDPPipeSync(POLY_XLU_DISP++);
    gDPSetEnvColor(POLY_XLU_DISP++, 128, 128, 128, 128);
    // The Chamber's sky, round it all (drawn see-through, as the Chamber draws it)
    Gfx_SetupDL_25Xlu(play->state.gfxCtx);
    gDPSetEnvColor(POLY_XLU_DISP++, 128, 128, 128, 128);
    Matrix_Translate(0.0f, GdfTune("arena.sky_y", 0.0f), 0.0f, MTXMODE_NEW);
    Matrix_Scale(sky, sky, sky, MTXMODE_APPLY);
    gSPMatrix(POLY_XLU_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
    gSPDisplayList(POLY_XLU_DISP++, (Gfx*)ARENA_SKY_DL);
    // The platform, spread out (not taller)
    Gfx_SetupDL_25Opa(play->state.gfxCtx);
    gDPSetEnvColor(POLY_OPA_DISP++, 128, 128, 128, 128);
    Matrix_Translate(0.0f, 0.0f, 0.0f, MTXMODE_NEW);
    Matrix_Scale(k, 1.0f, k, MTXMODE_APPLY);
    gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
    gSPDisplayList(POLY_OPA_DISP++, (Gfx*)ARENA_PLATFORM_DL);
    // The Temple of Time's pillars, in a ring round the rim, in the Temple's own light (its scene's colours,
    // func_80099BD8, by day)
    {
        Gfx* d = (Gfx*)Graph_Alloc(play->state.gfxCtx, 18 * sizeof(Gfx));

        gSPSegment(POLY_OPA_DISP++, 0x08, (uintptr_t)d);
        gSPSegment(POLY_XLU_DISP++, 0x08, (uintptr_t)d);
        gDPSetPrimColor(d++, 0, 0, 255, 255, 255, 255);
        gSPEndDisplayList(d++);
        gSPSegment(POLY_OPA_DISP++, 0x09, (uintptr_t)d);
        gSPSegment(POLY_XLU_DISP++, 0x09, (uintptr_t)d);
        gDPSetPrimColor(d++, 0, 0, 76, 76, 76, 255);
        gSPEndDisplayList(d++);
        gSPSegment(POLY_OPA_DISP++, 0x0A, (uintptr_t)d);
        gSPSegment(POLY_XLU_DISP++, 0x0A, (uintptr_t)d);
        gDPPipeSync(d++);
        gDPSetEnvColor(d++, 0, 0, 0, 0);
        gSPEndDisplayList(d++);
        gSPSegment(POLY_OPA_DISP++, 0x0B, (uintptr_t)d);
        gSPSegment(POLY_XLU_DISP++, 0x0B, (uintptr_t)d);
        gDPSetPrimColor(d++, 0, 0, 89, 89, 89, 255);
        gDPPipeSync(d++);
        gDPSetEnvColor(d++, 0, 0, 0, 0);
        gSPEndDisplayList(d++);
        gSPSegment(POLY_OPA_DISP++, 0x0C, (uintptr_t)d);
        gSPSegment(POLY_XLU_DISP++, 0x0C, (uintptr_t)d);
        gDPSetPrimColor(d++, 0, 0, 255, 255, 255, 255);
        gDPPipeSync(d++);
        gDPSetEnvColor(d++, 0, 0, 0, 0);
        gSPEndDisplayList(d++);
        gSPSegment(POLY_OPA_DISP++, 0x0D, (uintptr_t)d);
        gSPSegment(POLY_XLU_DISP++, 0x0D, (uintptr_t)d);
        gDPPipeSync(d++);
        gDPSetEnvColor(d++, 0, 0, 0, 0);
        gSPEndDisplayList(d++);
    }
    for (s32 i = 0; i < n; i++) {
        f32 a = (f32)((2.0f * M_PI * i) / MAX(n, 1));

        Gfx_SetupDL_25Opa(play->state.gfxCtx);
        Matrix_Translate(sinf(a) * r, GdfTune("arena.pillar_y", 0.0f), cosf(a) * r, MTXMODE_NEW);
        Matrix_RotateY(a, MTXMODE_APPLY);
        Matrix_Scale(ps, ps, ps, MTXMODE_APPLY);
        Matrix_Translate(-PILLAR_X, -PILLAR_Y, -PILLAR_Z, MTXMODE_APPLY);
        gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(POLY_OPA_DISP++, (Gfx*)ARENA_PILLAR_DL);
    }
    CLOSE_DISPS(play->state.gfxCtx);
}

namespace {

void Arena_Init(Actor* thisx, PlayState* play) {
    thisx->room = -1;
}

void Arena_Update(Actor* thisx, PlayState* play) {
}

void SpawnArena() {
    PlayState* play = gPlayState;

    if (!sActive || sSpawned || (play == nullptr) || (play->sceneNum != SCENE_SASATEST)) {
        return;
    }
    if (sActorId < 0) {
        ActorDBInit init;
        init.name = "Gdf_LightArena";
        init.desc = "Play as Ganondorf: the Light arena's models";
        init.category = ACTORCAT_BG;
        init.flags = ACTOR_FLAG_UPDATE_CULLING_DISABLED | ACTOR_FLAG_DRAW_CULLING_DISABLED;
        init.objectId = OBJECT_GAMEPLAY_KEEP;
        init.instanceSize = sizeof(Actor);
        init.init = Arena_Init;
        init.update = Arena_Update;
        init.draw = Arena_Draw;
        sActorId = (s16)ActorDB::Instance->AddEntry(init).entry.id;
    }
    Actor_Spawn(&play->actorCtx, play, sActorId, 0.0f, 0.0f, 0.0f, 0, 0, 0, 0);
    sSpawned = true;
}

void RegisterLightArena() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSceneInit>([](int16_t scene) {
        sSpawned = false;
        if (scene != SCENE_SASATEST) {
            sActive = false; // (left it)
        }
    });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPlayerUpdate>([]() { SpawnArena(); });
}

RegisterShipInitFunc initFunc(RegisterLightArena, {});

} // namespace

void GdfHero_ArenaArrival(s32 withHero); // (GanondorfHeroLink.cpp: the Hero waits there)

extern "C" void GdfArena_Enter(PlayState* play, s32 hero) {
    sActive = true;
    sWithHero = hero != 0;
    GdfHero_ArenaArrival(hero);
    play->nextEntranceIndex = ENTR_SASATEST_0;
    gSaveContext.nextCutsceneIndex = 0;
    play->transitionTrigger = TRANS_TRIGGER_START;
    play->transitionType = TRANS_TYPE_FADE_WHITE;
}
