/*
 * tlc59116.h stand-in for building led_ring.c on a PC: the test program keeps the last brightness written.
 */
#ifndef TLC59116_STUB_H
#define TLC59116_STUB_H

#include "main.h"

#define TLC59116_NUM_LEDS 16U

HAL_StatusTypeDef tlc59116_init(I2C_HandleTypeDef *hi2c);
HAL_StatusTypeDef tlc59116_set_many(I2C_HandleTypeDef *hi2c, const uint8_t brightness[TLC59116_NUM_LEDS]);

#endif /* TLC59116_STUB_H */
