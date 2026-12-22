#pragma once
#include <cstddef>
#include <cstdint>

// ===== CHANGE THE BOARD HERE (project-root configuration) =====
#define DENTAKU_ESP32_S3_N16R8 1
#define DENTAKU_ESP32_P4_NRW32X 2
#ifndef DENTAKU_BOARD
#define DENTAKU_BOARD DENTAKU_ESP32_S3_N16R8
#endif

// PCB remains the source default. Select --wiring prototype for the S3 demo LCD.
#define DENTAKU_WIRING_PCB 1
#define DENTAKU_WIRING_PROTOTYPE 2
#ifndef DENTAKU_WIRING
#define DENTAKU_WIRING DENTAKU_WIRING_PCB
#endif
#if DENTAKU_WIRING != DENTAKU_WIRING_PCB && DENTAKU_WIRING != DENTAKU_WIRING_PROTOTYPE
#error "Unknown DENTAKU_WIRING"
#endif
// Experimental DevKitS label 27 + S3 module: GPIO8 is the user-approved test
// candidate. Contact continuity is not yet measured. Never configure GPIO27.
// Use -1 for fixed-supply LED wiring. PCB wiring uses its own GPIO40 / GPIO16.
#ifndef DENTAKU_PROTOTYPE_BACKLIGHT_GPIO
#define DENTAKU_PROTOTYPE_BACKLIGHT_GPIO 8
#endif
#if DENTAKU_PROTOTYPE_BACKLIGHT_GPIO != -1 &&                                                      \
    (DENTAKU_PROTOTYPE_BACKLIGHT_GPIO < 0 || DENTAKU_PROTOTYPE_BACKLIGHT_GPIO > 48 ||              \
     (DENTAKU_PROTOTYPE_BACKLIGHT_GPIO >= 22 && DENTAKU_PROTOTYPE_BACKLIGHT_GPIO <= 37) ||         \
     DENTAKU_PROTOTYPE_BACKLIGHT_GPIO == 19 || DENTAKU_PROTOTYPE_BACKLIGHT_GPIO == 20 ||           \
     DENTAKU_PROTOTYPE_BACKLIGHT_GPIO == 0 || DENTAKU_PROTOTYPE_BACKLIGHT_GPIO == 3 ||             \
     DENTAKU_PROTOTYPE_BACKLIGHT_GPIO == 45 || DENTAKU_PROTOTYPE_BACKLIGHT_GPIO == 46)
#error "Prototype backlight must use an available S3 output, not memory/USB/strap pins"
#endif

// Both modules use SPI. Changing this requires a matching physical LCD.
#define DENTAKU_LCD_MSP2807 1
#define DENTAKU_LCD_MSP3520 2
#ifndef DENTAKU_LCD
#define DENTAKU_LCD DENTAKU_LCD_MSP2807
#endif
#ifndef DENTAKU_PERFORMANCE_LOGS
#define DENTAKU_PERFORMANCE_LOGS 0
#endif
// Production default. Enable only in a deliberately selected development build.
#ifndef DENTAKU_USB_DEV_REBOOT
#define DENTAKU_USB_DEV_REBOOT 0
#endif
#ifndef DENTAKU_EXFAT
#define DENTAKU_EXFAT 0
#endif
#if DENTAKU_USB_DEV_REBOOT != 0 && DENTAKU_USB_DEV_REBOOT != 1
#error "USB development reboot must be 0 or 1"
#endif

// TCA8418 scans/debounces the matrix. The old direct-GPIO LP scanner is retired.
#ifndef DENTAKU_P4_LP_KEYS
#define DENTAKU_P4_LP_KEYS 0
#endif
#if DENTAKU_P4_LP_KEYS
#error "Direct-GPIO LP scanning does not support TCA8418; keep DENTAKU_P4_LP_KEYS=0"
#endif
#ifndef DENTAKU_WITH_GIAC
#define DENTAKU_WITH_GIAC 1
#endif

#if DENTAKU_BOARD != DENTAKU_ESP32_S3_N16R8 && DENTAKU_BOARD != DENTAKU_ESP32_P4_NRW32X
#error "Unknown DENTAKU_BOARD in dentaku_config.hpp"
#endif
#if DENTAKU_LCD != DENTAKU_LCD_MSP2807 && DENTAKU_LCD != DENTAKU_LCD_MSP3520
#error "Unknown DENTAKU_LCD in dentaku_config.hpp"
#endif
#if defined(ARDUINO_ARCH_ESP32)
#include "sdkconfig.h"
#if DENTAKU_BOARD == DENTAKU_ESP32_S3_N16R8 && !defined(CONFIG_IDF_TARGET_ESP32S3)
#error "Selected hardware must match the S3 board flag"
#endif
#if DENTAKU_BOARD == DENTAKU_ESP32_P4_NRW32X && !defined(CONFIG_IDF_TARGET_ESP32P4)
#error "Selected hardware must match the P4 board flag"
#endif
#endif

