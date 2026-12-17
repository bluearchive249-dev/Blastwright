// Copyright (c) 2026 Grimsfrost. All rights reserved. No copying, editing or additions, by people or AI tools, without the author's written consent. See AI-POLICY.md.
// Play as Ganondorf: Ganondorf Studio, the game editor (Dev Tools > Ganondorf Studio; opened straight from the
// Workshop too). Everything works on the live game, in the area being played:
//  - View: the Studio's own camera (fly anywhere, or look straight down from overhead), the area's actors marked in
//    the game view: click one to select it, drag it to move it (Shift: up and down), Q / E or the wheel with R held to
//    turn it; kept in the area's layout (the Map Editor's), as the Map Editor keeps them
//  - Areas: every area of the game, every way in; warp to any of them
//  - Sounds: every sound effect, by kind and by who makes it (Link, Navi, the people, the enemies and bosses...), to
//    play, and to swap for another (everywhere, saved)
//  - Music: every piece of music, to play; an area's own music changed (or silenced)
//  - Cameras: camera spots: walk into one and the camera holds the shot it was set to (fixed, or watching him)
//  - Cutscenes: made on a timeline: camera shots, text boxes, sounds, music, actors and Link moving; played when the
//    area loads, when he walks into a spot, or from the Studio
//  - Map Editor: the Map Editor itself, all of it, inside the Studio (its selection is the Studio's)
// The Studio's own things are kept per area in mods/studio/ (JSON, readable and editable by hand); the sound swaps in
// mods/studio/sounds.json. The game's own data is never changed.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include <fast/Fast3dWindow.h>
#include <fast/interpreter.h>
#include <ship/Context.h>
#include <ship/window/Window.h>
#include <ship/window/gui/Gui.h>
#include <ship/window/gui/GuiWindow.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/Enhancements/custom-message/CustomMessageManager.h"
#include "soh/ShipInit.hpp"
#include "soh/ResourceManagerHelpers.h"
#include "soh/cvar_prefixes.h"
#include "soh/util.h"
#include <libultraship/bridge/consolevariablebridge.h>

extern "C" {
#include "z64.h"
#include "macros.h"
#include "functions.h"
#include "variables.h"
#include "seqcmd.h"
#include "GanondorfTuning.h"
extern PlayState* gPlayState;
}

#include "GanondorfStudio.h"
#include "GanondorfStudioSounds.h"

namespace {

using json = nlohmann::json;

const u16 kStudioTextId = 0x7A70; // (a text id the game doesn't use: the Studio's cutscene text boxes)

// ---- Where things are kept ----

std::string StudioDir() {
    return Ship::Context::GetPathRelativeToAppDirectory("mods/studio");
}

std::string AreaKey(PlayState* play) {
    std::string name = SohUtils::GetSceneName(play->sceneNum);
    std::string safe;
    for (char c : name) {
        safe += std::isalnum((unsigned char)c) ? c : '_';
    }
    return std::to_string(play->sceneNum) + "_" + safe + "_setup" + std::to_string(gSaveContext.sceneLayer);
}

json V3(const Vec3f& v) {
    return json::array({ v.x, v.y, v.z });
}

Vec3f ReadV3(const json& j, const char* key, Vec3f def = { 0.0f, 0.0f, 0.0f }) {
    if (j.contains(key) && j[key].is_array() && (j[key].size() == 3)) {
        return { j[key][0].get<f32>(), j[key][1].get<f32>(), j[key][2].get<f32>() };
    }
    return def;
}

template <typename T> T Get(const json& j, const char* key, T def) {
    try {
        if (j.contains(key)) {
            return j[key].get<T>();
        }
    } catch (...) {
    }
    return def;
}

// ---- The area's Studio things ----

struct CamSpot {
    std::string name = "Camera spot";
    Vec3f eye = { 0.0f, 0.0f, 0.0f };
    Vec3f at = { 0.0f, 0.0f, 0.0f };
    f32 fov = 60.0f;
    Vec3f zone = { 0.0f, 0.0f, 0.0f };
    f32 radius = 150.0f;
    f32 height = 250.0f;
    bool watch = false; // looks at him wherever he goes in the zone (from the shot's own place)
    bool on = true;
};

struct CamKey {
    s32 frame = 0;
    Vec3f eye = { 0.0f, 0.0f, 0.0f };
    Vec3f at = { 0.0f, 0.0f, 0.0f };
    f32 fov = 60.0f;
};
struct TextKey {
    s32 frame = 0;
    std::string text = "...";
    bool wait = true; // (the cutscene holds until it's closed)
};
struct SfxKey {
    s32 frame = 0;
    u16 sfx = NA_SE_SY_CORRECT_CHIME;
};
struct MusicKey {
    s32 frame = 0;
    s32 seq = -1; // -1 stops the music
};
// An actor (or Link) moved: found by its kind and where it started out when the cutscene starts
struct MoveKey {
    s32 frame = 0;
    bool player = false;
    s16 actorId = 0;
    Vec3f home = { 0.0f, 0.0f, 0.0f };
    Vec3f pos = { 0.0f, 0.0f, 0.0f };
    s16 yaw = 0;
};

enum CsTrigger { CS_MANUAL, CS_ON_LOAD, CS_ZONE, CS_TRIGGER_COUNT };
const char* sCsTriggerNames[CS_TRIGGER_COUNT] = { "Only from the Studio", "When the area loads",
                                                   "When he walks into its zone" };

struct Cutscene {
    std::string name = "Cutscene";
    s32 length = 300;
    int trigger = CS_MANUAL;
    bool once = true;       // (once each time the area loads)
    Vec3f zone = { 0.0f, 0.0f, 0.0f };
    f32 radius = 120.0f;
    bool letterbox = true;
    bool holdActors = true; // the actors it moves hold still otherwise (their own ways off meanwhile)
    std::vector<CamKey> cams;
    std::vector<TextKey> texts;
    std::vector<SfxKey> sfx;
    std::vector<MusicKey> music;
    std::vector<MoveKey> moves;
};

struct AreaStudio {
    std::vector<CamSpot> spots;
    std::vector<Cutscene> cutscenes;
    s32 music = -1; // -1 the area's own; -2 none; else a piece of music
};

AreaStudio sArea;
std::string sAreaKey;
bool sAreaDirty = false;
std::string sStatus;

std::map<u16, u16> sSfxSwap; // a sound effect, and the one played in its place
bool sSfxDirty = false;
bool sSfxBypass = false;     // (the Sounds tab playing a sound as it is, not as it's swapped)

std::string AreaPath() {
    return StudioDir() + "/" + sAreaKey + ".json";
}

json CamKeyJ(const CamKey& k) {
    return { { "frame", k.frame }, { "eye", V3(k.eye) }, { "at", V3(k.at) }, { "fov", k.fov } };
}

void SaveArea() {
    if (sAreaKey.empty()) {
        return;
    }
    json j;
    j["music"] = sArea.music;
    j["spots"] = json::array();
    for (auto& s : sArea.spots) {
        j["spots"].push_back({ { "name", s.name },
                               { "eye", V3(s.eye) },
                               { "at", V3(s.at) },
                               { "fov", s.fov },
                               { "zone", V3(s.zone) },
                               { "radius", s.radius },
                               { "height", s.height },
                               { "watch", s.watch },
                               { "on", s.on } });
    }
    j["cutscenes"] = json::array();
    for (auto& c : sArea.cutscenes) {
        json cj = { { "name", c.name },     { "length", c.length },         { "trigger", c.trigger },
                    { "once", c.once },     { "zone", V3(c.zone) },         { "radius", c.radius },
                    { "letterbox", c.letterbox }, { "holdActors", c.holdActors } };
        cj["cams"] = json::array();
        for (auto& k : c.cams) {
            cj["cams"].push_back(CamKeyJ(k));
        }
        cj["texts"] = json::array();
        for (auto& k : c.texts) {
            cj["texts"].push_back({ { "frame", k.frame }, { "text", k.text }, { "wait", k.wait } });
        }
        cj["sfx"] = json::array();
        for (auto& k : c.sfx) {
            cj["sfx"].push_back({ { "frame", k.frame }, { "sfx", k.sfx } });
        }
        cj["music"] = json::array();
        for (auto& k : c.music) {
            cj["music"].push_back({ { "frame", k.frame }, { "seq", k.seq } });
        }
        cj["moves"] = json::array();
        for (auto& k : c.moves) {
            cj["moves"].push_back({ { "frame", k.frame },
                                    { "player", k.player },
                                    { "actor", k.actorId },
                                    { "home", V3(k.home) },
                                    { "pos", V3(k.pos) },
                                    { "yaw", k.yaw } });
        }
        j["cutscenes"].push_back(cj);
    }
    try {
        std::filesystem::create_directories(StudioDir());
        std::ofstream f(AreaPath());
        f << j.dump(2);
        sAreaDirty = false;
        sStatus = "Saved " + sAreaKey + ".json";
    } catch (...) {
        sStatus = "Couldn't save the area's Studio file";
    }
}

void LoadArea(PlayState* play) {
    sArea = AreaStudio();
    sAreaKey = AreaKey(play);
    sAreaDirty = false;
    std::ifstream f(AreaPath());
    if (!f.good()) {
        return;
    }
    try {
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        json j = json::parse(text, nullptr, true, true);
        sArea.music = Get<s32>(j, "music", -1);
        for (auto& sj : j.value("spots", json::array())) {
            CamSpot s;
            s.name = Get<std::string>(sj, "name", s.name);
            s.eye = ReadV3(sj, "eye");
            s.at = ReadV3(sj, "at");
            s.fov = Get<f32>(sj, "fov", 60.0f);
            s.zone = ReadV3(sj, "zone");
            s.radius = Get<f32>(sj, "radius", 150.0f);
            s.height = Get<f32>(sj, "height", 250.0f);
            s.watch = Get<bool>(sj, "watch", false);
            s.on = Get<bool>(sj, "on", true);
            sArea.spots.push_back(s);
        }
        for (auto& cj : j.value("cutscenes", json::array())) {
            Cutscene c;
            c.name = Get<std::string>(cj, "name", c.name);
            c.length = CLAMP(Get<s32>(cj, "length", 300), 1, 36000);
            c.trigger = CLAMP(Get<int>(cj, "trigger", 0), 0, CS_TRIGGER_COUNT - 1);
            c.once = Get<bool>(cj, "once", true);
            c.zone = ReadV3(cj, "zone");
            c.radius = Get<f32>(cj, "radius", 120.0f);
            c.letterbox = Get<bool>(cj, "letterbox", true);
            c.holdActors = Get<bool>(cj, "holdActors", true);
            for (auto& k : cj.value("cams", json::array())) {
                c.cams.push_back({ Get<s32>(k, "frame", 0), ReadV3(k, "eye"), ReadV3(k, "at"), Get<f32>(k, "fov", 60.0f) });
            }
            for (auto& k : cj.value("texts", json::array())) {
                c.texts.push_back({ Get<s32>(k, "frame", 0), Get<std::string>(k, "text", ""), Get<bool>(k, "wait", true) });
            }
            for (auto& k : cj.value("sfx", json::array())) {
                c.sfx.push_back({ Get<s32>(k, "frame", 0), Get<u16>(k, "sfx", 0) });
            }
            for (auto& k : cj.value("music", json::array())) {
                c.music.push_back({ Get<s32>(k, "frame", 0), Get<s32>(k, "seq", -1) });
            }
            for (auto& k : cj.value("moves", json::array())) {
                MoveKey m;
                m.frame = Get<s32>(k, "frame", 0);
                m.player = Get<bool>(k, "player", false);
                m.actorId = Get<s16>(k, "actor", 0);
                m.home = ReadV3(k, "home");
                m.pos = ReadV3(k, "pos");
                m.yaw = Get<s16>(k, "yaw", 0);
                c.moves.push_back(m);
            }
            sArea.cutscenes.push_back(c);
        }
    } catch (...) {
        sStatus = "The area's Studio file has an error (" + sAreaKey + ".json): left as it is";
    }
}

void SaveSounds() {
    json j = json::object();
    for (auto& [from, to] : sSfxSwap) {
        char k[8];
        snprintf(k, sizeof(k), "%04X", from);
        j[k] = to;
    }
    try {
        std::filesystem::create_directories(StudioDir());
        std::ofstream f(StudioDir() + "/sounds.json");
        f << j.dump(2);
        sSfxDirty = false;
    } catch (...) {
        sStatus = "Couldn't save the sound swaps";
    }
}

void LoadSounds() {
    sSfxSwap.clear();
    std::ifstream f(StudioDir() + "/sounds.json");
    if (!f.good()) {
        return;
    }
    try {
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        json j = json::parse(text, nullptr, true, true);
        for (auto& [k, v] : j.items()) {
            sSfxSwap[(u16)std::stoul(k, nullptr, 16)] = v.get<u16>();
        }
    } catch (...) {
        sStatus = "mods/studio/sounds.json has an error: no sound swaps";
    }
}

// ---- The game view: where it is on screen, the world in it ----

struct GameView {
    bool ok = false;
    ImVec2 pos, size;
    f32 k = 1.0f; // (the game draws for 4:3; the screen's own width narrows it to fit)
};

GameView ViewRect() {
    GameView v;
    auto wnd = std::dynamic_pointer_cast<Fast::Fast3dWindow>(Ship::Context::GetRawInstance()->GetWindow());
    std::shared_ptr<Fast::Interpreter> in = wnd ? wnd->GetInterpreterWeak().lock() : nullptr;
    if ((in == nullptr) || (in->mGameWindowViewport.width == 0) || (in->mGameWindowViewport.height == 0)) {
        return v;
    }
    ImVec2 origin = ImGui::GetMainViewport()->Pos;
    v.pos = { origin.x + in->mGameWindowViewport.x, origin.y + in->mGameWindowViewport.y };
    v.size = { (f32)in->mGameWindowViewport.width, (f32)in->mGameWindowViewport.height };
    f32 aspect = ((in->mCurDimensions.width > 0) && (in->mCurDimensions.height > 0))
                     ? (f32)in->mCurDimensions.width / (f32)in->mCurDimensions.height
                     : v.size.x / v.size.y;
    v.k = (4.0f / 3.0f) / aspect;
    v.ok = true;
    return v;
}

bool ToScreen(PlayState* play, const GameView& v, Vec3f world, ImVec2* out) {
    Vec3f clip;
    f32 w;
    SkinMatrix_Vec3fMtxFMultXYZW(&play->viewProjectionMtxF, &world, &clip, &w);
    if (w < 1.0f) {
        return false; // (behind the camera)
    }
    f32 nx = (clip.x / w) * v.k, ny = clip.y / w;
    out->x = v.pos.x + (nx + 1.0f) * 0.5f * v.size.x;
    out->y = v.pos.y + (1.0f - ny) * 0.5f * v.size.y;
    return (nx > -1.2f) && (nx < 1.2f) && (ny > -1.2f) && (ny < 1.2f);
}

// The line through the world under a point of the game view
bool MouseRay(PlayState* play, const GameView& v, ImVec2 m, Vec3f* from, Vec3f* dir) {
    MtxF inv;
    if (SkinMatrix_Invert(&play->viewProjectionMtxF, &inv) == 2) {
        return false;
    }
    f32 nx = ((m.x - v.pos.x) / v.size.x * 2.0f - 1.0f) / v.k;
    f32 ny = 1.0f - (m.y - v.pos.y) / v.size.y * 2.0f;
    Vec3f a = { nx, ny, 0.0f }, b = { nx, ny, 0.9f }, wa, wb;
    f32 w1, w2;
    SkinMatrix_Vec3fMtxFMultXYZW(&inv, &a, &wa, &w1);
    SkinMatrix_Vec3fMtxFMultXYZW(&inv, &b, &wb, &w2);
    if ((fabsf(w1) < 1e-6f) || (fabsf(w2) < 1e-6f)) {
        return false;
    }
    wa = { wa.x / w1, wa.y / w1, wa.z / w1 };
    wb = { wb.x / w2, wb.y / w2, wb.z / w2 };
    Vec3f d = { wb.x - wa.x, wb.y - wa.y, wb.z - wa.z };
    f32 len = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len < 1e-4f) {
        return false;
    }
    *from = wa;
    *dir = { d.x / len, d.y / len, d.z / len };
    return true;
}

