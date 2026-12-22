#ifndef Pins_Arduino_h
#define Pins_Arduino_h
#include <stdint.h>

// Dentaku ESP32-S3 board. SDMMC uses the external 3.3 V supply.
static const uint8_t TX = 43, RX = 44;
static const uint8_t SDA = 4, SCL = 5;
static const uint8_t SS = 38, MOSI = 16, MISO = 41, SCK = 47;
static const uint8_t A0 = 1, A1 = 2, A2 = 3, A3 = 4, A4 = 5, A5 = 6, A6 = 7, A7 = 8, A8 = 9,
                     A9 = 10, A10 = 11, A11 = 12, A12 = 13, A13 = 14;
static const uint8_t T0 = 1, T1 = 2, T2 = 3, T3 = 4, T4 = 5, T5 = 6, T6 = 7, T7 = 8, T8 = 9,
                     T9 = 10, T10 = 11, T11 = 12, T12 = 13, T13 = 14;

#define BOARD_HAS_SDMMC
static const uint8_t SDMMC_CLK = 12, SDMMC_CMD = 13, SDMMC_D0 = 11, SDMMC_D1 = 10, SDMMC_D2 = 21,
                     SDMMC_D3 = 14;
#endif
