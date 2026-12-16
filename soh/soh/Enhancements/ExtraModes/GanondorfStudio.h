// Copyright (c) 2026 Grimsfrost. All rights reserved. No copying, editing or additions, by people or AI tools, without the author's written consent. See AI-POLICY.md.
#pragma once

// "Play as Ganondorf": Ganondorf Studio, the game editor (Dev Tools > Ganondorf Studio). Include after z64.h.

#ifdef __cplusplus
extern "C" {
#endif

// Audio_PlaySfxGeneral: a sound effect as the Studio has it swapped for another (the same one when not)
u16 GdfStudio_RemapSfx(u16 sfxId);
// Player_Update, with the input Link is about to act on: nothing of his while the Studio's camera or a Studio
// cutscene has him
void GdfStudio_FilterInput(PlayState* play, Player* player, Input* input);
// The Studio's own camera (its editor view, a camera spot, a cutscene): left as it's set
s32 GdfStudio_OwnCamera(s16 camId);

#ifdef __cplusplus
}

// GanondorfMapEditor.cpp, for the Studio (the Map Editor inside it, and its selection shared)
void GdfMapEditor_DrawEditor();
void GdfMapEditor_Select(Actor* actor);
Actor* GdfMapEditor_Selected();
void GdfMapEditor_Moved(Actor* actor); // (moved or turned: kept in the area's layout)
const char* GdfMapEditor_ActorLabel(s16 id);
#endif