bool RayToHeight(Vec3f from, Vec3f dir, f32 y, Vec3f* out) {
    if (fabsf(dir.y) < 1e-4f) {
        return false;
    }
    f32 t = (y - from.y) / dir.y;
    if (t < 0.0f) {
        return false;
    }
    *out = { from.x + dir.x * t, y, from.z + dir.z * t };
    return true;
}

// Where the line meets the area's ground or walls
bool RayToWorld(PlayState* play, Vec3f from, Vec3f dir, Vec3f* out) {
    CollisionPoly* poly;
    s32 bgId;
    Vec3f to = { from.x + dir.x * 30000.0f, from.y + dir.y * 30000.0f, from.z + dir.z * 30000.0f };
    return BgCheck_EntityLineTest1(&play->colCtx, &from, &to, out, &poly, true, true, true, true, &bgId);
}

f32 FloorUnder(PlayState* play, Vec3f at) {
    CollisionPoly* poly;
    at.y += 50.0f;
    return BgCheck_EntityRaycastFloor1(&play->colCtx, &poly, &at);
}

bool IsLive(PlayState* play, Actor* a) {
    if ((play == nullptr) || (a == nullptr)) {
        return false;
    }
    for (int c = 0; c < ACTORCAT_MAX; c++) {
        for (Actor* x = play->actorCtx.actorLists[c].head; x != nullptr; x = x->next) {
            if (x == a) {
                return x->update != nullptr;
            }
        }
    }
    return false;
}

const ImU32 sCatColor[ACTORCAT_MAX] = {
    IM_COL32(160, 160, 160, 220), // switch
    IM_COL32(120, 120, 200, 220), // bg
    IM_COL32(80, 255, 80, 255),   // player
    IM_COL32(255, 140, 0, 220),   // explosive
    IM_COL32(80, 200, 255, 220),  // npc
    IM_COL32(255, 60, 60, 230),   // enemy
    IM_COL32(200, 200, 120, 220), // prop
    IM_COL32(255, 220, 80, 220),  // item action
    IM_COL32(160, 120, 255, 220), // misc
    IM_COL32(255, 0, 160, 240),   // boss
    IM_COL32(180, 255, 180, 220), // door
    IM_COL32(255, 200, 120, 220), // chest
};
const char* sCatNames[ACTORCAT_MAX] = { "Switch", "Background", "Player", "Explosive", "Person", "Enemy",
                                        "Prop",   "Item action", "Misc",  "Boss",      "Door",   "Chest" };

// ---- The Studio's camera (its view, a camera spot, a cutscene) ----

enum CamOwner { OWN_NONE, OWN_EDITOR, OWN_SPOT, OWN_CUTSCENE, OWN_GAMECS };
s16 sCam = 0;
s16 sPrevCam = CAM_ID_MAIN; // (the camera that was showing before the Studio's: the game's own, or a cutscene's)
int sCamOwner = OWN_NONE;

void StudioCamera(PlayState* play, int owner, Vec3f eye, Vec3f at, f32 fov) {
    if (sCam == 0) {
        sCam = Play_CreateSubCamera(play);
        if (sCam == 0) {
            return;
        }
        sPrevCam = play->activeCamera;
        if ((sPrevCam < 0) || (sPrevCam >= NUM_CAMS) || (play->cameraPtrs[sPrevCam] == nullptr)) {
            sPrevCam = CAM_ID_MAIN;
        }
        Play_ChangeCameraStatus(play, sPrevCam, CAM_STAT_WAIT);
        Play_ChangeCameraStatus(play, sCam, CAM_STAT_ACTIVE);
    }
    sCamOwner = owner;
    Play_CameraSetAtEye(play, sCam, &at, &eye);
    Play_CameraSetFov(play, sCam, fov);
}

void StudioCameraOff(PlayState* play) {
    if ((sCam != 0) && (play != nullptr)) {
        s16 back = ((sPrevCam >= 0) && (sPrevCam < NUM_CAMS) && (play->cameraPtrs[sPrevCam] != nullptr)) ? sPrevCam
                                                                                                         : CAM_ID_MAIN;
        Play_ChangeCameraStatus(play, back, CAM_STAT_ACTIVE);
        Play_ClearCamera(play, sCam);
    }
    sCam = 0;
    sCamOwner = OWN_NONE;
}

// The editor's view
enum EdCam { ED_GAME, ED_FLY, ED_OVERHEAD };
int sEdCam = ED_GAME;
Vec3f sEdEye = { 0.0f, 300.0f, 0.0f };
f32 sEdYaw = 0.0f, sEdPitch = -0.4f; // (radians)
f32 sEdFov = 60.0f;
Vec3f sOverTarget = { 0.0f, 0.0f, 0.0f };
f32 sOverHeight = 1200.0f;
f32 sFlySpeed = 20.0f;
bool sEdSeeded = false;

Vec3f EdForward() {
    return { sinf(sEdYaw) * cosf(sEdPitch), sinf(sEdPitch), cosf(sEdYaw) * cosf(sEdPitch) };
}

void SeedEditorCamera(PlayState* play) {
    // (from the shot showing now: the game's camera, or a cutscene's)
    s16 from = (sCam != 0) ? sPrevCam : play->activeCamera;
    Camera* cam = ((from >= 0) && (from < NUM_CAMS)) ? play->cameraPtrs[from] : nullptr;
    if (cam == nullptr) {
        cam = Play_GetCamera(play, CAM_ID_MAIN);
    }
    Player* p = GET_PLAYER(play);
    if (cam != nullptr) {
        sEdEye = cam->eye;
        Vec3f d = { cam->at.x - cam->eye.x, cam->at.y - cam->eye.y, cam->at.z - cam->eye.z };
        f32 xz = sqrtf(d.x * d.x + d.z * d.z);
        sEdYaw = atan2f(d.x, d.z);
        sEdPitch = atan2f(d.y, MAX(xz, 0.001f));
    }
    sOverTarget = p->actor.world.pos;
    sEdSeeded = true;
}

void EditorCameraFrame(PlayState* play) {
    if (sEdCam == ED_GAME) {
        if (sCamOwner == OWN_EDITOR) {
            StudioCameraOff(play);
        }
        return;
    }
    if (!sEdSeeded) {
        SeedEditorCamera(play);
    }
    if (sEdCam == ED_FLY) {
        Vec3f f = EdForward();
        Vec3f at = { sEdEye.x + f.x * 100.0f, sEdEye.y + f.y * 100.0f, sEdEye.z + f.z * 100.0f };
        StudioCamera(play, OWN_EDITOR, sEdEye, at, sEdFov);
    } else {
        Vec3f eye = { sOverTarget.x, sOverTarget.y + sOverHeight, sOverTarget.z - sOverHeight * 0.02f };
        StudioCamera(play, OWN_EDITOR, eye, sOverTarget, sEdFov);
    }
}

// ---- Camera spots, in play ----

int sSpotIn = -1;
bool sSpotsLive = true;

bool InZone(Vec3f p, Vec3f zone, f32 radius, f32 height) {
    f32 dx = p.x - zone.x, dz = p.z - zone.z;
    return (dx * dx + dz * dz <= radius * radius) && (p.y >= zone.y - 30.0f) && (p.y <= zone.y + height);
}

// ---- Cutscenes, in play ----

struct CsPlay {
    int index = -1;
    f32 frame = 0.0f;
    bool waitingText = false;
    bool preview = false; // (the Studio's scrubbing: no text, no sounds, held at a frame)
    std::vector<Actor*> actors; // per move key: the actor it moves (found at the start)
};
CsPlay sCs;
s32 sScrub = 0;
std::vector<bool> sCsDone; // (played since the area loaded)
std::vector<bool> sCsInside;
std::string sPendingText;
s32 sLoadDelay = -1;

Actor* FindActorFor(PlayState* play, const MoveKey& k) {
    if (k.player) {
        return &GET_PLAYER(play)->actor;
    }
    Actor* best = nullptr;
    f32 bestD = 400.0f;
    for (int c = 0; c < ACTORCAT_MAX; c++) {
        for (Actor* a = play->actorCtx.actorLists[c].head; a != nullptr; a = a->next) {
            if ((a->id != k.actorId) || (a->update == nullptr)) {
                continue;
            }
            Vec3f home = k.home;
            f32 d = Math_Vec3f_DistXYZ(&a->home.pos, &home);
            f32 d2 = Math_Vec3f_DistXYZ(&a->world.pos, &home);
            d = MIN(d, d2);
            if (d < bestD) {
                bestD = d;
                best = a;
            }
        }
    }
    return best;
}

// Catmull-Rom through the keys (smooth through each), the ends held
Vec3f Spline(const Vec3f& p0, const Vec3f& p1, const Vec3f& p2, const Vec3f& p3, f32 t) {
    f32 t2 = t * t, t3 = t2 * t;
    auto c = [&](f32 a, f32 b, f32 cc, f32 d) {
        return 0.5f * ((2.0f * b) + (-a + cc) * t + (2.0f * a - 5.0f * b + 4.0f * cc - d) * t2 +
                       (-a + 3.0f * b - 3.0f * cc + d) * t3);
    };
    return { c(p0.x, p1.x, p2.x, p3.x), c(p0.y, p1.y, p2.y, p3.y), c(p0.z, p1.z, p2.z, p3.z) };
}

bool CamAt(const Cutscene& cs, f32 frame, CamKey* out) {
    if (cs.cams.empty()) {
        return false;
    }
    std::vector<CamKey> k = cs.cams;
    std::sort(k.begin(), k.end(), [](const CamKey& a, const CamKey& b) { return a.frame < b.frame; });
    if (frame <= (f32)k.front().frame) {
        *out = k.front();
        return true;
    }
    if (frame >= (f32)k.back().frame) {
        *out = k.back();
        return true;
    }
    for (size_t i = 0; i + 1 < k.size(); i++) {
        if ((frame >= (f32)k[i].frame) && (frame <= (f32)k[i + 1].frame)) {
            f32 span = (f32)MAX(k[i + 1].frame - k[i].frame, 1);
            f32 t = (frame - (f32)k[i].frame) / span;
            const CamKey& a = k[(i > 0) ? i - 1 : i];
            const CamKey& d = k[(i + 2 < k.size()) ? i + 2 : i + 1];
            out->eye = Spline(a.eye, k[i].eye, k[i + 1].eye, d.eye, t);
            out->at = Spline(a.at, k[i].at, k[i + 1].at, d.at, t);
            out->fov = k[i].fov + (k[i + 1].fov - k[i].fov) * t;
            out->frame = (s32)frame;
            return true;
        }
    }
    *out = k.back();
    return true;
}

