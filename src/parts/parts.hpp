// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The remastered parts (one file each in parts/), as the timeline runs them (demo/timeline.cpp).

#pragma once

#include "demo/timeline.hpp"

namespace parts {

// A part not remastered yet: its name and how far through it the demo is, so the timing can be followed.
void DrawPlaceholder(const demo::PartTime &time);

// The remaster's credit, drawn by ALKU in the 1993 opening black before its first title (remaster_credit.cpp): seconds
// into ALKU.
void StartRemasterCredit();
void DrawRemasterCredit(double seconds);
void StopRemasterCredit();

// ALKU: the opening titles and the night landscape (alku.cpp).
void StartAlku();
void DrawAlku(const demo::PartTime &time);
void StopAlku();

// ALKU's night backdrop for the parts after it (U2A's ships fly over it, PAM explodes over it): the landscape panned
// as ALKU left it, with its aurora, stars and mist still moving, under the vignette. seconds counts from ALKU's start
// and goes on past its end (the pan holds where ALKU's scroll ended). DrawNightBackdrop draws over what is on the screen
// (no clear) in the viewport set (the screen's, or the bloom's small target, where stars is false: a star there would
// be several screen pixels wide), and puts back the projection and modelview matrices, the viewport, the
// blend function and whether depth test, culling, blending and 2D texturing were on, and the depth write mask; it
// leaves the matrix mode GL_MODELVIEW and unit 0 active, with point sprites off. ALKU prepares it and leaves it
// prepared; the last part to draw it releases it (Prepare is harmless when it already is). With stars (on the screen) it
// is drawn through a texture of its own, a sixth of it renewed each frame (alku.cpp).
void PrepareNightBackdrop();
void DrawNightBackdrop(double seconds, bool stars);
void ReleaseNightBackdrop();

// BEGLOGO: the title picture (beglogo.cpp). Prepare reads the picture ahead; GLENZ is handed it loaded.
void PrepareBeglogo();
void StartBeglogo();
void DrawBeglogo(const demo::PartTime &time);
void StopBeglogo();

// MNTSCRL: the forest scroller (mntscrl.cpp). Prepare queues its picture, textures and meshes (demo/preparation.hpp);
// Start finishes them.
void PrepareMntscrl();
void StartMntscrl();
void DrawMntscrl(const demo::PartTime &time);
void StopMntscrl();

// LNS&ZOOM: the face, the lens and the rotozoomer (lnszoom.cpp). Prepare queues its picture, its tile and its paths
// (demo/preparation.hpp); Start finishes them.
void PrepareLnszoom();
void StartLnszoom();
void DrawLnszoom(const demo::PartTime &time);
void StopLnszoom();

// GLENZ: the glass polyhedra on the checkerboard (glenz.cpp). Prepare queues its marble and studio textures
// (demo/preparation.hpp); Start finishes them.
void PrepareGlenz();
void StartGlenz();
void DrawGlenz(const demo::PartTime &time);
void StopGlenz();

// TUNNELI: the dot tunnel (tunnel.cpp). Prepare queues its path and its glows' target (demo/preparation.hpp); Start
// finishes them.
void PrepareTunnel();
void StartTunnel();
void DrawTunnel(const demo::PartTime &time);
void StopTunnel();

// MINVBALL: the vector balls (vector_balls.cpp).
// MINVBALL's textures take over a second to draw, too long for the frame its swing in from PLZPART starts on: PLZPART
// prepares them at its start (demo/preparation.hpp), and they are drawn with once when made (StartVectorBalls finishes
// the preparation; StopVectorBalls frees them).
void PrepareVectorBalls();
void StartVectorBalls();
void DrawVectorBalls(const demo::PartTime &time);
void StopVectorBalls();

// TECHNO: the moiré rings, the falling panels, the light bars and the troll (techno.cpp). Prepare queues its rings'
// textures and the troll's scene (demo/preparation.hpp); Start finishes them.
void PrepareTechno();
void StartTechno();
void DrawTechno(const demo::PartTime &time);
void StopTechno();

// PANICEND: the picture tube switched off (panic_end.cpp).
void StartPanicEnd();
void DrawPanicEnd(const demo::PartTime &time);
void StopPanicEnd();

// PLZPART: the plasma and the plasma cube (plasma.cpp). Prepare queues its nebula sky for the preparation's worker
// (demo/preparation.hpp).
void PreparePlasma();
void StartPlasma();
void DrawPlasmaPart(const demo::PartTime &time);
void StopPlasma();

// 3DSINFLD: the flight over the sine field (sine_field.cpp). Its sky, planet and ripples take a couple of seconds to
// work out: Prepare queues them for the preparation's worker (demo/preparation.hpp; RAYSCRL calls it too); Start makes
// them textures.
void PrepareSineField();
void StartSineField();
void DrawSineField(const demo::PartTime &time);
void StopSineField();

// JPLOGO: the jelly picture (jelly_picture.cpp). Preload queues its art's reading and compressing for the preparation's
// worker (demo/preparation.hpp); Start makes it textures.
void PreloadJellyPicture();
void StartJellyPicture();
void DrawJellyPicture(const demo::PartTime &time);
void StopJellyPicture();
// What Start does, queued as steps between frames (demo/preparation.hpp) by 3DSINFLD, so its last moments can
// dissolve into JPLOGO's storm (DrawJellyAhead draws JPLOGO's frame at seconds before its start, the picture still
// above the screen; false, nothing drawn, until the steps have run).
void QueueJellyStart();
[[nodiscard]] bool DrawJellyAhead(double seconds);

// RAYSCRL: the sword over the water (rayscrl.cpp). Prepare queues its sky, water and sword textures and ENDLOGO's
// picture (demo/preparation.hpp); Start finishes them.
void PrepareRayScroller();
void StartRayScroller();
void DrawRayScroller(const demo::PartTime &time);
void StopRayScroller();

// ENDLOGO: Future Crew's rings (endlogo.cpp). Prepare queues its studio reflection (demo/preparation.hpp).
void PrepareEndLogo();
void StartEndLogo();
void DrawEndLogo(const demo::PartTime &time);
void StopEndLogo();

// CRED: the credits (cred.cpp). Prepare queues its pictures (demo/preparation.hpp); Start finishes them.
void PrepareCredits();
void StartCredits();
void DrawCredits(const demo::PartTime &time);
void StopCredits();

// ENDSCRL: the closing text scroller (endscrl.cpp). Prepare queues its nebula (demo/preparation.hpp); Start finishes it.
void PrepareEndScroller();
void StartEndScroller();
void DrawEndScroller(const demo::PartTime &time);
void StopEndScroller();
// ENDSCRL's sky (nebula and stars), kept for the start and end cards and ALKU's opening: made once by PrepareEndSky,
// drawn over the cleared screen by DrawEndSky, going on from where ENDSCRL left it secondsSinceCard ago.
void PrepareEndSky();
void DrawEndSky(double secondsSinceCard, float brightness);

// The start card leaves the sky on the screen secondsSinceCard after it came up: the sky's clock moves on to there, so
// the next DrawEndSky (ALKU's, from 0) goes on from that moment. EndSkyOnScreen says whether a card left it there.
void LeaveEndSkyOnScreen(double secondsSinceCard);
[[nodiscard]] bool EndSkyOnScreen();

// U2A: the ships over the horizon (ship_flight.cpp). Prepare queues its hulls' plating (demo/preparation.hpp); Start
// finishes it.
void PrepareShipFlight();
void StartShipFlight();
void DrawShipFlight(const demo::PartTime &time);
void StopShipFlight();

// PAM: the explosion (explosion.cpp).
void StartExplosion();
void DrawExplosion(const demo::PartTime &time);
void StopExplosion();

// U2E: the flight through the city (city_flight.cpp), starting on the white JPLOGO ends in. Prepare queues its surfaces'
// painting (demo/preparation.hpp).
void PrepareCityFlight();
void StartCityFlight();
void DrawCityFlight(const demo::PartTime &time);
void StopCityFlight();

}  // namespace parts
