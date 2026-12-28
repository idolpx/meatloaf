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

#ifndef TEST_N_HTTP_FAKE_TASKS_H
#define TEST_N_HTTP_FAKE_TASKS_H

// FreeRTOS tasks and task notifications on a virtual clock. Each task is a
// thread, but only one runs at a time, and it runs until it waits. When all of
// them wait, the clock jumps to the first time-out. So a test with a pause of
// 40 s takes no time and always runs in the same order.

#include <freertos/FreeRTOS.h>
#include <cstdint>

// instead of the stub in test_archive_extract/host, which starts no tasks
#define ML_STUB_TASK_H

struct FakeTask;
typedef FakeTask *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);

BaseType_t xTaskCreate(TaskFunction_t f, const char *name, uint32_t stack, void *param, uint32_t priority, TaskHandle_t *handle);
void vTaskDelete(TaskHandle_t task);
void vTaskDelay(TickType_t ticks);
TaskHandle_t xTaskGetCurrentTaskHandle();
BaseType_t xTaskNotifyGive(TaskHandle_t task);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
inline uint32_t uxTaskGetStackHighWaterMark(TaskHandle_t) { return 0; }

namespace tasks
{
uint32_t now();        // ms
int running();         // tasks that were created and have not ended
extern bool no_memory; // xTaskCreate() fails
void reset();
}

#endif
