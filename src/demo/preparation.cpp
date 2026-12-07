// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The preparation steps (preparation.hpp): one queue, a worker thread for its background steps, and the main thread's
// frames for its between-frames steps. The main thread does not give the processor away while it waits for the GPU and
// the vertical blank (on the 1.6, a thread at idle priority got no time in 30 s of RAYSCRL), so PresentFrame sleeps
// instead, until shortly before the blank the frame will be shown at, and the worker runs in that time.

#include "demo/preparation.hpp"

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <xodk.hpp>

namespace demo::preparation {

namespace {

// --- The queue

enum class Where : uint8_t {
    BACKGROUND,
    BETWEEN_FRAMES,
};

struct Step {
    Where where;
    std::function<void()> work;
};

std::mutex queueLock;
std::condition_variable queueChanged;
std::deque<Step> queue;    // the steps not finished yet, in order; the first may be running
Ticket queuedCount = 0;    // steps ever queued: the last one's ticket
Ticket finishedCount = 0;  // steps ever finished: every ticket up to it has run
std::thread worker;

// The worker: runs the first step while it is a background one, and waits otherwise. It runs at the lowest priority,
// so the main thread's frames always come first.
void RunWorker()
{
    static_cast<void>(xodk::runtime::threads::SetCurrentThreadPriority(xodk::runtime::threads::Priority::LOWEST));
    for (;;) {
        std::function<void()> work;
        {
            std::unique_lock lock(queueLock);
            queueChanged.wait(lock, [] {
                return !queue.empty() && queue.front().where == Where::BACKGROUND;
            });
            work = std::move(queue.front().work);
        }
        work();
        {
            std::lock_guard lock(queueLock);
            queue.pop_front();
            finishedCount++;
        }
        queueChanged.notify_all();
    }
}

Ticket Queue(Where where, std::function<void()> work)
{
    Ticket ticket = 0;
    {
        std::lock_guard lock(queueLock);
        queue.push_back(Step{where, std::move(work)});
        ticket = ++queuedCount;
        if (where == Where::BACKGROUND && !worker.joinable())
            worker = std::thread(RunWorker);
    }
    queueChanged.notify_all();
    return ticket;
}

// --- Between frames

// OpenGL state a step may change and the part drawing the frames may count on: the texture unit, unit 0's textures,
// and the buffer and framebuffer bindings.
struct BoundState {
    GLint unit = GL_TEXTURE0;
    GLint texture2D = 0;
    GLint textureCube = 0;
    GLint arrayBuffer = 0;
    GLint elementBuffer = 0;
    GLint framebuffer = 0;
    GLint unpackAlignment = 4;
};

BoundState ReadBoundState()
{
    BoundState state;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &state.unit);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &state.texture2D);
    glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &state.textureCube);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &state.arrayBuffer);
    glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &state.elementBuffer);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING_EXT, &state.framebuffer);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &state.unpackAlignment);
    return state;
}

void RestoreBoundState(const BoundState &state)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(state.texture2D));
    glBindTexture(GL_TEXTURE_CUBE_MAP, static_cast<GLuint>(state.textureCube));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(state.arrayBuffer));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLuint>(state.elementBuffer));
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, static_cast<GLuint>(state.framebuffer));
    glPixelStorei(GL_UNPACK_ALIGNMENT, state.unpackAlignment);
    glActiveTexture(static_cast<GLenum>(state.unit));
}

// Runs the first step if it is a between-frames one; false when it is not (or there is none).
bool RunBetweenFramesStep()
{
    std::function<void()> work;
    {
        std::lock_guard lock(queueLock);
        if (queue.empty() || queue.front().where != Where::BETWEEN_FRAMES)
            return false;
        work = std::move(queue.front().work);
    }
    BoundState state = ReadBoundState();
    work();
    RestoreBoundState(state);
    {
        std::lock_guard lock(queueLock);
        queue.pop_front();
        finishedCount++;
    }
    queueChanged.notify_all();
    return true;
}

bool IsWorkerBusy()
{
    std::lock_guard lock(queueLock);
    return !queue.empty() && queue.front().where == Where::BACKGROUND;
}

// --- The worker's time

// The screen's refresh (720p at 60 Hz), and how long before a blank the main thread wakes to swap in time for it.
constexpr Uint64 REFRESH_NS = 16'683'000;
constexpr Uint64 WAKE_BEFORE_BLANK_NS = 3'000'000;
// The least the worker gets each frame while it has work, so it gets on even while a part's frames take all the time.
constexpr Uint64 LEAST_SLEEP_NS = 1'000'000;

Uint64 lastShown = 0;  // when the last swap returned, as SDL_GetTicksNS counts: the blank it was shown at

// Sleeps until shortly before the next blank the frame can be shown at, the worker running meanwhile.
void LendTimeToWorker()
{
    Uint64 now = SDL_GetTicksNS();
    if (lastShown == 0 || now < lastShown)
        return;
    Uint64 elapsed = now - lastShown;
    Uint64 wake = (elapsed / REFRESH_NS + 1) * REFRESH_NS - WAKE_BEFORE_BLANK_NS;
    Uint64 sleep = wake > elapsed ? wake - elapsed : 0;
    SDL_DelayNS(std::max(sleep, LEAST_SLEEP_NS));
}

}  // namespace

Ticket RunInBackground(std::function<void()> work)
{
    return Queue(Where::BACKGROUND, std::move(work));
}

Ticket RunBetweenFrames(std::function<void()> work)
{
    return Queue(Where::BETWEEN_FRAMES, std::move(work));
}

bool IsFinished(Ticket ticket)
{
    std::lock_guard lock(queueLock);
    return finishedCount >= ticket;
}

void Finish(Ticket ticket)
{
    for (;;) {
        {
            std::lock_guard lock(queueLock);
            if (finishedCount >= ticket)
                return;
        }
        if (!RunBetweenFramesStep())
            SDL_DelayNS(1'000'000);
    }
}

void PresentFrame(SDL_Window *window)
{
    static_cast<void>(RunBetweenFramesStep());
    if (IsWorkerBusy())
        LendTimeToWorker();
    SDL_GL_SwapWindow(window);
    lastShown = SDL_GetTicksNS();
}

}  // namespace demo::preparation
