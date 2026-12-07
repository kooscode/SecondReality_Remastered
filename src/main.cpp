// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// Second Reality Remastered: Future Crew's 1993 demo, reimagined for the original Xbox in OpenGL at 1280 x 720, on the
// 1993 script. A start card waits for A, as the 1993 menu waited for Enter; then the soundtrack starts and every part
// runs at the second the 1993 one did (demo/timeline.cpp), each drawn by its remaster (parts/). BACK ends the demo; at
// its end the music fades and the end card waits for a button, then the console's dashboard comes back.

#include <GL/gl.h>
#include <SDL3/SDL.h>
#include <cstddef>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <malloc.h>
#include <vector>
#include <xodk.hpp>

#include "audio/soundtrack.hpp"
#include "demo/preparation.hpp"
#include "demo/timeline.hpp"
#include "render/frame_statistics.hpp"
#include "parts/parts.hpp"
#include "render/text.hpp"

namespace {

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;

SDL_Window *window = nullptr;

// --- Input

enum class Press : uint8_t {
    NONE,
    START,  // A or START
    LEAVE,  // BACK or B
};

// Reads the pads: what was pressed since the last call, the newest press winning.
Press ReadPads()
{
    Press press = Press::NONE;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_GAMEPAD_ADDED)
            SDL_OpenGamepad(event.gdevice.which);
        if (event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN)
            continue;
        Uint8 button = event.gbutton.button;
        if (button == SDL_GAMEPAD_BUTTON_SOUTH || button == SDL_GAMEPAD_BUTTON_START)
            press = Press::START;
        if (button == SDL_GAMEPAD_BUTTON_BACK || button == SDL_GAMEPAD_BUTTON_EAST)
            press = Press::LEAVE;
    }
    return press;
}

// --- Cards

// A controller button as on the pad: a coloured disc with its letter, centred on x, y.
void DrawButton(float x, float y, char letter, float red, float green, float blue, float alpha)
{
    constexpr float RADIUS = 22.0f;
    constexpr int SEGMENTS = 40;
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(red, green, blue, alpha);
    glVertex2f(x, y - RADIUS * 0.25f);
    glColor4f(red * 0.55f, green * 0.55f, blue * 0.55f, alpha);
    for (int segment = 0; segment <= SEGMENTS; segment++) {
        float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(segment) / SEGMENTS;
        glVertex2f(x + RADIUS * std::cos(angle), y + RADIUS * std::sin(angle));
    }
    glEnd();
    glDisable(GL_BLEND);
    const char text[2] = {letter, 0};
    constexpr float SCALE = 2.0f;
    render::DrawText(x - render::MeasureText(text, SCALE) / 2.0f + 1.0f, y - 8.0f * SCALE + 1.0f, SCALE, text, 1.0f, 1.0f, 1.0f, alpha);
}

// The card's choices: A in green, B in red, each with its word, centred together at y.
void DrawChoices(float y, const char *aWord, const char *bWord, float alpha)
{
    constexpr float SCALE = 2.0f;
    constexpr float BUTTON_GAP = 36.0f;  // from a button's centre to its word
    constexpr float CHOICE_GAP = 120.0f;
    float aWidth = BUTTON_GAP + render::MeasureText(aWord, SCALE);
    float bWidth = BUTTON_GAP + render::MeasureText(bWord, SCALE);
    float left = (SCREEN_WIDTH - (aWidth + CHOICE_GAP + bWidth)) / 2.0f + 22.0f;
    DrawButton(left, y, 'A', 0.25f, 0.75f, 0.2f, alpha);
    render::DrawText(left + BUTTON_GAP, y - 8.0f * SCALE, SCALE, aWord, 0.75f, 0.8f, 0.95f, alpha);
    float second = left + aWidth + CHOICE_GAP;
    DrawButton(second, y, 'B', 0.85f, 0.18f, 0.15f, alpha);
    render::DrawText(second + BUTTON_GAP, y - 8.0f * SCALE, SCALE, bWord, 0.75f, 0.8f, 0.95f, alpha);
}