// 0: Lagrange prime, 1: Leibniz d/dx, 2: partial derivative.
#ifndef DENTAKU_DERIVATIVE_NOTATION
#define DENTAKU_DERIVATIVE_NOTATION 1
#endif
#if DENTAKU_DERIVATIVE_NOTATION < 0 || DENTAKU_DERIVATIVE_NOTATION > 2
#error "Derivative notation must be 0, 1 or 2"
#endif

namespace dentaku::config {
inline constexpr int casCore = 0;
inline constexpr int uiCore = 1;
inline constexpr int inputCore = 0;
inline constexpr unsigned inputPriority = 2;
inline constexpr unsigned inputPollMs = 2;
inline constexpr unsigned inputQueueEntries = 12;
inline constexpr unsigned inputKeyQueueEntries = 64;
inline constexpr unsigned serialRxBytes = 2048;
inline constexpr unsigned inputBatch = 4;
inline constexpr bool p4 = DENTAKU_BOARD == DENTAKU_ESP32_P4_NRW32X;
// S3 must leave a contiguous internal block for the separate 64 KiB CAS task.
// Keep stacks internal; PSRAM remains available for expressions and frame data.
inline constexpr unsigned uiStackBytes = (p4 ? 64u : 48u) * 1024;
inline constexpr unsigned casStackBytes = 64u * 1024;
// Normal C++ allocations should prefer PSRAM above this size; explicit
// internal/DMA allocations and task stacks continue to request their own caps.
// S3's small vectors/limbs also need external placement under the maximum
// workload; P4 can retain its measured 64-byte policy with more internal RAM.
inline constexpr std::size_t normalPsramThreshold = p4 ? 64 : 32;
// Keep P4's full reset/power settling minimum, overlapped with initialization.
inline constexpr unsigned lcdPowerSettleMs = 2000;
inline constexpr unsigned startupImageHoldMs = 300;
inline constexpr bool ili9488 = DENTAKU_LCD == DENTAKU_LCD_MSP3520;
inline constexpr const char *model = p4 ? "ESP32-P4NRW32 v1.3" : "ESP32-S3-WROOM-1-N16R8";
inline constexpr const char *shortModel = p4 ? "P4" : "S3";
inline constexpr int width = ili9488 ? 480 : 320;
inline constexpr int height = ili9488 ? 320 : 240;
// Existing NVS touch calibration uses landscape rotation 1 as its basis.
inline constexpr unsigned lcdRotation = p4 ? 3 : 1;
inline constexpr bool touchRotate180 = lcdRotation == 3;
inline constexpr std::size_t expressionInputLength = 384;
inline constexpr std::size_t expressionTokens = 384;
inline constexpr std::size_t graphFunctions = p4 ? 8 : 4;
inline constexpr std::size_t graphExpressionLength = 128;
inline constexpr std::size_t graphAnalysisEvaluations = p4 ? 65536 : 32768;
inline constexpr std::size_t graphTableRows = p4 ? 256 : 128;
inline constexpr std::size_t graphSequencePoints = p4 ? 512 : 256;
inline constexpr std::size_t surfaceFunctions = p4 ? 4 : 2;
inline constexpr unsigned surfaceGrid = p4 ? 25 : 17;
inline constexpr double graphPanFraction = 0.15;
inline constexpr std::size_t layoutEntries = p4 ? 128 : 24;
inline constexpr std::size_t layoutBytes = p4 ? 1024 * 1024 : 48 * 1024;
inline constexpr std::size_t resultEntries = p4 ? 64 : 8;
inline constexpr std::size_t resultBytes = p4 ? 512 * 1024 : 16 * 1024;
// Lazy result storage, scaled to each model's PSRAM. Keep internal reserves
// for drivers and transient objects even when a cache's byte budget remains.
inline constexpr std::size_t cacheInternalReserve = (p4 ? 64 : 16) * 1024;
inline constexpr std::size_t cacheInternalBlockReserve = (p4 ? 32 : 8) * 1024;
inline constexpr std::size_t casCacheEntries = p4 ? 128 : 32;
inline constexpr std::size_t casCacheBytes = p4 ? 2 * 1024 * 1024 : 512 * 1024;
inline constexpr std::size_t historyEntries = p4 ? 128 : 20;
inline constexpr std::size_t historyBytes = p4 ? 512 * 1024 : 24 * 1024;
// Internal transfer scratch buffers; full frame and graph cache live in PSRAM.
inline constexpr int transferRows = p4 ? 16 : 8;
inline constexpr unsigned cursorPeriodMs = p4 ? 500 : 650;
inline constexpr std::size_t requiredPsram = (p4 ? 32u : 8u) * 1024 * 1024;
inline constexpr std::uint32_t lcdClockHz = 40000000;
// SPI panel bandwidth is the same on either CPU. Do not promise faster full-screen FPS on P4.
} // namespace dentaku::config
