// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The troll (troll_scene.cpp): the remastered picture TECHNO ends on and PANICEND switches off, as a scene of depth
// layers with snow, mist and lights between them, made once and shared by the two parts so it stays on screen from
// one to the other.

#pragma once

namespace parts {

// Queues the scene's loading as preparation steps (demo/preparation.hpp): its layers (TROLL_BACK, TROLL_FRONT, TROLL_RIM
// and TROLL_SHINE, tools/troll_layers.py) read and compressed on the worker, its textures made between frames.
void PrepareTrollScene();

// Makes the scene's textures if they are not there yet, finishing its preparation; false when a layer is missing (the
// debug output says which).
bool LoadTrollScene();

// Frees the scene's textures; the next LoadTrollScene makes them again.
void FreeTrollScene();

// Where the scene is: its time, how it moves and how the screen shows it.
struct TrollView {
    float secondsSinceLanding = 0.0f;  // negative while it slides in
    float slide = 0.0f;                // pixels right of its place (the 1993 slide and shake)
    float slideSpeed = 0.0f;           // pixels a second it moves left, for the motion blur
    float shakeY = 0.0f;               // the camera's jolt, pixels down
    float tilt = 0.0f;                 // the camera's roll, degrees
    float heightShare = 1.0f;          // squeezed to this share of the screen's height about its middle row
    float stretch = 1.0f;              // widened by this about the screen's middle column
    float snow = 1.0f;                 // the snow's brightness
    bool forGlow = false;              // drawn into the afterglow's capture: no stars, near flakes or vignette
};

// Draws the whole scene over the screen (render::BeginScreenSpace's projection): sky, stars and aurora, mountains,
// mist, far snow, the troll and his lights, the landing's burst, near snow and the vignette. Leaves blending off.
void DrawTrollScene(const TrollView &view);

// Whether DrawTrollScene covers every pixel of the screen for a view of the full height at secondsSinceLanding (the
// troll sliding in with the slide's target made): the caller need not clear.
bool TrollSceneCoversScreen(float secondsSinceLanding);

// The scene's picture alone added faintly over the screen, times the colour given: the ghost a picture tube keeps.
void DrawTrollGhost(float secondsSinceLanding, float red, float green, float blue);

}  // namespace parts