// Where each moved actor is at a frame (its keys in turn, eased between)
void PlaceMoves(PlayState* play, const Cutscene& cs, f32 frame) {
    std::map<Actor*, std::vector<const MoveKey*>> per;
    for (size_t i = 0; i < cs.moves.size(); i++) {
        Actor* a = (i < sCs.actors.size()) ? sCs.actors[i] : nullptr;
        if ((a != nullptr) && IsLive(play, a)) {
            per[a].push_back(&cs.moves[i]);
        }
    }
    for (auto& [a, keys] : per) {
        std::sort(keys.begin(), keys.end(), [](const MoveKey* x, const MoveKey* y) { return x->frame < y->frame; });
        const MoveKey* from = keys.front();
        const MoveKey* to = keys.front();
        for (const MoveKey* k : keys) {
            if ((f32)k->frame <= frame) {
                from = k;
                to = k;
            } else {
                to = k;
                break;
            }
        }
        f32 t = 0.0f;
        if (to != from) {
            t = (frame - (f32)from->frame) / (f32)MAX(to->frame - from->frame, 1);
            t = t * t * (3.0f - 2.0f * t);
        }
        Vec3f p = { from->pos.x + (to->pos.x - from->pos.x) * t, from->pos.y + (to->pos.y - from->pos.y) * t,
                    from->pos.z + (to->pos.z - from->pos.z) * t };
        s16 yaw = (s16)(from->yaw + (s16)((f32)(s16)(to->yaw - from->yaw) * t));
        a->world.pos = p;
        a->prevPos = p;
        a->shape.rot.y = a->world.rot.y = yaw;
        if (a->category == ACTORCAT_PLAYER) {
            ((Player*)a)->yaw = yaw;
            a->velocity.y = 0.0f;
        } else if (cs.holdActors && !sCs.preview) {
            a->freezeTimer = MAX(a->freezeTimer, 2);
        }
    }
}

void CutsceneEnd(PlayState* play) {
    if ((sCs.index >= 0) && (play != nullptr)) {
        if (sCamOwner == OWN_CUTSCENE) {
            StudioCameraOff(play);
        }
        Letterbox_SetSizeTarget(0);
    }
    sCs = CsPlay();
}

void CutsceneStart(PlayState* play, int index, bool preview) {
    CutsceneEnd(play);
    if ((index < 0) || (index >= (int)sArea.cutscenes.size())) {
        return;
    }
    const Cutscene& cs = sArea.cutscenes[index];
    sCs.index = index;
    sCs.frame = 0.0f;
    sCs.preview = preview;
    for (auto& k : cs.moves) {
        sCs.actors.push_back(FindActorFor(play, k));
    }
    if (cs.letterbox && !preview) {
        Letterbox_SetSizeTarget(27);
    }
    if (index < (int)sCsDone.size()) {
        sCsDone[index] = true;
    }
}

void ShowText(PlayState* play, const std::string& text) {
    sPendingText = text;
    Message_StartTextbox(play, kStudioTextId, nullptr);
}

void CutsceneFrame(PlayState* play) {
    if ((sCs.index < 0) || (sCs.index >= (int)sArea.cutscenes.size())) {
        sCs.index = -1;
        return;
    }
    const Cutscene& cs = sArea.cutscenes[sCs.index];
    if (sCs.preview) {
        sCs.frame = (f32)sScrub;
    } else if (sCs.waitingText) {
        if (play->msgCtx.msgMode == MSGMODE_NONE) {
            sCs.waitingText = false;
        }
    } else {
        s32 prev = (s32)sCs.frame;
        sCs.frame += 1.0f;
        s32 now = (s32)sCs.frame;
        for (auto& k : cs.texts) {
            if ((k.frame > prev) && (k.frame <= now)) {
                ShowText(play, k.text);
                sCs.waitingText = k.wait;
            }
        }
        if ((prev == 0) || (now == 1)) {
            for (auto& k : cs.texts) {
                if (k.frame == 0) {
                    ShowText(play, k.text);
                    sCs.waitingText = k.wait;
                }
            }
        }
        for (auto& k : cs.sfx) {
            if (((k.frame > prev) && (k.frame <= now)) || ((k.frame == 0) && (now == 1))) {
                Audio_PlaySfxGeneral(k.sfx, &gSfxDefaultPos, 4, &gSfxDefaultFreqAndVolScale,
                                     &gSfxDefaultFreqAndVolScale, &gSfxDefaultReverb);
            }
        }
        for (auto& k : cs.music) {
            if (((k.frame > prev) && (k.frame <= now)) || ((k.frame == 0) && (now == 1))) {
                if (k.seq < 0) {
                    SEQCMD_STOP_SEQUENCE(SEQ_PLAYER_BGM_MAIN, 20);
                } else {
                    SEQCMD_PLAY_SEQUENCE(SEQ_PLAYER_BGM_MAIN, 0, 0, (u16)k.seq);
                }
            }
        }
        if ((sCs.frame >= (f32)cs.length) && !sCs.waitingText) {
            CutsceneEnd(play);
            return;
        }
    }
    CamKey ck;
    if (CamAt(cs, sCs.frame, &ck)) {
        StudioCamera(play, OWN_CUTSCENE, ck.eye, ck.at, ck.fov);
    }
    PlaceMoves(play, cs, sCs.frame);
}

// ---- The game's own cutscenes: their camera reshot ----
// Each game cutscene is known by its script (its resource's name, or for one without, the area and its data's hash).
// Its shots: keys at its frames: cut to a shot and hold it, glide from it to the next, or back to the game's camera.
enum GcsMode { GCS_CUT, GCS_GLIDE, GCS_GAME, GCS_MODE_COUNT };
const char* sGcsModeNames[GCS_MODE_COUNT] = { "Cut to it, hold it", "Glide to the next", "The game's camera from here" };

struct GcsKey {
    s32 frame = 0;
    Vec3f eye = { 0.0f, 0.0f, 0.0f };
    Vec3f at = { 0.0f, 0.0f, 0.0f };
    f32 fov = 60.0f;
    int mode = GCS_CUT;
};
struct GameCs {
    std::string name;
    s32 scene = -1;
    s32 entrance = -1;
    s32 csIndex = -1; // (0xFFF0..: an area's entrance cutscene, played again from the Studio)
    s32 length = 0;
    bool on = true;
    std::vector<GcsKey> keys;
};
std::map<std::string, GameCs> sGameCs;
bool sGameCsDirty = false;
bool sHold = false;
s32 sHoldFrame = 0;
std::string sGcsSel; // (the one shown in the tab when none is playing)

// The playing cutscene's script: its id, and its data
const s32* GameCsData(PlayState* play) {
    void* seg = play->csCtx.segment;
    if (seg == nullptr) {
        return nullptr;
    }
    if (ResourceMgr_OTRSigCheck((char*)seg)) {
        return ResourceMgr_LoadCSByName((const char*)seg);
    }
    return (const s32*)seg;
}

std::string GameCsId(PlayState* play) {
    void* seg = play->csCtx.segment;
    if (seg == nullptr) {
        return "";
    }
    if (ResourceMgr_OTRSigCheck((char*)seg)) {
        std::string path = (const char*)seg;
        if (path.rfind("__OTR__", 0) == 0) {
            path = path.substr(7);
        }
        return path;
    }
    const s32* d = (const s32*)seg;
    u32 h = 2166136261u;
    for (int i = 0; i < 32; i++) {
        h = (h ^ (u32)d[i]) * 16777619u;
    }
    char b[48];
    snprintf(b, sizeof(b), "scene%d_%08X", play->sceneNum, h);
    return b;
}

s32 GameCsLength(PlayState* play) {
    const s32* d = GameCsData(play);
    return (d != nullptr) ? d[1] : 0;
}

bool GameCsPlaying(PlayState* play) {
    return (play->csCtx.state != CS_STATE_IDLE) && (play->csCtx.segment != nullptr);
}

void SaveGameCs() {
    json j = json::object();
    for (auto& [id, c] : sGameCs) {
        json cj = { { "name", c.name },         { "scene", c.scene },   { "entrance", c.entrance },
                    { "csIndex", c.csIndex },    { "length", c.length }, { "on", c.on } };
        cj["keys"] = json::array();
        for (auto& k : c.keys) {
            cj["keys"].push_back({ { "frame", k.frame },
                                   { "eye", V3(k.eye) },
                                   { "at", V3(k.at) },
                                   { "fov", k.fov },
                                   { "mode", k.mode } });
        }
        j[id] = cj;
    }
    try {
        std::filesystem::create_directories(StudioDir());
        std::ofstream f(StudioDir() + "/game_cutscenes.json");
        f << j.dump(2);
        sGameCsDirty = false;
        sStatus = "Saved the game cutscenes' shots";
    } catch (...) {
        sStatus = "Couldn't save the game cutscenes' shots";
    }
}

void LoadGameCs() {
    sGameCs.clear();
    std::ifstream f(StudioDir() + "/game_cutscenes.json");
    if (!f.good()) {
        return;
    }
    try {
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        json j = json::parse(text, nullptr, true, true);
        for (auto& [id, cj] : j.items()) {
            GameCs c;
            c.name = Get<std::string>(cj, "name", id);
            c.scene = Get<s32>(cj, "scene", -1);
            c.entrance = Get<s32>(cj, "entrance", -1);
            c.csIndex = Get<s32>(cj, "csIndex", -1);
            c.length = Get<s32>(cj, "length", 0);
            c.on = Get<bool>(cj, "on", true);
            for (auto& k : cj.value("keys", json::array())) {
                GcsKey g;
                g.frame = Get<s32>(k, "frame", 0);
                g.eye = ReadV3(k, "eye");
                g.at = ReadV3(k, "at");
                g.fov = Get<f32>(k, "fov", 60.0f);
                g.mode = CLAMP(Get<int>(k, "mode", 0), 0, GCS_MODE_COUNT - 1);
                c.keys.push_back(g);
            }
            sGameCs[id] = c;
        }
    } catch (...) {
        sStatus = "mods/studio/game_cutscenes.json has an error: no reshot cutscenes";
    }
}

GameCs& GameCsFor(PlayState* play, const std::string& id) {
    auto it = sGameCs.find(id);
    if (it != sGameCs.end()) {
        return it->second;
    }
    GameCs c;
    c.name = SohUtils::GetSceneName(play->sceneNum) + " - " + id.substr(id.rfind('/') == std::string::npos ? 0 : id.rfind('/') + 1);
    c.scene = play->sceneNum;
    c.entrance = gSaveContext.entranceIndex;
    c.csIndex = (gSaveContext.cutsceneIndex >= 0xFFF0) ? gSaveContext.cutsceneIndex : -1;
    c.length = GameCsLength(play);
    sGameCs[id] = c;
    return sGameCs[id];
}

// The reshot camera at a frame (false: the game's own)
bool GameCsShot(const GameCs& c, s32 frame, CamKey* out) {
    if (!c.on || c.keys.empty()) {
        return false;
    }
    std::vector<GcsKey> k = c.keys;
    std::sort(k.begin(), k.end(), [](const GcsKey& a, const GcsKey& b) { return a.frame < b.frame; });
    int cur = -1;
    for (int i = 0; i < (int)k.size(); i++) {
        if (k[i].frame <= frame) {
            cur = i;
        }
    }
    if ((cur < 0) || (k[cur].mode == GCS_GAME)) {
        return false;
    }
    const GcsKey& a = k[cur];
    out->eye = a.eye;
    out->at = a.at;
    out->fov = a.fov;
    if ((a.mode == GCS_GLIDE) && (cur + 1 < (int)k.size()) && (k[cur + 1].mode != GCS_GAME)) {
        const GcsKey& b = k[cur + 1];
        f32 t = (f32)(frame - a.frame) / (f32)MAX(b.frame - a.frame, 1);
        t = t * t * (3.0f - 2.0f * t);
        out->eye = { a.eye.x + (b.eye.x - a.eye.x) * t, a.eye.y + (b.eye.y - a.eye.y) * t, a.eye.z + (b.eye.z - a.eye.z) * t };
        out->at = { a.at.x + (b.at.x - a.at.x) * t, a.at.y + (b.at.y - a.at.y) * t, a.at.z + (b.at.z - a.at.z) * t };
        out->fov = a.fov + (b.fov - a.fov) * t;
    }
    return true;
}

// While a game cutscene plays: held at a frame (for reshooting), and its reshot camera
void GameCsFrame(PlayState* play) {
    if (!GameCsPlaying(play)) {
        sHold = false;
        if (sCamOwner == OWN_GAMECS) {
            StudioCameraOff(play);
        }
        return;
    }
    if (sHold) {
        // (it moves on one frame each time it's run, after the actors: put back one before the frame held)
        play->csCtx.frames = (u16)MAX(sHoldFrame - 1, 0);
    }
    auto it = sGameCs.find(GameCsId(play));
    CamKey k;
    s32 frame = sHold ? sHoldFrame : (s32)play->csCtx.frames + 1;
    if ((sEdCam == ED_GAME) && (it != sGameCs.end()) && GameCsShot(it->second, frame, &k)) {
        StudioCamera(play, OWN_GAMECS, k.eye, k.at, k.fov);
    } else if (sCamOwner == OWN_GAMECS) {
        StudioCameraOff(play);
    }
}

// ---- The Studio's frame, in play (after Link's update) ----

int sMusicDelay = -1;
s32 sUnseen = 0; // (frames since the Studio's window was last drawn: closed, its camera goes back to the game's)