// A full-screen card over ENDSCRL's sky (parts.hpp): a title, a line under it and the A and B choices, the words at
// alpha, the sky at skyBrightness, secondsOnCard into the card.
void DrawCard(const char *title, const char *subtitle, const char *aWord, const char *bWord, double secondsOnCard, float alpha,
              float skyBrightness)
{
    parts::DrawEndSky(secondsOnCard, skyBrightness);
    render::BeginScreenSpace();
    render::DrawText((SCREEN_WIDTH - render::MeasureText(title, 5.0f)) / 2.0f, 250.0f, 5.0f, title, 0.85f, 0.9f, 1.0f, alpha);
    render::DrawText((SCREEN_WIDTH - render::MeasureText(subtitle, 2.0f)) / 2.0f, 350.0f, 2.0f, subtitle, 0.55f, 0.6f, 0.8f, alpha);
    DrawChoices(570.0f, aWord, bWord, alpha);
    SDL_GL_SwapWindow(window);
}

// How long a card's words take to come up, and the sky with them on the start card.
constexpr double CARD_FADE_SECONDS = 1.0;

// A card until A (true: play) or B (false: leave). On the start card the sky fades in with the words; on the end card
// the sky is already there (ENDSCRL's last frame), the music fades out and the words come up over it.
bool WaitForChoice(const char *subtitle, const char *aWord, bool afterDemo)
{
    Uint64 start = SDL_GetTicks();
    for (;;) {
        double onCard = static_cast<double>(SDL_GetTicks() - start) / 1000.0;
        auto rise = static_cast<float>(std::min(onCard / CARD_FADE_SECONDS, 1.0));
        if (afterDemo)
            audio::SetVolume(static_cast<int>(64.0f * (1.0f - rise)));
        DrawCard("SECOND REALITY", subtitle, aWord, "exit", onCard, rise, afterDemo ? 1.0f : rise);
        Press press = ReadPads();
        if (press == Press::START) {
            // The start card's sky stays on the screen: ALKU's opening goes on drawing it from here.
            if (!afterDemo)
                parts::LeaveEndSkyOnScreen(onCard);
            return true;
        }
        if (press == Press::LEAVE)
            return false;
    }
}

// --- Replaying

// The launch data a replay hands the next start of this title: the demo plays at once, without the start card.
constexpr char REPLAY_MARK[] = "SR-REPLAY";

bool LaunchedToReplay()
{
    const uint8_t *data = nullptr;
    if (xodk::title::GetLaunchData(&data) != xodk::title::LaunchKind::BY_TITLE || data == nullptr)
        return false;
    return std::memcmp(data, REPLAY_MARK, sizeof(REPLAY_MARK)) == 0;
}

// Starts this title again with the replay mark, so the demo plays from a fresh start (every part's memory back). Returns
// only when the title cannot be started again.
void Replay()
{
    char path[260];
    if (!xodk::title::GetImagePath(path, sizeof(path)))
        return;
    static uint8_t data[xodk::title::LAUNCH_DATA_BYTES];
    std::memcpy(data, REPLAY_MARK, sizeof(REPLAY_MARK));
    static_cast<void>(xodk::title::LaunchTitle(path, data));
}

// --- The demo

// For development (xodk_title.mk): the demo starts this many seconds into the script, with the music module in use
// there from its cue's order (not its exact row).
#ifdef SR_START_SECONDS
constexpr double START_SECONDS = SR_START_SECONDS;
#else
constexpr double START_SECONDS = 0.0;
#endif

// The music restarts are handed to the soundtrack this far ahead, so each lands on its sample.
constexpr double CUE_LEAD_SECONDS = 2.0;

// How long to wait for the GPU to finish the stopped part's last frame.
constexpr uint32_t GPU_FINISH_MILLISECONDS = 1000;

// Gives back what a stopped part freed: the GPU memory it drew with is freed only once the GPU is past its last frame
// (the GPU heap looks for that when it next allocates, but the C library's heap and the kernel do not), and the heap's
// segments left empty go back to the system, so the next part starts with all of it.
void ReleaseStoppedPart()
{
    static_cast<void>(xodk::graphics::gpu::WaitForFence(xodk::graphics::gpu::InsertFence(), GPU_FINISH_MILLISECONDS));
    malloc_trim(0);
}

// The part playing at seconds into the script; parts.size() after the last.
size_t FindPart(std::span<const demo::Part> parts, double seconds)
{
    size_t index = 0;
    while (index < parts.size() && seconds >= parts[index].endSeconds)
        index++;
    return index;
}

// Prepares the parts due by seconds into the script (demo/timeline.hpp) that are not prepared yet, in the order they
// fall due.
void PrepareParts(std::span<const demo::Part> parts, std::vector<bool> &prepared, size_t current, double seconds)
{
    for (;;) {
        size_t due = parts.size();
        double dueAt = 0.0;
        for (size_t index = current; index < parts.size(); index++) {
            double at = index <= current + 1 ? 0.0 : parts[index].startSeconds - parts[index].prepareAheadSeconds;
            if (!prepared[index] && at <= seconds && (due == parts.size() || at < dueAt)) {
                due = index;
                dueAt = at;
            }
        }
        if (due == parts.size())
            return;
        prepared[due] = true;
        parts[due].prepare();
    }
}

