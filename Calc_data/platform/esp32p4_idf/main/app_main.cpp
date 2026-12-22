#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <Arduino.h>
#include <dentaku_config.hpp>
void dentakuSetup();
void dentakuLoop();
void uiTask(void *) {
    dentakuSetup();
    for (;;)
        dentakuLoop();
}
extern "C" void app_main() {
    initArduino();
    if (xTaskCreatePinnedToCore(uiTask, "dentaku-ui", dentaku::config::uiStackBytes, nullptr, 1,
                                nullptr, dentaku::config::uiCore) != pdPASS)
        abort();
}
