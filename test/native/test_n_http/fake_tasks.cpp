// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

#include "fake_tasks.h"

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

#include <unity.h>

struct FakeTask
{
    std::thread thread;
    uint32_t notifications = 0;
    uint64_t deadline = 0; // when a wait ends, NEVER for no time-out
    bool wakes = true;     // a notification ends the wait
    bool deleted = false;
    bool ended = false;
};

static const uint64_t NEVER = UINT64_MAX;

namespace
{
struct Deleted {}; // unwinds the stack of a deleted task

std::mutex mutex;
std::condition_variable turn;
uint64_t clock_ms;
FakeTask test_task; // the thread of the test: the bus task
std::vector<FakeTask *> all{&test_task};
FakeTask *current = &test_task;
thread_local FakeTask *self = &test_task;

bool ready(FakeTask *t) { return t->deleted || (t->wakes && t->notifications) || t->deadline <= clock_ms; }

// Let the next task run. Returns when it is the caller's turn again.
void pass_on(std::unique_lock<std::mutex> &lock)
{
    for (;;)
    {
        FakeTask *next = nullptr;
        for (FakeTask *t : all)
            if (!t->ended && t != self && ready(t))
                next = t;
        if (!next && !self->ended && ready(self))
            next = self;
        if (next)
        {
            current = next;
            break;
        }
        uint64_t first = NEVER;
        for (FakeTask *t : all)
            if (!t->ended && t->deadline < first)
                first = t->deadline;
        if (first == NEVER)
        {
            fprintf(stderr, "\nFAIL: every task waits forever\n");
            abort();
        }
        clock_ms = first;
    }
    turn.notify_all();
    if (self->ended)
        return;
    turn.wait(lock, [] { return current == self; });
    if (self->deleted)
        throw Deleted();
}

void wait(std::unique_lock<std::mutex> &lock, TickType_t ticks, bool wakes)
{
    self->wakes = wakes;
    self->deadline = ticks == portMAX_DELAY ? NEVER : clock_ms + ticks;
    pass_on(lock);
}
}

namespace tasks
{
bool no_memory;

uint32_t now() { return clock_ms; }

int running()
{
    int n = 0;
    for (FakeTask *t : all)
        n += t != &test_task && !t->ended;
    return n;
}

void reset()
{
    while (all.size() > 1)
    {
        FakeTask *t = all.back();
        if (!t->ended)
            vTaskDelete(t);
        t->thread.join();
        delete t;
        all.pop_back();
    }
    test_task.notifications = 0;
    clock_ms = 0;
    no_memory = false;
}
}

BaseType_t xTaskCreate(TaskFunction_t f, const char *, uint32_t, void *param, uint32_t, TaskHandle_t *handle)
{
    if (tasks::no_memory)
        return pdFALSE;
    std::unique_lock<std::mutex> lock(mutex);
    FakeTask *t = new FakeTask();
    all.push_back(t);
    *handle = t;
    t->thread = std::thread([=] {
        self = t;
        {
            std::unique_lock<std::mutex> lock(mutex);
            turn.wait(lock, [] { return current == self; });
        }
        try
        {
            if (!t->deleted)
                f(param);
        }
        catch (Deleted &) {}
        std::unique_lock<std::mutex> lock(mutex);
        t->ended = true;
        pass_on(lock);
    });
    return pdPASS;
}

void vTaskDelete(TaskHandle_t task)
{
    if (!task || task == self)
        throw Deleted();
    std::unique_lock<std::mutex> lock(mutex);
    if (task->ended)
        return;
    task->deleted = true;
    while (!task->ended)
        wait(lock, 0, false);
}

void vTaskDelay(TickType_t ticks)
{
    std::unique_lock<std::mutex> lock(mutex);
    wait(lock, ticks, false);
}

TaskHandle_t xTaskGetCurrentTaskHandle() { return self; }

BaseType_t xTaskNotifyGive(TaskHandle_t task)
{
    // The real one asserts, or writes to memory that is free
    if (!task || task->ended)
    {
        fprintf(stderr, "\nFAIL: notified a task that is gone\n");
        abort();
    }
    std::unique_lock<std::mutex> lock(mutex);
    task->notifications++;
    return pdPASS;
}

uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks)
{
    std::unique_lock<std::mutex> lock(mutex);
    if (!self->notifications && ticks)
        wait(lock, ticks, true);
    uint32_t n = self->notifications;
    self->notifications = clear || !n ? 0 : n - 1;
    return n;
}
