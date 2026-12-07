// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The script (timeline.hpp). Each part's start is the soundtrack's sample, less the first one, at which the 1993
// loader started it (48 kHz), measured on the 1993 demo; between PANICEND and MNTSCRL the 1993 loader waited for the
// music's next order with the screen black, which PANICEND's end holds here.

#include "demo/timeline.hpp"

#include <array>

#include "parts/parts.hpp"

namespace demo {

namespace {

void DoNothing()
{
    // A part without resources to make or free.
}

// How long before its start a part is prepared: most need about 20 seconds of the parts before them; those whose
// parts before leave little processor time start earlier.
constexpr double PREPARE_AHEAD = 20.0;

constexpr std::array PARTS = {
    Part{"ALKU", 0.0, 79.8720, PREPARE_AHEAD, DoNothing, parts::StartAlku, parts::DrawAlku, parts::StopAlku},
    Part{"U2A", 79.8720, 101.3171, 80.0, parts::PrepareShipFlight, parts::StartShipFlight, parts::DrawShipFlight, parts::StopShipFlight},
    Part{"PAM", 101.3171, 106.6962, PREPARE_AHEAD, DoNothing, parts::StartExplosion, parts::DrawExplosion, parts::StopExplosion},
    Part{"BEGLOGO", 106.6962, 108.9934, PREPARE_AHEAD, parts::PrepareBeglogo, parts::StartBeglogo, parts::DrawBeglogo, parts::StopBeglogo},
    Part{"GLENZ", 108.9934, 152.6684, PREPARE_AHEAD, parts::PrepareGlenz, parts::StartGlenz, parts::DrawGlenz, parts::StopGlenz},
    Part{"TUNNELI", 152.6684, 167.8211, PREPARE_AHEAD, parts::PrepareTunnel, parts::StartTunnel, parts::DrawTunnel, parts::StopTunnel},
    Part{"TECHNO", 167.8211, 224.7226, PREPARE_AHEAD, parts::PrepareTechno, parts::StartTechno, parts::DrawTechno, parts::StopTechno},
    Part{"PANICEND", 224.7226, 231.1862, PREPARE_AHEAD, DoNothing, parts::StartPanicEnd, parts::DrawPanicEnd, parts::StopPanicEnd},
    Part{"MNTSCRL", 231.1862, 260.2505, PREPARE_AHEAD, parts::PrepareMntscrl, parts::StartMntscrl, parts::DrawMntscrl, parts::StopMntscrl},
    Part{"LNS&ZOOM", 260.2505, 305.6518, PREPARE_AHEAD, parts::PrepareLnszoom, parts::StartLnszoom, parts::DrawLnszoom, parts::StopLnszoom},
    Part{"PLZPART", 305.6518, 372.9834, PREPARE_AHEAD, parts::PreparePlasma, parts::StartPlasma, parts::DrawPlasmaPart, parts::StopPlasma},
    Part{"MINVBALL", 372.9834, 409.7954, PREPARE_AHEAD, parts::PrepareVectorBalls, parts::StartVectorBalls, parts::DrawVectorBalls, parts::StopVectorBalls},
    Part{"RAYSCRL", 409.7954, 439.3162, 65.0, parts::PrepareRayScroller, parts::StartRayScroller, parts::DrawRayScroller, parts::StopRayScroller},
    Part{"3DSINFLD", 439.3162, 468.3948, 150.0, parts::PrepareSineField, parts::StartSineField, parts::DrawSineField, parts::StopSineField},
    Part{"JPLOGO", 468.3948, 479.6095, PREPARE_AHEAD, parts::PreloadJellyPicture, parts::StartJellyPicture, parts::DrawJellyPicture, parts::StopJellyPicture},
    Part{"U2E", 479.6095, 535.2269, PREPARE_AHEAD, parts::PrepareCityFlight, parts::StartCityFlight, parts::DrawCityFlight, parts::StopCityFlight},
    Part{"ENDLOGO", 535.2269, 543.9019, 60.0, parts::PrepareEndLogo, parts::StartEndLogo, parts::DrawEndLogo, parts::StopEndLogo},
    Part{"CRED", 543.9019, 652.3687, PREPARE_AHEAD, parts::PrepareCredits, parts::StartCredits, parts::DrawCredits, parts::StopCredits},
    Part{"ENDSCRL", 652.3687, 980.5797, PREPARE_AHEAD, parts::PrepareEndScroller, parts::StartEndScroller, parts::DrawEndScroller, parts::StopEndScroller},
};

// The 1993 loader: Skaven's module from its start; Purple Motion's from the glenz vectors; Skaven's again, from order
// 18, for the city flight and the end.
constexpr std::array MUSIC_CUES = {
    MusicCue{0.0, 0, 0},
    MusicCue{108.9934, 1, 0},
    MusicCue{479.6095, 0, 18},
};

}  // namespace

std::span<const Part> GetParts()
{
    return PARTS;
}

std::span<const MusicCue> GetMusicCues()
{
    return MUSIC_CUES;
}

}  // namespace demo