void OnFrame() {
    PlayState* play = gPlayState;
    if (play == nullptr) {
        return;
    }
    static u32 sDone = 0;
    if (sDone == play->gameplayFrames + 1) {
        return;
    }
    sDone = play->gameplayFrames + 1;
    if (++sUnseen > 10) {
        if (sEdCam != ED_GAME) {
            sEdCam = ED_GAME;
        }
        sHold = false; // (nothing held with the Studio closed)
        if (sCs.preview) {
            CutsceneEnd(play);
        }
    }
    if (AreaKey(play) != sAreaKey) {
        LoadArea(play);
    }
    if (sCsDone.size() != sArea.cutscenes.size()) {
        sCsDone.resize(sArea.cutscenes.size(), false);
        sCsInside.resize(sArea.cutscenes.size(), false);
    }
    // the area's own music, changed
    if (sMusicDelay > 0) {
        if (--sMusicDelay == 0) {
            if (sArea.music == -2) {
                SEQCMD_STOP_SEQUENCE(SEQ_PLAYER_BGM_MAIN, 0);
            } else if (sArea.music >= 0) {
                SEQCMD_PLAY_SEQUENCE(SEQ_PLAYER_BGM_MAIN, 0, 0, (u16)sArea.music);
            }
        }
    }
    bool gameCutscene = (play->csCtx.state != CS_STATE_IDLE) || (play->transitionTrigger != TRANS_TRIGGER_OFF);
    Player* p = GET_PLAYER(play);
    // cutscenes, as their triggers say
    if ((sCs.index < 0) && !gameCutscene && (sEdCam == ED_GAME)) {
        if (sLoadDelay > 0) {
            sLoadDelay--;
        }
        for (int i = 0; i < (int)sArea.cutscenes.size(); i++) {
            const Cutscene& c = sArea.cutscenes[i];
            bool inside = InZone(p->actor.world.pos, c.zone, c.radius, 300.0f);
            bool fire = false;
            if ((c.trigger == CS_ON_LOAD) && (sLoadDelay == 0)) {
                fire = true;
            } else if ((c.trigger == CS_ZONE) && inside && !sCsInside[i]) {
                fire = true;
            }
            sCsInside[i] = inside;
            if (fire && (!c.once || !sCsDone[i])) {
                CutsceneStart(play, i, false);
                break;
            }
        }
        if (sLoadDelay == 0) {
            sLoadDelay = -1;
        }
    }
    if (sCs.index >= 0) {
        if (gameCutscene && !sCs.preview) {
            CutsceneEnd(play);
        } else {
            CutsceneFrame(play);
            return;
        }
    }
    // a game cutscene: held, reshot
    GameCsFrame(play);
    // the editor's own view
    if (sEdCam != ED_GAME) {
        EditorCameraFrame(play);
        return;
    }
    if (gameCutscene) {
        return;
    }
    if (sCamOwner == OWN_EDITOR) {
        StudioCameraOff(play);
    }
    // camera spots
    int in = -1;
    if (sSpotsLive && !gameCutscene) {
        for (int i = 0; i < (int)sArea.spots.size(); i++) {
            const CamSpot& s = sArea.spots[i];
            if (s.on && InZone(p->actor.world.pos, s.zone, s.radius, s.height)) {
                in = i;
                break;
            }
        }
    }
    if (in >= 0) {
        const CamSpot& s = sArea.spots[in];
        Vec3f at = s.at;
        if (s.watch) {
            at = p->actor.world.pos;
            at.y += 40.0f;
        }
        StudioCamera(play, OWN_SPOT, s.eye, at, s.fov);
    } else if (sCamOwner == OWN_SPOT) {
        StudioCameraOff(play);
    }
    sSpotIn = in;
}

// ---- The window ----

Actor* sDrag = nullptr;
bool sDragging = false;
bool sDragVertical = false;
f32 sDragY = 0.0f, sDragStartMouseY = 0.0f;
Vec3f sDragOffset = { 0.0f, 0.0f, 0.0f };
bool sMarks = true;
bool sLabels = false;
bool sSnapFloor = true;
int sCatShown = 0xFFF;
ImVec2 sLastMouse = { 0.0f, 0.0f };

bool OverGame(const GameView& v) {
    ImGuiContext* g = ImGui::GetCurrentContext();
    ImVec2 m = ImGui::GetIO().MousePos;
    if ((m.x < v.pos.x) || (m.y < v.pos.y) || (m.x > v.pos.x + v.size.x) || (m.y > v.pos.y + v.size.y)) {
        return false;
    }
    // (only over the game itself, not over one of the windows on top of it)
    ImGuiWindow* h = g->HoveredWindow;
    return (h == nullptr) || (strcmp(h->RootWindow->Name, "Main Game") == 0);
}

void Selected(Actor* a) {
    GdfMapEditor_Select(a);
}

// The view's controls, over the game (every frame the window is open)
void ViewInput(PlayState* play, const GameView& v) {
    ImGuiIO& io = ImGui::GetIO();
    bool over = OverGame(v);
    ImVec2 m = io.MousePos;
    ImVec2 dm = { m.x - sLastMouse.x, m.y - sLastMouse.y };
    sLastMouse = m;
    f32 dt = 1.0f;

    // the camera
    if (sEdCam == ED_FLY) {
        if (over && ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            sEdYaw -= dm.x * 0.005f;
            sEdPitch = CLAMP(sEdPitch - dm.y * 0.005f, -1.5f, 1.5f);
            Vec3f f = EdForward();
            Vec3f r = { cosf(sEdYaw), 0.0f, -sinf(sEdYaw) };
            f32 sp = sFlySpeed * (ImGui::IsKeyDown(ImGuiKey_LeftShift) ? 3.0f : 1.0f) * dt;
            auto move = [&](Vec3f d, f32 s) {
                sEdEye.x += d.x * s;
                sEdEye.y += d.y * s;
                sEdEye.z += d.z * s;
            };
            if (ImGui::IsKeyDown(ImGuiKey_W)) {
                move(f, sp);
            }
            if (ImGui::IsKeyDown(ImGuiKey_S)) {
                move(f, -sp);
            }
            if (ImGui::IsKeyDown(ImGuiKey_A)) {
                move(r, sp);
            }
            if (ImGui::IsKeyDown(ImGuiKey_D)) {
                move(r, -sp);
            }
            if (ImGui::IsKeyDown(ImGuiKey_E)) {
                sEdEye.y += sp;
            }
            if (ImGui::IsKeyDown(ImGuiKey_Q)) {
                sEdEye.y -= sp;
            }
        }
        if (over && ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            Vec3f r = { cosf(sEdYaw), 0.0f, -sinf(sEdYaw) };
            sEdEye.x += r.x * dm.x * 1.5f;
            sEdEye.z += r.z * dm.x * 1.5f;
            sEdEye.y += dm.y * 1.5f;
        }
        if (over && (io.MouseWheel != 0.0f) && !ImGui::IsKeyDown(ImGuiKey_R)) {
            Vec3f f = EdForward();
            f32 s = io.MouseWheel * sFlySpeed * 6.0f;
            sEdEye = { sEdEye.x + f.x * s, sEdEye.y + f.y * s, sEdEye.z + f.z * s };
        }
    } else if (sEdCam == ED_OVERHEAD) {
        if (over && (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle))) {
            f32 k = sOverHeight / 600.0f;
            sOverTarget.x += dm.x * k;
            sOverTarget.z += dm.y * k;
        }
        if (over && (io.MouseWheel != 0.0f) && !ImGui::IsKeyDown(ImGuiKey_R)) {
            sOverHeight = CLAMP(sOverHeight * (1.0f - io.MouseWheel * 0.1f), 150.0f, 12000.0f);
        }
    }

    // the marks: hovering, clicking, dragging
    Actor* hover = nullptr;
    f32 best = 16.0f * 16.0f;
    if (sMarks && over) {
        for (int c = 0; c < ACTORCAT_MAX; c++) {
            if (!(sCatShown & (1 << c))) {
                continue;
            }
            for (Actor* a = play->actorCtx.actorLists[c].head; a != nullptr; a = a->next) {
                ImVec2 s;
                if ((a->update != nullptr) && ToScreen(play, v, a->world.pos, &s)) {
                    f32 d = (s.x - m.x) * (s.x - m.x) + (s.y - m.y) * (s.y - m.y);
                    if (d < best) {
                        best = d;
                        hover = a;
                    }
                }
            }
        }
    }
    bool editorView = (sEdCam != ED_GAME);
    bool clickOk = over && (editorView || io.KeyCtrl); // (in the game's own view: Ctrl + click)
    Actor* sel = GdfMapEditor_Selected();
    if (clickOk && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hover != nullptr) {
            Selected(hover);
            sel = hover;
            sDrag = hover;
            sDragVertical = io.KeyShift;
            sDragY = hover->world.pos.y;
            sDragStartMouseY = m.y;
            sDragging = false;
            Vec3f from, dir, hit;
            sDragOffset = { 0.0f, 0.0f, 0.0f };
            if (MouseRay(play, v, m, &from, &dir) && RayToHeight(from, dir, hover->world.pos.y, &hit)) {
                sDragOffset = { hover->world.pos.x - hit.x, 0.0f, hover->world.pos.z - hit.z };
            }
        } else if (!io.KeyCtrl) {
            Selected(nullptr);
            sel = nullptr;
        }
    }
    if ((sDrag != nullptr) && ImGui::IsMouseDown(ImGuiMouseButton_Left) && IsLive(play, sDrag)) {
        if ((fabsf(dm.x) + fabsf(dm.y)) > 0.0f) {
            sDragging = true;
        }
        if (sDragging) {
            Vec3f pos = sDrag->world.pos;
            if (sDragVertical) {
                pos.y = sDragY + (sDragStartMouseY - m.y) * 2.0f;
            } else {
                Vec3f from, dir, hit;
                if (MouseRay(play, v, m, &from, &dir) && RayToHeight(from, dir, sDragY, &hit)) {
                    pos = { hit.x + sDragOffset.x, sDragY, hit.z + sDragOffset.z };
                    if (sSnapFloor) {
                        f32 fy = FloorUnder(play, { pos.x, sDragY + 100.0f, pos.z });
                        if (fy > BGCHECK_Y_MIN + 1.0f) {
                            pos.y = fy;
                        }
                    }
                }
            }
            sDrag->world.pos = sDrag->home.pos = sDrag->prevPos = pos;
            if (sDrag->category == ACTORCAT_PLAYER) {
                sDrag->velocity.y = 0.0f;
            }
        }
    } else if (sDrag != nullptr) {
        if (sDragging && IsLive(play, sDrag) && (sDrag->category != ACTORCAT_PLAYER)) {
            GdfMapEditor_Moved(sDrag);
        }
        sDrag = nullptr;
        sDragging = false;
    }
    // turning the selected one: Q / E (15 degrees), or the wheel with R held (in the game's own camera: with Ctrl)
    if ((sel != nullptr) && over && (editorView || io.KeyCtrl) && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        s16 turn = 0;
        if (ImGui::IsKeyPressed(ImGuiKey_Q)) {
            turn = 0xAAA;
        } else if (ImGui::IsKeyPressed(ImGuiKey_E)) {
            turn = -0xAAA;
        } else if (ImGui::IsKeyDown(ImGuiKey_R) && (io.MouseWheel != 0.0f)) {
            turn = (s16)(io.MouseWheel * 0x400);
        }
        if (turn != 0) {
            sel->shape.rot.y += turn;
            sel->world.rot.y = sel->home.rot.y = sel->shape.rot.y;
            if (sel->category != ACTORCAT_PLAYER) {
                GdfMapEditor_Moved(sel);
            }
        }
    }

    // drawing the marks over the game
    ImDrawList* dl = ImGui::GetForegroundDrawList(ImGui::GetMainViewport());
    dl->PushClipRect(v.pos, { v.pos.x + v.size.x, v.pos.y + v.size.y }, true);
    if (sMarks) {
        for (int c = 0; c < ACTORCAT_MAX; c++) {
            if (!(sCatShown & (1 << c))) {
                continue;
            }
            for (Actor* a = play->actorCtx.actorLists[c].head; a != nullptr; a = a->next) {
                ImVec2 s;
                if ((a->update == nullptr) || !ToScreen(play, v, a->world.pos, &s)) {
                    continue;
                }
                bool isSel = (a == sel), isHov = (a == hover);
                f32 r = isSel ? 7.0f : (isHov ? 6.0f : 4.0f);
                dl->AddCircleFilled(s, r, sCatColor[c]);
                dl->AddCircle(s, r + 1.0f, isSel ? IM_COL32(255, 255, 255, 255) : IM_COL32(0, 0, 0, 180), 12,
                              isSel ? 2.0f : 1.0f);
                if (isSel) {
                    // its facing
                    Vec3f tip = a->world.pos;
                    tip.x += Math_SinS(a->shape.rot.y) * 40.0f;
                    tip.z += Math_CosS(a->shape.rot.y) * 40.0f;
                    ImVec2 st;
                    if (ToScreen(play, v, tip, &st)) {
                        dl->AddLine(s, st, IM_COL32(255, 255, 255, 255), 2.0f);
                    }
                }
                if (isSel || isHov || sLabels) {
                    const char* name = GdfMapEditor_ActorLabel(a->id);
                    dl->AddText({ s.x + 9.0f, s.y - 7.0f }, IM_COL32(0, 0, 0, 255), name);
                    dl->AddText({ s.x + 8.0f, s.y - 8.0f }, isSel ? IM_COL32(255, 230, 120, 255) : IM_COL32_WHITE, name);
                }
            }
        }
    }
    // the camera spots' and cutscenes' zones
    auto ring = [&](Vec3f c, f32 r, ImU32 col) {
        ImVec2 prev;
        bool havePrev = false;
        for (int i = 0; i <= 32; i++) {
            f32 a = (f32)i / 32.0f * 6.2831853f;
            Vec3f p = { c.x + sinf(a) * r, c.y + 2.0f, c.z + cosf(a) * r };
            ImVec2 s;
            bool ok = ToScreen(play, v, p, &s);
            if (ok && havePrev) {
                dl->AddLine(prev, s, col, 2.0f);
            }
            prev = s;
            havePrev = ok;
        }
    };
    for (auto& s : sArea.spots) {
        ring(s.zone, s.radius, s.on ? IM_COL32(80, 200, 255, 200) : IM_COL32(80, 120, 160, 120));
        ImVec2 e;
        if (ToScreen(play, v, s.eye, &e)) {
            dl->AddRectFilled({ e.x - 5.0f, e.y - 4.0f }, { e.x + 5.0f, e.y + 4.0f }, IM_COL32(80, 200, 255, 230));
            dl->AddText({ e.x + 7.0f, e.y - 7.0f }, IM_COL32(150, 230, 255, 255), s.name.c_str());
        }
    }
    for (auto& c : sArea.cutscenes) {
        if (c.trigger == CS_ZONE) {
            ring(c.zone, c.radius, IM_COL32(255, 160, 60, 200));
        }
    }
    dl->PopClipRect();
}

