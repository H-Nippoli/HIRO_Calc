#include "dentaku_pins.hpp"
#include "driver/rtc_io.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "key_protocol.h"
#include "ulp_keys.h"
#include "ulp_lp_core.h"
extern const uint8_t keysStart[] asm("_binary_ulp_keys_bin_start");
extern const uint8_t keysEnd[] asm("_binary_ulp_keys_bin_end");
static volatile DentakuKeyMailbox &mailbox() {
    return *reinterpret_cast<volatile DentakuKeyMailbox *>(&ulp_key_mailbox);
}
bool dentakuLpKeysBegin() {
    if (!board::configured())
        return false;
    for (int pin : board::keyPins) {
        if (pin < 0)
            continue;
        if (!rtc_gpio_is_valid_gpio(static_cast<gpio_num_t>(pin)))
            return false;
    }
    if (ulp_lp_core_load_binary(keysStart, keysEnd - keysStart) != ESP_OK)
        return false;
    for (int pin : board::keyPins) {
        if (pin < 0)
            continue;
        auto gpio = static_cast<gpio_num_t>(pin);
        if (rtc_gpio_init(gpio) != ESP_OK ||
            rtc_gpio_set_direction(gpio, RTC_GPIO_MODE_INPUT_ONLY) != ESP_OK ||
            rtc_gpio_pullup_en(gpio) != ESP_OK || rtc_gpio_pulldown_dis(gpio) != ESP_OK)
            return false;
    }
    for (std::size_t i = 0; i < board::keyPins.size(); ++i)
        mailbox().gpio[i] = board::keyPins[i];
    ulp_lp_core_cfg_t config{};
    config.wakeup_source = ULP_LP_CORE_WAKEUP_SOURCE_HP_CPU;
    if (ulp_lp_core_run(&config) != ESP_OK)
        return false;
    int64_t deadline = esp_timer_get_time() + 100000;
    while (esp_timer_get_time() < deadline) {
        if (__atomic_load_n(&mailbox().ready, __ATOMIC_ACQUIRE) == DENTAKU_KEY_READY)
            return true;
        vTaskDelay(1);
    }
    ulp_lp_core_stop();
    return false;
}
unsigned dentakuLpKeysPop() {
    uint32_t event = 0;
    dentaku_key_pop(&mailbox(), &event);
    return event;
}
unsigned dentakuLpKeysDropped() {
    return mailbox().dropped;
}
unsigned dentakuLpKeysHeartbeat() {
    return mailbox().heartbeat;
}
