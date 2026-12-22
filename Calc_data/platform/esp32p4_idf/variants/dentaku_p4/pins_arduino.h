#ifndef Pins_Arduino_h
#define Pins_Arduino_h
#include <stdint.h>

// Custom calculator, not the Espressif Function EV board.
static const uint8_t TX = 37, RX = 38;
static const uint8_t SDA = 41, SCL = 42;
static const uint8_t SS = 11, MOSI = 14, MISO = 18, SCK = 15;
static const uint8_t A0 = 16, A1 = 17, A2 = 18, A3 = 19, A4 = 20, A5 = 21, A6 = 22, A7 = 23,
                     A8 = 49, A9 = 50, A10 = 51, A11 = 52, A12 = 53, A13 = 54;
static const uint8_t T0 = 2, T1 = 3, T2 = 4, T3 = 5, T4 = 6, T5 = 7, T6 = 8, T7 = 9, T8 = 10,
                     T9 = 11, T10 = 12, T11 = 13, T12 = 14, T13 = 15;

// Current PCB: CLK49/CMD50/D0..3=48/47/53/52, 3.3V through GPIO Matrix.
#define BOARD_HAS_SDMMC
#define BOARD_SDMMC_SLOT 1
static const uint8_t SDMMC_CLK = 49, SDMMC_CMD = 50, SDMMC_D0 = 48, SDMMC_D1 = 47, SDMMC_D2 = 53,
                     SDMMC_D3 = 52;
// Card and IO bank use external SYS_VCC. No on-chip SD power channel,
// no automatic IO LDO. GPIO45 is SD_SEN input, never a power output.
#endif
