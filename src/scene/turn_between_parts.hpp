// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The camera's half turn from PLZPART's cube to MINVBALL's balls (turn_between_parts.cpp): the balls were behind the
// viewer all along, and the camera swings round 180 degrees to them in one smooth move across the two parts' boundary,
// PLZPART drawing its first half (the cube sliding away to the left) and MINVBALL its second (the balls' floor sliding
// in from the right).

#pragma once

namespace scene {

// How long the whole swing takes, half of it at the end of PLZPART and half at the start of MINVBALL.
inline constexpr double TURN_SECONDS = 3.0;

// How far the camera has turned to its right (radians, 0 to pi), seconds into the swing: starting and ending at rest.
[[nodiscard]] float TurnBetweenParts(double seconds);

}  // namespace scene
