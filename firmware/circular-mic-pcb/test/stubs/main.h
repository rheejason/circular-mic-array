/*
 * main.h stand-in for building App code on a PC: the cycle counter, the memory barrier, and the few HAL
 * pieces led_ring.c uses (the tick is set by the test program).
 */
#ifndef MAIN_STUB_H
#define MAIN_STUB_H

#include <stdint.h>

typedef struct { uint32_t CYCCNT; } DWT_Type;
static DWT_Type dwt_stub;
#define DWT     (&dwt_stub)
#define __DMB() ((void)0)

typedef enum { HAL_OK = 0, HAL_ERROR = 1 } HAL_StatusTypeDef;
typedef struct { int unused; } I2C_HandleTypeDef;
extern uint32_t stub_tick_ms;
static inline uint32_t HAL_GetTick(void) { return stub_tick_ms; }
static inline void HAL_Delay(uint32_t ms) { stub_tick_ms += ms; }

#endif /* MAIN_STUB_H */