// The debug output's line for a part starting: the second it starts at and the memory free.
void PrintPartStart(const demo::Part &part, double seconds)
{
    xodk::debug::output::Print("part %s at %lu ms, %lu KB free\n", part.name, static_cast<unsigned long>(seconds * 1000.0),
                               static_cast<unsigned long>(xodk::runtime::memory::GetAvailableMemoryBytes() / 1024));
}

// Runs the parts on the soundtrack's clock until the last ends (true) or B or BACK is pressed (false; the card comes
// back either way). The first part starts before the
// music does, so its loading (the opening's pictures) shows as the start card held a moment longer, not as a pause in
// the opening.
bool RunDemo()
{
    std::span<const demo::Part> parts = demo::GetParts();
    std::span<const demo::MusicCue> cues = demo::GetMusicCues();
    size_t firstCue = 0;
    while (firstCue + 1 < cues.size() && cues[firstCue + 1].seconds <= START_SECONDS)
        firstCue++;
    size_t nextCue = firstCue;
    size_t current = FindPart(parts, START_SECONDS);
    if (current == parts.size())
        return true;
    std::vector<bool> prepared(parts.size(), false);
    PrepareParts(parts, prepared, current, START_SECONDS);
    PrintPartStart(parts[current], START_SECONDS);
    parts[current].start();
    audio::SetVolume(64);
    for (;;) {
        double seconds = audio::GetSoundtrackSeconds() + START_SECONDS;
        while (nextCue < cues.size() && (nextCue == firstCue || cues[nextCue].seconds <= seconds + CUE_LEAD_SECONDS)) {
            if (nextCue == firstCue)
                audio::PlayModule(cues[nextCue].module, cues[nextCue].order);
            else
                audio::ScheduleModule(cues[nextCue].module, cues[nextCue].order, cues[nextCue].seconds - START_SECONDS);
            nextCue++;
        }
        size_t index = FindPart(parts, seconds);
        if (index != current) {
            parts[current].stop();
            ReleaseStoppedPart();
            current = index;
            if (current == parts.size())
                return true;
            PrintPartStart(parts[current], seconds);
            parts[current].start();
        }
        PrepareParts(parts, prepared, current, seconds);
        const demo::Part &part = parts[current];
        double inPart = seconds - part.startSeconds;
        part.draw(demo::PartTime{part.name, inPart, part.endSeconds - part.startSeconds, inPart * demo::VGA_HZ});
        demo::preparation::PresentFrame(window);
        render::EndFrame(part.name);
        if (ReadPads() == Press::LEAVE) {
            part.stop();
            return false;
        }
    }
}

}  // namespace

int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        xodk::debug::output::Print("SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    // R5G6B5 colour, dithered by the GPU: half the bytes of every blended pass, which the console needs for 60 frames a second
    // with every effect on (XODK's sdk/PERFORMANCE.md section 2); the screen has no alpha.
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 5);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 6);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 5);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    window = SDL_CreateWindow("Second Reality Remastered", SCREEN_WIDTH, SCREEN_HEIGHT, SDL_WINDOW_OPENGL);
    SDL_GLContext context = window != nullptr ? SDL_GL_CreateContext(window) : nullptr;
    if (context == nullptr) {
        xodk::debug::output::Print("video: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_SetSwapInterval(1);
    if (!render::LoadFont())
        xodk::debug::output::Print("FONT8X16.BIN is missing: no text\n");
    bool sound = audio::OpenSoundtrack();
    if (!sound)
        xodk::debug::output::Print("no sound: the demo runs on the wall clock\n");
    // The card: A plays, B leaves for the dashboard. When the demo ends, or B is pressed during it, the card comes back
    // over the sky (the music fading), and A plays again: the title starts afresh, so every part's memory is back.
#ifdef SR_AUTOSTART
    bool play = true;
#else
    parts::PrepareEndSky();
    bool play = LaunchedToReplay() || WaitForChoice("remastered for the original Xbox", "play", false);
#endif
    if (play) {
        static_cast<void>(RunDemo());
        if (WaitForChoice("remastered for the original Xbox", "play", true))
            Replay();
        audio::SetVolume(0);
    }
    xodk::title::LaunchDashboard(xodk::title::DashboardPage::MAIN);
}
