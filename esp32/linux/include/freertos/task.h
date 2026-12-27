#pragma once
#include "FreeRTOS.h"
typedef struct tskTaskControlBlock* TaskHandle_t;
typedef void (*TaskFunction_t)(void*);
BaseType_t xTaskCreate(TaskFunction_t fn, const char* name, uint32_t stackDepth, void* param,
                       UBaseType_t prio, TaskHandle_t* created);
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char* name, uint32_t stackDepth, void* param,
                                   UBaseType_t prio, TaskHandle_t* created, BaseType_t core);
typedef uint8_t StackType_t;            // ESP-IDF: stack depths are in bytes
typedef struct xSTATIC_TCB { void* dummy[90]; } StaticTask_t;
TaskHandle_t xTaskCreateStatic(TaskFunction_t fn, const char* const name, const uint32_t stackDepth,
                               void* const param, UBaseType_t prio, StackType_t* const stackBuffer,
                               StaticTask_t* const taskBuffer);
TaskHandle_t xTaskGetHandle(const char* name);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t task);
void vTaskDelete(TaskHandle_t);
void vTaskSuspend(TaskHandle_t);
// ESP-IDF's idf_additions.h (via FreeRTOS.h): a task whose stack and TCB come from the given heap caps
BaseType_t xTaskCreateWithCaps(TaskFunction_t fn, const char* name, uint32_t stackDepth, void* param,
                               UBaseType_t prio, TaskHandle_t* created, uint32_t caps);
void vTaskDeleteWithCaps(TaskHandle_t task);
BaseType_t xTaskNotifyGive(TaskHandle_t);
uint32_t ulTaskNotifyTake(BaseType_t clearOnExit, TickType_t wait);
void vTaskDelay(TickType_t);
char* pcTaskGetName(TaskHandle_t task);
typedef enum { eRunning = 0, eReady, eBlocked, eSuspended, eDeleted, eInvalid } eTaskState;
eTaskState eTaskGetState(TaskHandle_t task);