// ---- Tabs ----

void DrawViewTab(PlayState* play) {
    ImGui::TextWrapped("The Studio's camera: fly anywhere, or look down from overhead. Link stands still while it's on.");
    int cam = sEdCam;
    ImGui::RadioButton("The game's camera", &cam, ED_GAME);
    ImGui::SameLine();
    ImGui::RadioButton("Fly", &cam, ED_FLY);
    ImGui::SameLine();
    ImGui::RadioButton("Overhead", &cam, ED_OVERHEAD);
    if (cam != sEdCam) {
        if ((sEdCam == ED_GAME) && (cam != ED_GAME)) {
            SeedEditorCamera(play);
        }
        sEdCam = cam;
    }
    if (sEdCam == ED_FLY) {
        ImGui::TextDisabled("Over the game: right mouse held to look, with W A S D to fly, Q / E down and up (Shift "
                            "faster); the wheel forward and back; middle mouse to slide.");
        ImGui::SliderFloat("Fly speed", &sFlySpeed, 2.0f, 120.0f, "%.0f");
    } else if (sEdCam == ED_OVERHEAD) {
        ImGui::TextDisabled("Over the game: right or middle mouse to slide, the wheel to go up and down.");
        ImGui::SliderFloat("Height", &sOverHeight, 150.0f, 12000.0f, "%.0f");
    }
    ImGui::SliderFloat("Field of view", &sEdFov, 20.0f, 110.0f, "%.0f");
    Player* p = GET_PLAYER(play);
    if (ImGui::Button("To Link")) {
        SeedEditorCamera(play);
        sOverTarget = p->actor.world.pos;
        Vec3f back = { -sinf(sEdYaw) * 250.0f, 120.0f, -cosf(sEdYaw) * 250.0f };
        sEdEye = { p->actor.world.pos.x + back.x, p->actor.world.pos.y + back.y, p->actor.world.pos.z + back.z };
    }
    ImGui::SameLine();
    if (ImGui::Button("Link here") && (sEdCam != ED_GAME)) {
        // (where the camera looks, on the ground)
        Vec3f from = sEdEye, dir = EdForward(), hit;
        if (sEdCam == ED_OVERHEAD) {
            from = { sOverTarget.x, sOverTarget.y + sOverHeight, sOverTarget.z };
            dir = { 0.0f, -1.0f, 0.0f };
        }
        if (RayToWorld(play, from, dir, &hit)) {
            p->actor.world.pos = p->actor.prevPos = hit;
            p->actor.velocity.y = 0.0f;
            p->fallStartHeight = (s16)hit.y;
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Puts Link where the Studio's camera is looking");
    }
    ImGui::Separator();
    ImGui::Checkbox("Mark the actors", &sMarks);
    ImGui::SameLine();
    ImGui::Checkbox("Names", &sLabels);
    ImGui::SameLine();
    ImGui::Checkbox("Drag onto the ground", &sSnapFloor);
    for (int c = 0; c < ACTORCAT_MAX; c++) {
        bool on = (sCatShown & (1 << c)) != 0;
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(sCatColor[c]));
        if (ImGui::Checkbox(sCatNames[c], &on)) {
            sCatShown = on ? (sCatShown | (1 << c)) : (sCatShown & ~(1 << c));
        }
        ImGui::PopStyleColor();
        if ((c % 4) != 3) {
            ImGui::SameLine();
        }
    }
    ImGui::TextDisabled("Click a mark to select it (in the game's own camera: Ctrl + click); drag it to move it, Shift + "
                        "drag up and down; Q / E or R + the wheel to turn it. Kept in the area's layout.");
    Actor* sel = GdfMapEditor_Selected();
    ImGui::Separator();
    if (sel == nullptr) {
        ImGui::TextDisabled("Nothing selected.");
        return;
    }
    ImGui::Text("%s", GdfMapEditor_ActorLabel(sel->id));
    ImGui::TextDisabled("id 0x%04X  params 0x%04X  room %d  %s", (u16)sel->id, (u16)sel->params, sel->room,
                        sCatNames[CLAMP(sel->category, 0, ACTORCAT_MAX - 1)]);
    Vec3f pos = sel->world.pos;
    if (ImGui::DragFloat3("Position", &pos.x, 1.0f)) {
        sel->world.pos = sel->home.pos = sel->prevPos = pos;
        if (sel->category != ACTORCAT_PLAYER) {
            GdfMapEditor_Moved(sel);
        }
    }
    int yaw = (int)((f32)sel->shape.rot.y * (360.0f / 65536.0f));
    if (ImGui::SliderInt("Facing", &yaw, -180, 180, "%d deg")) {
        sel->shape.rot.y = sel->world.rot.y = sel->home.rot.y = (s16)((f32)yaw * (65536.0f / 360.0f));
        if (sel->category != ACTORCAT_PLAYER) {
            GdfMapEditor_Moved(sel);
        }
    }
    if (ImGui::Button("Look at it") && (sEdCam != ED_GAME)) {
        Vec3f f = EdForward();
        sEdEye = { sel->world.pos.x - f.x * 300.0f, sel->world.pos.y - f.y * 300.0f + 60.0f,
                   sel->world.pos.z - f.z * 300.0f };
        sOverTarget = sel->world.pos;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(its settings, hiding or deleting it: the Map Editor tab)");
}

// Areas: every area, every way in
struct AreaEntry {
    s32 scene;
    std::string name;
    std::vector<s32> entrances;
};
std::vector<AreaEntry> sAreas;
char sAreaFilter[64] = "";

void BuildAreas() {
    if (!sAreas.empty()) {
        return;
    }
    std::map<s32, AreaEntry> m;
    for (s32 e = 0; e < ENTR_MAX; e++) {
        s32 scene = gEntranceTable[e].scene;
        if ((scene < 0) || (scene >= SCENE_ID_MAX)) {
            continue;
        }
        AreaEntry& a = m[scene];
        a.scene = scene;
        if (std::find(a.entrances.begin(), a.entrances.end(), e) == a.entrances.end()) {
            a.entrances.push_back(e);
        }
    }
    for (auto& [s, a] : m) {
        a.name = SohUtils::GetSceneName(s);
        sAreas.push_back(a);
    }
}

void DrawAreasTab(PlayState* play) {
    BuildAreas();
    ImGui::Text("Here: %s", SohUtils::GetSceneName(play->sceneNum).c_str());
    ImGui::TextDisabled("scene %d, setup %d, room %d, entrance 0x%04X", play->sceneNum, gSaveContext.sceneLayer,
                        play->roomCtx.curRoom.num, gSaveContext.entranceIndex);
    ImGui::InputTextWithHint("##areafilter", "Search areas", sAreaFilter, sizeof(sAreaFilter));
    std::string f = sAreaFilter;
    std::transform(f.begin(), f.end(), f.begin(), ::tolower);
    ImGui::BeginChild("##areas", ImVec2(0, 0), true);
    for (auto& a : sAreas) {
        std::string low = a.name;
        std::transform(low.begin(), low.end(), low.begin(), ::tolower);
        if (!f.empty() && (low.find(f) == std::string::npos)) {
            continue;
        }
        ImGui::PushID(a.scene);
        bool open = ImGui::TreeNode("##area", "%s  (%d ways in)", a.name.c_str(), (int)a.entrances.size());
        if (open) {
            for (s32 e : a.entrances) {
                ImGui::PushID(e);
                if (ImGui::SmallButton("Go")) {
                    if (play->transitionTrigger == TRANS_TRIGGER_OFF) {
                        StudioCameraOff(play);
                        sEdCam = ED_GAME;
                        CutsceneEnd(play);
                        play->nextEntranceIndex = (s16)e;
                        play->transitionTrigger = TRANS_TRIGGER_START;
                        play->transitionType = TRANS_TYPE_FADE_BLACK;
                    }
                }
                ImGui::SameLine();
                ImGui::Text("Entrance 0x%04X  (spawn %d)", e, gEntranceTable[e].spawn);
                ImGui::PopID();
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// Sounds: every sound effect, by kind and by who makes it
struct SfxGroup {
    std::string name;
    std::vector<int> items; // (indexes into the table)
};
std::vector<SfxGroup> sSfxGroups;
char sSfxFilter[64] = "";
int sSfxPick = -1;   // (the one being swapped)
char sSwapFilter[64] = "";

const char* VoiceOwner(const std::string& code) {
    static const std::map<std::string, const char*> m = {
        { "LI", "Link" },  { "NA", "Navi" },        { "NAVY", "Navi" },        { "Z0", "Zelda (child)" },
        { "Z1", "Zelda" }, { "RT", "Ruto" },        { "SK", "Skull Kid" },     { "IN", "Ingo" },
        { "TA", "Talon" }, { "NB", "Nabooru" },     { "ST", "Stalfos / Stalchild" }, { "FR", "Frogs" },
        { "BL", "Ghost" }, { "KZ", "King Zora" },   { "DUMMY", "Spare voices" },
    };
    auto it = m.find(code);
    return (it != m.end()) ? it->second : nullptr;
}

void BuildSfxGroups() {
    if (!sSfxGroups.empty()) {
        return;
    }
    static const std::map<std::string, std::string> banks = { { "PL", "Link (moves)" }, { "IT", "Items and weapons" },
                                                              { "EV", "The world and its people" },
                                                              { "EN", "Enemies and bosses" }, { "SY", "Menus and system" },
                                                              { "OC", "Ocarina" },             { "VO", "Voices" } };
    std::map<std::string, SfxGroup> g;
    for (int i = 0; i < (int)ARRAY_COUNT(sGdfStudioSfx); i++) {
        std::string n = sGdfStudioSfx[i].name; // NA_SE_<bank>_<who>_...
        std::string rest = n.substr(6);
        size_t u = rest.find('_');
        std::string bank = rest.substr(0, u);
        std::string who = (u != std::string::npos) ? rest.substr(u + 1) : "";
        who = who.substr(0, who.find('_'));
        auto b = banks.find(bank);
        std::string group = (b != banks.end()) ? b->second : bank;
        if ((bank == "VO") || (bank == "EN")) {
            const char* owner = (bank == "VO") ? VoiceOwner(who) : nullptr;
            group += std::string(" / ") + (owner ? owner : who);
        }
        g[group].name = group;
        g[group].items.push_back(i);
    }
    for (auto& [k, v] : g) {
        sSfxGroups.push_back(v);
    }
}

void PlaySfx(u16 id, bool asSwapped) {
    sSfxBypass = !asSwapped;
    Audio_PlaySfxGeneral(id, &gSfxDefaultPos, 4, &gSfxDefaultFreqAndVolScale, &gSfxDefaultFreqAndVolScale,
                         &gSfxDefaultReverb);
    sSfxBypass = false;
}

const char* SfxName(u16 id) {
    for (auto& s : sGdfStudioSfx) {
        if (s.id == id) {
            return s.name;
        }
    }
    return "?";
}

void DrawSoundsTab(PlayState* play) {
    BuildSfxGroups();
    ImGui::TextWrapped("Every sound effect in the game. Play it, or swap it for another: the swap plays in its place "
                       "everywhere (saved at once, in mods/studio/sounds.json).");
    ImGui::InputTextWithHint("##sfxfilter", "Search sounds (e.g. SWORD, GANON, VO_LI)", sSfxFilter, sizeof(sSfxFilter));
    ImGui::SameLine();
    ImGui::TextDisabled("%d swapped", (int)sSfxSwap.size());
    std::string f = sSfxFilter;
    std::transform(f.begin(), f.end(), f.begin(), ::toupper);
    ImGui::BeginChild("##sfx", ImVec2(0, ImGui::GetContentRegionAvail().y * ((sSfxPick >= 0) ? 0.6f : 1.0f)), true);
    for (auto& gr : sSfxGroups) {
        bool any = f.empty();
        if (!any) {
            for (int i : gr.items) {
                if (std::string(sGdfStudioSfx[i].name).find(f) != std::string::npos) {
                    any = true;
                    break;
                }
            }
        }
        if (!any) {
            continue;
        }
        if (!f.empty()) {
            ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        }
        if (!ImGui::TreeNode(gr.name.c_str())) {
            continue;
        }
        for (int i : gr.items) {
            const GdfStudioSfx& s = sGdfStudioSfx[i];
            if (!f.empty() && (std::string(s.name).find(f) == std::string::npos)) {
                continue;
            }
            ImGui::PushID(i);
            if (ImGui::SmallButton("Play")) {
                PlaySfx(s.id, false);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Swap...")) {
                sSfxPick = i;
            }
            ImGui::SameLine();
            auto sw = sSfxSwap.find(s.id);
            if (sw != sSfxSwap.end()) {
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f), "%s -> %s", s.name + 6, SfxName(sw->second) + 6);
            } else {
                ImGui::Text("%s", s.name + 6);
            }
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
    ImGui::EndChild();
    if (sSfxPick < 0) {
        return;
    }
    const GdfStudioSfx& pick = sGdfStudioSfx[sSfxPick];
    ImGui::Text("Swap %s for:", pick.name + 6);
    ImGui::SameLine();
    if (ImGui::SmallButton("Its own (no swap)")) {
        sSfxSwap.erase(pick.id);
        SaveSounds();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Play as it is now")) {
        PlaySfx(pick.id, true);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Close")) {
        sSfxPick = -1;
        return;
    }
    ImGui::InputTextWithHint("##swapfilter", "Search the one to play instead", sSwapFilter, sizeof(sSwapFilter));
    std::string sf = sSwapFilter;
    std::transform(sf.begin(), sf.end(), sf.begin(), ::toupper);
    ImGui::BeginChild("##swap", ImVec2(0, 0), true);
    for (int i = 0; i < (int)ARRAY_COUNT(sGdfStudioSfx); i++) {
        const GdfStudioSfx& s = sGdfStudioSfx[i];
        if (!sf.empty() && (std::string(s.name).find(sf) == std::string::npos)) {
            continue;
        }
        ImGui::PushID(i);
        if (ImGui::SmallButton("Play")) {
            PlaySfx(s.id, false);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Use")) {
            sSfxSwap[pick.id] = s.id;
            SaveSounds();
        }
        ImGui::SameLine();
        ImGui::Text("%s", s.name + 6);
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// Music
const char* SeqName(s32 seq) {
    if (seq == -1) {
        return "(stop)";
    }
    for (auto& s : sGdfStudioSeq) {
        if (s.id == seq) {
            return s.name + 7;
        }
    }
    return "?";
}

bool SeqCombo(const char* label, s32* seq, bool allowAreaOwn) {
    std::string cur = (*seq == -1) ? (allowAreaOwn ? "The area's own" : "Stop the music")
                                   : ((*seq == -2) ? "None (silence)" : SeqName(*seq));
    bool changed = false;
    if (ImGui::BeginCombo(label, cur.c_str())) {
        if (ImGui::Selectable(allowAreaOwn ? "The area's own" : "Stop the music", *seq == -1)) {
            *seq = -1;
            changed = true;
        }
        if (allowAreaOwn && ImGui::Selectable("None (silence)", *seq == -2)) {
            *seq = -2;
            changed = true;
        }
        for (auto& s : sGdfStudioSeq) {
            std::string l = std::string(s.name + 7) + (s.note[0] ? std::string("  - ") + s.note : "");
            if (ImGui::Selectable(l.c_str(), *seq == s.id)) {
                *seq = s.id;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

char sSeqFilter[64] = "";

void DrawMusicTab(PlayState* play) {
    ImGui::Text("This area's music:");
    ImGui::SameLine();
    if (SeqCombo("##areamusic", &sArea.music, true)) {
        sAreaDirty = true;
        sMusicDelay = 1;
        if (sArea.music == -1) {
            sStatus = "The area's own music again when it next loads";
        }
    }
    ImGui::TextDisabled("(played each time the area loads; Save the area to keep it)");
    if (ImGui::Button("Stop the music")) {
        SEQCMD_STOP_SEQUENCE(SEQ_PLAYER_BGM_MAIN, 10);
    }
    ImGui::SameLine();
    if (ImGui::Button("The game's Audio Editor")) {
        auto w = Ship::Context::GetRawInstance()->GetWindow()->GetGui()->GetGuiWindow("Audio Editor");
        if (w != nullptr) {
            w->Show();
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("SoH's own Audio Editor: swap any piece of music for another everywhere");
    }
    ImGui::InputTextWithHint("##seqfilter", "Search music", sSeqFilter, sizeof(sSeqFilter));
    std::string f = sSeqFilter;
    std::transform(f.begin(), f.end(), f.begin(), ::toupper);
    ImGui::BeginChild("##seq", ImVec2(0, 0), true);
    for (auto& s : sGdfStudioSeq) {
        std::string l = std::string(s.name) + " " + s.note;
        std::string up = l;
        std::transform(up.begin(), up.end(), up.begin(), ::toupper);
        if (!f.empty() && (up.find(f) == std::string::npos)) {
            continue;
        }
        ImGui::PushID(s.id);
        if (ImGui::SmallButton("Play")) {
            SEQCMD_PLAY_SEQUENCE(SEQ_PLAYER_BGM_MAIN, 0, 0, s.id);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Area's")) {
            sArea.music = s.id;
            sAreaDirty = true;
            sMusicDelay = 1;
        }
        ImGui::SameLine();
        ImGui::Text("0x%02X %s", s.id, s.name + 7);
        if (s.note[0]) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", s.note);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// The shot the Studio's camera has now (or the game's)
void CurrentShot(PlayState* play, Vec3f* eye, Vec3f* at, f32* fov) {
    // (the Studio's own camera, or whichever is showing: the game's, or a cutscene's)
    s16 id = (sCam != 0) ? sCam : play->activeCamera;
    Camera* cam = ((id >= 0) && (id < NUM_CAMS)) ? play->cameraPtrs[id] : nullptr;
    if (cam == nullptr) {
        cam = Play_GetCamera(play, CAM_ID_MAIN);
    }
    *eye = cam->eye;
    *at = cam->at;
    *fov = cam->fov;
}

int sSpotSel = -1;

void DrawCamerasTab(PlayState* play) {
    ImGui::TextWrapped("Camera spots: when Link walks into a spot's zone, the camera holds its shot (fixed, or "
                       "watching him from there). Set the shot with the Studio's camera (View), then Add or Set.");
    ImGui::Checkbox("Spots on in play", &sSpotsLive);
    ImGui::SameLine();
    if (ImGui::Button("Add a spot (this shot, zone round Link)")) {
        CamSpot s;
        CurrentShot(play, &s.eye, &s.at, &s.fov);
        s.zone = GET_PLAYER(play)->actor.world.pos;
        s.name = "Spot " + std::to_string(sArea.spots.size() + 1);
        sArea.spots.push_back(s);
        sSpotSel = (int)sArea.spots.size() - 1;
        sAreaDirty = true;
    }
    for (int i = 0; i < (int)sArea.spots.size(); i++) {
        ImGui::PushID(i);
        if (ImGui::Selectable((sArea.spots[i].name + ((i == sSpotIn) ? "   (in it now)" : "")).c_str(), sSpotSel == i)) {
            sSpotSel = i;
        }
        ImGui::PopID();
    }
    if ((sSpotSel < 0) || (sSpotSel >= (int)sArea.spots.size())) {
        return;
    }
    CamSpot& s = sArea.spots[sSpotSel];
    ImGui::Separator();
    char name[64];
    snprintf(name, sizeof(name), "%s", s.name.c_str());
    if (ImGui::InputText("Name", name, sizeof(name))) {
        s.name = name;
        sAreaDirty = true;
    }
    sAreaDirty |= ImGui::Checkbox("On", &s.on);
    ImGui::SameLine();
    sAreaDirty |= ImGui::Checkbox("Watch Link (looks at him from the shot's place)", &s.watch);
    sAreaDirty |= ImGui::DragFloat3("Camera at", &s.eye.x, 2.0f);
    sAreaDirty |= ImGui::DragFloat3("Looking at", &s.at.x, 2.0f);
    sAreaDirty |= ImGui::SliderFloat("Field of view", &s.fov, 15.0f, 110.0f, "%.0f");
    sAreaDirty |= ImGui::DragFloat3("Zone centre", &s.zone.x, 2.0f);
    sAreaDirty |= ImGui::DragFloat("Zone radius", &s.radius, 2.0f, 10.0f, 5000.0f, "%.0f");
    sAreaDirty |= ImGui::DragFloat("Zone height", &s.height, 2.0f, 10.0f, 5000.0f, "%.0f");
    if (ImGui::Button("Set the shot from the camera now")) {
        CurrentShot(play, &s.eye, &s.at, &s.fov);
        sAreaDirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Zone round Link")) {
        s.zone = GET_PLAYER(play)->actor.world.pos;
        sAreaDirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("See it") && (sEdCam != ED_GAME)) {
        sEdEye = s.eye;
        Vec3f d = { s.at.x - s.eye.x, s.at.y - s.eye.y, s.at.z - s.eye.z };
        sEdYaw = atan2f(d.x, d.z);
        sEdPitch = atan2f(d.y, MAX(sqrtf(d.x * d.x + d.z * d.z), 0.001f));
        sEdFov = s.fov;
        sEdCam = ED_FLY;
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete")) {
        sArea.spots.erase(sArea.spots.begin() + sSpotSel);
        sSpotSel = -1;
        sAreaDirty = true;
    }
}

// Cutscenes: the timeline
int sCsSel = -1;
int sKeyTrack = -1, sKeyIndex = -1; // (the key selected: its track, its place)
enum Track { TR_CAM, TR_TEXT, TR_SFX, TR_MUSIC, TR_MOVE, TR_COUNT };
const char* sTrackNames[TR_COUNT] = { "Camera", "Text", "Sound", "Music", "Moves" };
bool sScrubPreview = false;
int sDragKeyTrack = -1, sDragKeyIndex = -1;

s32* KeyFrame(Cutscene& c, int track, int i) {
    switch (track) {
        case TR_CAM:
            return (i < (int)c.cams.size()) ? &c.cams[i].frame : nullptr;
        case TR_TEXT:
            return (i < (int)c.texts.size()) ? &c.texts[i].frame : nullptr;
        case TR_SFX:
            return (i < (int)c.sfx.size()) ? &c.sfx[i].frame : nullptr;
        case TR_MUSIC:
            return (i < (int)c.music.size()) ? &c.music[i].frame : nullptr;
        case TR_MOVE:
            return (i < (int)c.moves.size()) ? &c.moves[i].frame : nullptr;
        default:
            return nullptr;
    }
}

int KeyCount(const Cutscene& c, int track) {
    switch (track) {
        case TR_CAM:
            return (int)c.cams.size();
        case TR_TEXT:
            return (int)c.texts.size();
        case TR_SFX:
            return (int)c.sfx.size();
        case TR_MUSIC:
            return (int)c.music.size();
        case TR_MOVE:
            return (int)c.moves.size();
        default:
            return 0;
    }
}

void DeleteKey(Cutscene& c, int track, int i) {
    switch (track) {
        case TR_CAM:
            c.cams.erase(c.cams.begin() + i);
            break;
        case TR_TEXT:
            c.texts.erase(c.texts.begin() + i);
            break;
        case TR_SFX:
            c.sfx.erase(c.sfx.begin() + i);
            break;
        case TR_MUSIC:
            c.music.erase(c.music.begin() + i);
            break;
        case TR_MOVE:
            c.moves.erase(c.moves.begin() + i);
            break;
        default:
            break;
    }
}

void DrawTimeline(PlayState* play, Cutscene& c) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    f32 labelW = 70.0f, rowH = 22.0f;
    ImVec2 o = ImGui::GetCursorScreenPos();
    f32 w = MAX(ImGui::GetContentRegionAvail().x - labelW - 8.0f, 100.0f);
    f32 h = rowH * (TR_COUNT + 1);
    ImGui::InvisibleButton("##timeline", ImVec2(labelW + w, h));
    bool hovered = ImGui::IsItemHovered();
    ImVec2 m = ImGui::GetIO().MousePos;
    auto fx = [&](f32 frame) { return o.x + labelW + frame / (f32)MAX(c.length, 1) * w; };
    auto xf = [&](f32 x) { return CLAMP((x - o.x - labelW) / w * (f32)c.length, 0.0f, (f32)c.length); };
    dl->AddRectFilled(o, { o.x + labelW + w, o.y + h }, IM_COL32(25, 22, 30, 255));
    // the ruler
    s32 step = (c.length > 600) ? 60 : ((c.length > 200) ? 20 : 10);
    for (s32 f = 0; f <= c.length; f += step) {
        f32 x = fx((f32)f);
        dl->AddLine({ x, o.y }, { x, o.y + h }, IM_COL32(60, 55, 70, 255));
        if ((f % (step * 3)) == 0) {
            char t[16];
            snprintf(t, sizeof(t), "%d", f);
            dl->AddText({ x + 2.0f, o.y + 2.0f }, IM_COL32(170, 170, 190, 255), t);
        }
    }
    static const ImU32 col[TR_COUNT] = { IM_COL32(80, 200, 255, 255), IM_COL32(255, 255, 255, 255),
                                         IM_COL32(120, 255, 120, 255), IM_COL32(255, 160, 220, 255),
                                         IM_COL32(255, 180, 60, 255) };
    int hoverTrack = -1, hoverKey = -1;
    for (int t = 0; t < TR_COUNT; t++) {
        f32 y = o.y + rowH * (t + 1);
        dl->AddLine({ o.x, y }, { o.x + labelW + w, y }, IM_COL32(50, 45, 60, 255));
        dl->AddText({ o.x + 4.0f, y + 4.0f }, col[t], sTrackNames[t]);
        for (int i = 0; i < KeyCount(c, t); i++) {
            f32 x = fx((f32)*KeyFrame(c, t, i));
            ImVec2 ctr = { x, y + rowH * 0.5f };
            bool sel = (sKeyTrack == t) && (sKeyIndex == i);
            f32 r = sel ? 7.0f : 5.0f;
            dl->AddQuadFilled({ ctr.x, ctr.y - r }, { ctr.x + r, ctr.y }, { ctr.x, ctr.y + r }, { ctr.x - r, ctr.y },
                              col[t]);
            if (sel) {
                dl->AddQuad({ ctr.x, ctr.y - r - 2 }, { ctr.x + r + 2, ctr.y }, { ctr.x, ctr.y + r + 2 },
                            { ctr.x - r - 2, ctr.y }, IM_COL32(255, 255, 0, 255), 2.0f);
            }
            if (hovered && (fabsf(m.x - ctr.x) < 7.0f) && (fabsf(m.y - ctr.y) < 9.0f)) {
                hoverTrack = t;
                hoverKey = i;
            }
        }
    }
    // the playhead
    f32 px = fx((f32)((sCs.index == sCsSel) && !sCs.preview ? (s32)sCs.frame : sScrub));
    dl->AddLine({ px, o.y }, { px, o.y + h }, IM_COL32(255, 220, 60, 255), 2.0f);
    // clicking: a key selects it (dragging it moves it in time); the ruler or empty track moves the playhead
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hoverTrack >= 0) {
            sKeyTrack = hoverTrack;
            sKeyIndex = hoverKey;
            sDragKeyTrack = hoverTrack;
            sDragKeyIndex = hoverKey;
        } else {
            sScrub = (s32)xf(m.x);
        }
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && (sDragKeyTrack >= 0)) {
        s32* fr = KeyFrame(c, sDragKeyTrack, sDragKeyIndex);
        if (fr != nullptr) {
            s32 nf = (s32)xf(m.x);
            if (nf != *fr) {
                *fr = nf;
                sAreaDirty = true;
            }
            sScrub = *fr;
        }
    } else {
        sDragKeyTrack = -1;
        if (hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left) && (hoverTrack < 0)) {
            sScrub = (s32)xf(m.x);
        }
    }
    if (hovered && (hoverTrack >= 0)) {
        ImGui::SetTooltip("%s key at frame %d", sTrackNames[hoverTrack], *KeyFrame(c, hoverTrack, hoverKey));
    }
}

void DrawKeyEditor(PlayState* play, Cutscene& c) {
    if ((sKeyTrack < 0) || (sKeyIndex < 0) || (sKeyIndex >= KeyCount(c, sKeyTrack))) {
        ImGui::TextDisabled("Click a key on the timeline to edit it.");
        return;
    }
    ImGui::PushID(sKeyTrack * 10000 + sKeyIndex);
    s32* fr = KeyFrame(c, sKeyTrack, sKeyIndex);
    sAreaDirty |= ImGui::DragInt("Frame", fr, 1.0f, 0, c.length);
    switch (sKeyTrack) {
        case TR_CAM: {
            CamKey& k = c.cams[sKeyIndex];
            sAreaDirty |= ImGui::DragFloat3("Camera at", &k.eye.x, 2.0f);
            sAreaDirty |= ImGui::DragFloat3("Looking at", &k.at.x, 2.0f);
            sAreaDirty |= ImGui::SliderFloat("Field of view", &k.fov, 15.0f, 110.0f, "%.0f");
            if (ImGui::Button("Set from the camera now")) {
                CurrentShot(play, &k.eye, &k.at, &k.fov);
                sAreaDirty = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Put the Studio's camera there")) {
                sEdEye = k.eye;
                Vec3f d = { k.at.x - k.eye.x, k.at.y - k.eye.y, k.at.z - k.eye.z };
                sEdYaw = atan2f(d.x, d.z);
                sEdPitch = atan2f(d.y, MAX(sqrtf(d.x * d.x + d.z * d.z), 0.001f));
                sEdFov = k.fov;
                sEdCam = ED_FLY;
            }
            break;
        }
        case TR_TEXT: {
            TextKey& k = c.texts[sKeyIndex];
            char buf[1024];
            snprintf(buf, sizeof(buf), "%s", k.text.c_str());
            if (ImGui::InputTextMultiline("Text", buf, sizeof(buf), ImVec2(0, 80))) {
                k.text = buf;
                sAreaDirty = true;
            }
            ImGui::TextDisabled("A new line is a new line in the box; an empty line starts a new box. Colours: {red} "
                                "{green} {blue} {yellow} {white}.");
            sAreaDirty |= ImGui::Checkbox("Hold the cutscene until it's closed", &k.wait);
            break;
        }
        case TR_SFX: {
            SfxKey& k = c.sfx[sKeyIndex];
            ImGui::Text("Sound: %s", SfxName(k.sfx) + 6);
            static char f[64] = "";
            ImGui::InputTextWithHint("##ksfx", "Search the sound", f, sizeof(f));
            std::string sf = f;
            std::transform(sf.begin(), sf.end(), sf.begin(), ::toupper);
            if (!sf.empty()) {
                ImGui::BeginChild("##ksfxl", ImVec2(0, 140), true);
                for (auto& s : sGdfStudioSfx) {
                    if (std::string(s.name).find(sf) == std::string::npos) {
                        continue;
                    }
                    ImGui::PushID(s.id);
                    if (ImGui::SmallButton("Play")) {
                        PlaySfx(s.id, true);
                    }
                    ImGui::SameLine();
                    if (ImGui::Selectable(s.name + 6, k.sfx == s.id)) {
                        k.sfx = s.id;
                        sAreaDirty = true;
                    }
                    ImGui::PopID();
                }
                ImGui::EndChild();
            }
            break;
        }
        case TR_MUSIC: {
            MusicKey& k = c.music[sKeyIndex];
            sAreaDirty |= SeqCombo("Music", &k.seq, false);
            break;
        }
        case TR_MOVE: {
            MoveKey& k = c.moves[sKeyIndex];
            ImGui::Text("%s", k.player ? "Link" : GdfMapEditor_ActorLabel(k.actorId));
            sAreaDirty |= ImGui::DragFloat3("To", &k.pos.x, 2.0f);
            int yaw = (int)((f32)k.yaw * (360.0f / 65536.0f));
            if (ImGui::SliderInt("Facing", &yaw, -180, 180, "%d deg")) {
                k.yaw = (s16)((f32)yaw * (65536.0f / 360.0f));
                sAreaDirty = true;
            }
            Actor* sel = GdfMapEditor_Selected();
            if ((sel != nullptr) && ImGui::Button("From where the selected one stands now")) {
                k.pos = sel->world.pos;
                k.yaw = sel->shape.rot.y;
                sAreaDirty = true;
            }
            break;
        }
        default:
            break;
    }
    if (ImGui::Button("Delete this key")) {
        DeleteKey(c, sKeyTrack, sKeyIndex);
        sKeyTrack = sKeyIndex = -1;
        sAreaDirty = true;
    }
    ImGui::PopID();
}

void DrawCutscenesTab(PlayState* play) {
    if (ImGui::Button("New cutscene")) {
        Cutscene c;
        c.name = "Cutscene " + std::to_string(sArea.cutscenes.size() + 1);
        c.zone = GET_PLAYER(play)->actor.world.pos;
        sArea.cutscenes.push_back(c);
        sCsSel = (int)sArea.cutscenes.size() - 1;
        sAreaDirty = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(%d in this area)", (int)sArea.cutscenes.size());
    for (int i = 0; i < (int)sArea.cutscenes.size(); i++) {
        ImGui::PushID(i);
        if (ImGui::Selectable(sArea.cutscenes[i].name.c_str(), sCsSel == i)) {
            sCsSel = i;
            sKeyTrack = sKeyIndex = -1;
        }
        ImGui::PopID();
    }
    if ((sCsSel < 0) || (sCsSel >= (int)sArea.cutscenes.size())) {
        return;
    }
    Cutscene& c = sArea.cutscenes[sCsSel];
    ImGui::Separator();
    char name[64];
    snprintf(name, sizeof(name), "%s", c.name.c_str());
    if (ImGui::InputText("Name", name, sizeof(name))) {
        c.name = name;
        sAreaDirty = true;
    }
    sAreaDirty |= ImGui::DragInt("Length (frames, 20 a second)", &c.length, 1.0f, 1, 36000);
    if (ImGui::BeginCombo("Plays", sCsTriggerNames[c.trigger])) {
        for (int t = 0; t < CS_TRIGGER_COUNT; t++) {
            if (ImGui::Selectable(sCsTriggerNames[t], c.trigger == t)) {
                c.trigger = t;
                sAreaDirty = true;
            }
        }
        ImGui::EndCombo();
    }
    if (c.trigger != CS_MANUAL) {
        sAreaDirty |= ImGui::Checkbox("Once each time the area loads", &c.once);
    }
    if (c.trigger == CS_ZONE) {
        sAreaDirty |= ImGui::DragFloat3("Zone centre", &c.zone.x, 2.0f);
        sAreaDirty |= ImGui::DragFloat("Zone radius", &c.radius, 2.0f, 10.0f, 5000.0f, "%.0f");
        if (ImGui::Button("Zone round Link")) {
            c.zone = GET_PLAYER(play)->actor.world.pos;
            sAreaDirty = true;
        }
    }
    sAreaDirty |= ImGui::Checkbox("Black bars", &c.letterbox);
    ImGui::SameLine();
    sAreaDirty |= ImGui::Checkbox("The actors it moves hold still", &c.holdActors);

    // playing it
    bool playing = (sCs.index == sCsSel) && !sCs.preview;
    if (ImGui::Button(playing ? "Stop" : "Play")) {
        if (playing) {
            CutsceneEnd(play);
        } else {
            sEdCam = ED_GAME;
            if (sCamOwner == OWN_EDITOR) {
                StudioCameraOff(play);
            }
            CutsceneStart(play, sCsSel, false);
        }
    }
    ImGui::SameLine();
    bool preview = (sCs.index == sCsSel) && sCs.preview;
    if (ImGui::Checkbox("Preview at the playhead", &preview)) {
        if (preview) {
            sEdCam = ED_GAME;
            CutsceneStart(play, sCsSel, true);
        } else {
            CutsceneEnd(play);
        }
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ImGui::SliderInt("##scrub", &sScrub, 0, c.length, "frame %d");

    DrawTimeline(play, c);

    // adding keys at the playhead
    if (ImGui::Button("+ Camera (this shot)")) {
        CamKey k;
        k.frame = sScrub;
        CurrentShot(play, &k.eye, &k.at, &k.fov);
        c.cams.push_back(k);
        sKeyTrack = TR_CAM;
        sKeyIndex = (int)c.cams.size() - 1;
        sAreaDirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Text")) {
        c.texts.push_back({ sScrub, "...", true });
        sKeyTrack = TR_TEXT;
        sKeyIndex = (int)c.texts.size() - 1;
        sAreaDirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Sound")) {
        c.sfx.push_back({ sScrub, NA_SE_SY_CORRECT_CHIME });
        sKeyTrack = TR_SFX;
        sKeyIndex = (int)c.sfx.size() - 1;
        sAreaDirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Music")) {
        c.music.push_back({ sScrub, -1 });
        sKeyTrack = TR_MUSIC;
        sKeyIndex = (int)c.music.size() - 1;
        sAreaDirty = true;
    }
    Actor* sel = GdfMapEditor_Selected();
    if (ImGui::Button("+ Move: the selected one, where it stands") && (sel != nullptr)) {
        MoveKey k;
        k.frame = sScrub;
        k.player = (sel->category == ACTORCAT_PLAYER);
        k.actorId = sel->id;
        k.home = sel->home.pos;
        // (an actor already in the cutscene keeps the start it was found by)
        for (auto& o : c.moves) {
            if (!k.player && !o.player && (o.actorId == sel->id) && (Math_Vec3f_DistXYZ(&o.pos, &sel->world.pos) < 2000.0f)) {
                k.home = o.home;
                break;
            }
        }
        k.pos = sel->world.pos;
        k.yaw = sel->shape.rot.y;
        c.moves.push_back(k);
        sKeyTrack = TR_MOVE;
        sKeyIndex = (int)c.moves.size() - 1;
        sAreaDirty = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Move: Link, where he stands")) {
        Player* p = GET_PLAYER(play);
        MoveKey k;
        k.frame = sScrub;
        k.player = true;
        k.actorId = ACTOR_PLAYER;
        k.pos = p->actor.world.pos;
        k.yaw = p->actor.shape.rot.y;
        c.moves.push_back(k);
        sKeyTrack = TR_MOVE;
        sKeyIndex = (int)c.moves.size() - 1;
        sAreaDirty = true;
    }
    ImGui::Separator();
    DrawKeyEditor(play, c);
    ImGui::Separator();
    if (ImGui::Button("Delete this cutscene")) {
        CutsceneEnd(play);
        sArea.cutscenes.erase(sArea.cutscenes.begin() + sCsSel);
        sCsSel = -1;
        sAreaDirty = true;
    }
}

// The game's own cutscenes: pick one, hold it at a frame, frame a new shot with the Studio's camera, keep it
void DrawGameCutscenesTab(PlayState* play) {
    bool playing = GameCsPlaying(play);
    std::string id = playing ? GameCsId(play) : sGcsSel;
    if (playing) {
        s32 frame = sHold ? sHoldFrame : (s32)play->csCtx.frames;
        ImGui::TextColored(ImVec4(0.6f, 1.0f, 0.6f, 1.0f), "Playing: %s", id.c_str());
        ImGui::Text("Frame %d of %d", frame, GameCsLength(play));
        if (ImGui::Button(sHold ? "Go on" : "Hold here")) {
            sHold = !sHold;
            sHoldFrame = (s32)play->csCtx.frames;
        }
        if (sHold) {
            ImGui::SameLine();
            if (ImGui::Button("-10")) {
                sHoldFrame = MAX(sHoldFrame - 10, 0);
            }
            ImGui::SameLine();
            if (ImGui::Button("-1")) {
                sHoldFrame = MAX(sHoldFrame - 1, 0);
            }
            ImGui::SameLine();
            if (ImGui::Button("+1")) {
                sHoldFrame++;
            }
            ImGui::SameLine();
            if (ImGui::Button("+10")) {
                sHoldFrame += 10;
            }
        }
        ImGui::TextDisabled("Holding replays the frame held, over and over (a text box or a sound on that very frame can "
                            "come again); stepping back is rough, as the game only goes forward.");
        int cam = sEdCam;
        ImGui::RadioButton("The cutscene's camera", &cam, ED_GAME);
        ImGui::SameLine();
        ImGui::RadioButton("The Studio's (fly) camera", &cam, ED_FLY);
        if (cam != sEdCam) {
            if (cam == ED_FLY) {
                SeedEditorCamera(play);
            }
            sEdCam = cam;
        }
        static int sMode = GCS_CUT;
        ImGui::SetNextItemWidth(220.0f);
        ImGui::Combo("New shot", &sMode, sGcsModeNames, GCS_MODE_COUNT);
        if (ImGui::Button("Keep this shot at this frame")) {
            GameCs& c = GameCsFor(play, id);
            GcsKey k;
            k.frame = frame;
            k.mode = sMode;
            CurrentShot(play, &k.eye, &k.at, &k.fov);
            // (one shot to a frame: a new one there replaces it)
            c.keys.erase(std::remove_if(c.keys.begin(), c.keys.end(), [&](const GcsKey& o) { return o.frame == frame; }),
                         c.keys.end());
            c.keys.push_back(k);
            SaveGameCs();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("The shot showing now (the Studio's camera, or the cutscene's own) kept for this frame "
                              "of this cutscene: from now on it plays with it. Saved at once.");
        }
        ImGui::SameLine();
        if (ImGui::Button("The game's camera from this frame")) {
            GameCs& c = GameCsFor(play, id);
            GcsKey k;
            k.frame = frame;
            k.mode = GCS_GAME;
            c.keys.erase(std::remove_if(c.keys.begin(), c.keys.end(), [&](const GcsKey& o) { return o.frame == frame; }),
                         c.keys.end());
            c.keys.push_back(k);
            SaveGameCs();
        }
    } else {
        ImGui::TextWrapped("No game cutscene is playing. Start one (below, or as you play), then Hold it at a frame, "
                           "fly the Studio's camera to the shot you want, and keep it: from then on the cutscene "
                           "plays with your shot. Kept in mods/studio/game_cutscenes.json.");
        sHold = false;
    }
    ImGui::Separator();
    // this area's own cutscenes (an entrance's cutscene layers), played from the start
    ImGui::Text("This area's entrance cutscenes:");
    for (int n = 0; n <= 10; n++) {
        ImGui::PushID(n);
        char b[16];
        snprintf(b, sizeof(b), "%d", n);
        if (ImGui::SmallButton(b) && (play->transitionTrigger == TRANS_TRIGGER_OFF)) {
            sEdCam = ED_GAME;
            gSaveContext.nextCutsceneIndex = (u16)(0xFFF0 + n);
            play->nextEntranceIndex = (s16)gSaveContext.entranceIndex;
            play->transitionTrigger = TRANS_TRIGGER_START;
            play->transitionType = TRANS_TYPE_FADE_BLACK;
        }
        ImGui::PopID();
        ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::TextDisabled("(an area without that cutscene just loads as it is)");
    ImGui::Separator();
    // the cutscenes reshot
    ImGui::Text("Reshot cutscenes (%d):", (int)sGameCs.size());
    ImGui::BeginChild("##gcs", ImVec2(0, 120), true);
    for (auto& [cid, c] : sGameCs) {
        ImGui::PushID(cid.c_str());
        if (ImGui::Checkbox("##on", &c.on)) {
            SaveGameCs();
        }
        ImGui::SameLine();
        if (ImGui::Selectable(c.name.c_str(), id == cid)) {
            sGcsSel = cid;
        }
        if ((c.csIndex >= 0xFFF0) && (c.entrance >= 0)) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Play") && (play->transitionTrigger == TRANS_TRIGGER_OFF)) {
                sEdCam = ED_GAME;
                gSaveContext.nextCutsceneIndex = (u16)c.csIndex;
                play->nextEntranceIndex = (s16)c.entrance;
                play->transitionTrigger = TRANS_TRIGGER_START;
                play->transitionType = TRANS_TYPE_FADE_BLACK;
            }
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    auto it = sGameCs.find(id);
    if (it == sGameCs.end()) {
        return;
    }
    GameCs& c = it->second;
    char name[128];
    snprintf(name, sizeof(name), "%s", c.name.c_str());
    if (ImGui::InputText("Name", name, sizeof(name))) {
        c.name = name;
        sGameCsDirty = true;
    }
    std::sort(c.keys.begin(), c.keys.end(), [](const GcsKey& a, const GcsKey& b) { return a.frame < b.frame; });
    int del = -1;
    for (int i = 0; i < (int)c.keys.size(); i++) {
        GcsKey& k = c.keys[i];
        ImGui::PushID(i);
        ImGui::SetNextItemWidth(70.0f);
        sGameCsDirty |= ImGui::DragInt("##f", &k.frame, 1.0f, 0, 36000, "f %d");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(190.0f);
        sGameCsDirty |= ImGui::Combo("##m", &k.mode, sGcsModeNames, GCS_MODE_COUNT);
        if (playing && (id == GameCsId(play))) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Hold there")) {
                sHold = true;
                sHoldFrame = k.frame;
            }
            if (k.mode != GCS_GAME) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Retake")) {
                    CurrentShot(play, &k.eye, &k.at, &k.fov);
                    sGameCsDirty = true;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("This shot becomes the one showing now");
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Fly from it")) {
                    sEdEye = k.eye;
                    Vec3f d = { k.at.x - k.eye.x, k.at.y - k.eye.y, k.at.z - k.eye.z };
                    sEdYaw = atan2f(d.x, d.z);
                    sEdPitch = atan2f(d.y, MAX(sqrtf(d.x * d.x + d.z * d.z), 0.001f));
                    sEdFov = k.fov;
                    sEdSeeded = true;
                    sEdCam = ED_FLY;
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete")) {
            del = i;
        }
        ImGui::PopID();
    }
    if (del >= 0) {
        c.keys.erase(c.keys.begin() + del);
        sGameCsDirty = true;
    }
    if (sGameCsDirty && ImGui::Button("Save the shots")) {
        SaveGameCs();
    }
    ImGui::SameLine();
    if (ImGui::Button("Forget this cutscene's shots")) {
        sGameCs.erase(it);
        sGcsSel.clear();
        SaveGameCs();
    }
}

class GdfStudioWindow : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;
    void InitElement() override {
    }
    void UpdateElement() override {
    }
    void DrawElement() override;
};

void GdfStudioWindow::DrawElement() {
    PlayState* play = gPlayState;
    sUnseen = 0;
    if ((play == nullptr) || (GET_PLAYER(play) == nullptr)) {
        ImGui::TextDisabled("Load a save: the Studio works on the area being played.");
        return;
    }
    if (AreaKey(play) != sAreaKey) {
        LoadArea(play);
    }
    GameView v = ViewRect();
    if (v.ok) {
        ViewInput(play, v);
    }
    ImGui::Text("%s", SohUtils::GetSceneName(play->sceneNum).c_str());
    ImGui::SameLine();
    if (sAreaDirty) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.15f, 0.55f, 1.0f));
    }
    if (ImGui::Button(sAreaDirty ? "Save the area's Studio*" : "Save the area's Studio")) {
        SaveArea();
    }
    if (sAreaDirty) {
        ImGui::PopStyleColor();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Camera spots, cutscenes and the area's music: mods/studio/%s.json\n(actors moved are kept in "
                          "the Map Editor's layout: its Save)",
                          sAreaKey.c_str());
    }
    if (!sStatus.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.9f, 0.7f, 1.0f, 1.0f), "%s", sStatus.c_str());
    }
    if (ImGui::BeginTabBar("##studio")) {
        if (ImGui::BeginTabItem("View")) {
            DrawViewTab(play);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Areas")) {
            DrawAreasTab(play);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Sounds")) {
            DrawSoundsTab(play);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Music")) {
            DrawMusicTab(play);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Cameras")) {
            DrawCamerasTab(play);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Game cutscenes")) {
            DrawGameCutscenesTab(play);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Cutscenes")) {
            DrawCutscenesTab(play);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Map Editor")) {
            GdfMapEditor_DrawEditor();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

// The cutscenes' text boxes: the Studio's own text, in the game's box (colours as words, lines and boxes as typed)
std::string GameText(const std::string& in) {
    std::string out;
    static const std::pair<const char*, const char*> colours[] = { { "{red}", "\x05\x41" },
                                                                    { "{green}", "\x05\x42" },
                                                                    { "{blue}", "\x05\x43" },
                                                                    { "{yellow}", "\x05\x46" },
                                                                    { "{white}", "\x05\x40" } };
    for (size_t i = 0; i < in.size(); i++) {
        bool done = false;
        for (auto& c : colours) {
            size_t n = strlen(c.first);
            if (in.compare(i, n, c.first) == 0) {
                out += c.second;
                i += n - 1;
                done = true;
                break;
            }
        }
        if (done) {
            continue;
        }
        if (in[i] == '\r') {
            continue;
        }
        if (in[i] == '\n') {
            if ((i + 1 < in.size()) && (in[i + 1] == '\n')) {
                out += '\x04'; // (an empty line: a new box)
                i++;
            } else {
                out += '\x01';
            }
            continue;
        }
        out += in[i];
    }
    out += '\x02';
    return out;
}

void RegisterStudio() {
    LoadSounds();
    LoadGameCs();
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPlayerUpdate>(OnFrame);
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSceneInit>([](int16_t) {
        // (a new area: its own camera gone with the old one; its music and its cutscenes from the start; what was
        // changed in the last area's Studio kept)
        if (sAreaDirty) {
            SaveArea();
        }
        sCam = 0;
        sCamOwner = OWN_NONE;
        sCs = CsPlay();
        sEdCam = ED_GAME;
        sEdSeeded = false;
        sHold = false;
        sAreaKey.clear();
        sCsDone.clear();
        sCsInside.clear();
        sMusicDelay = 20;
        sLoadDelay = 30;
        sSpotIn = -1;
    });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPlayDestroy>([]() {
        sCam = 0;
        sCamOwner = OWN_NONE;
        sCs = CsPlay();
        sEdCam = ED_GAME;
    });
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnOpenText>([](uint16_t* textId, bool* fromTable) {
        if (*textId != kStudioTextId) {
            return;
        }
        CustomMessage msg = CustomMessage(GameText(sPendingText), TEXTBOX_TYPE_BLACK, TEXTBOX_POS_BOTTOM);
        msg.LoadIntoFont();
        *fromTable = false;
    });
}

RegisterShipInitFunc initFunc(RegisterStudio, {});

} // namespace

extern "C" u16 GdfStudio_RemapSfx(u16 sfxId) {
    if (sSfxBypass || sSfxSwap.empty()) {
        return sfxId;
    }
    auto it = sSfxSwap.find(sfxId);
    return (it != sSfxSwap.end()) ? it->second : sfxId;
}

extern "C" void GdfStudio_FilterInput(PlayState* play, Player* player, Input* input) {
    if ((play == nullptr) || (player != GET_PLAYER(play))) {
        return;
    }
    bool held = (sEdCam != ED_GAME) || ((sCs.index >= 0) && !sCs.preview);
    if (!held) {
        return;
    }
    // (the Studio's camera or one of its cutscenes has him: he stands; text boxes read the controller themselves)
    input->cur.button = input->press.button = input->rel.button = 0;
    input->cur.stick_x = input->cur.stick_y = input->rel.stick_x = input->rel.stick_y = 0;
}

extern "C" s32 GdfStudio_OwnCamera(s16 camId) {
    return (sCam != 0) && (camId == sCam);
}

std::shared_ptr<Ship::GuiWindow> GdfStudio_CreateWindow() {
    return std::make_shared<GdfStudioWindow>(CVAR_WINDOW("GdfStudio"), "Ganondorf Studio", ImVec2(620, 760));
}
