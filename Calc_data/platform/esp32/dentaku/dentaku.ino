#include <Arduino.h>
#include <dentaku_config.hpp>
SET_LOOP_TASK_STACK_SIZE(dentaku::config::uiStackBytes);
void dentakuSetup();
void dentakuLoop();
void setup() {
    dentakuSetup();
}
void loop() {
    dentakuLoop();
}
