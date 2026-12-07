// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The camera's half turn between PLZPART and MINVBALL (turn_between_parts.hpp).

#include "scene/turn_between_parts.hpp"

#include <algorithm>
#include <numbers>

namespace scene {

float TurnBetweenParts(double seconds)
{
    // A quintic ease: no jolt at either end, fastest at the boundary between the parts.
    float share = std::clamp(static_cast<float>(seconds / TURN_SECONDS), 0.0f, 1.0f);
    float eased = share * share * share * (share * (6.0f * share - 15.0f) + 10.0f);
    return std::numbers::pi_v<float> * eased;
}

}  // namespace scene
