#pragma once
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "register_bus.hpp"

class BoardI2cGuard {
  public:
    // Internal-flash erase/write shares this lock. A valid sector operation
    // can exceed 50ms; contention must not be reported as an I2C bus fault.
    explicit BoardI2cGuard(unsigned timeoutMs = 1000)
        : lock_(sharedLock()),
          held_(lock_ && xSemaphoreTake(lock_, pdMS_TO_TICKS(timeoutMs)) == pdTRUE) {}
    ~BoardI2cGuard() {
        if (held_)
            xSemaphoreGive(lock_);
    }
    explicit operator bool() const {
        return held_;
    }
    BoardI2cGuard(const BoardI2cGuard &) = delete;
    BoardI2cGuard &operator=(const BoardI2cGuard &) = delete;

  private:
    // Setup performs the first transaction, before starting the input worker.
    static SemaphoreHandle_t sharedLock() {
        static auto lock = xSemaphoreCreateMutex();
        return lock;
    }
    SemaphoreHandle_t lock_;
    bool held_;
};
using Tca8418WireBus = dentaku::i2c::RegisterBus<TwoWire, BoardI2cGuard>;
