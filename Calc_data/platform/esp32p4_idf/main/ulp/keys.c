#include "../key_protocol.h"
#include "ulp_lp_core_cpu_freq_shared.h"
#include "ulp_lp_core_gpio.h"
#include "ulp_lp_core_utils.h"
#if LP_CORE_CPU_FREQUENCY_HZ != 40000000U
#error "LP keys requires the 40 MHz XTAL clock"
#endif
volatile DentakuKeyMailbox key_mailbox;
int main(void) {
    DentakuKeyDebounce keys[DENTAKU_KEY_COUNT] = {{0}, {0}};
    __atomic_store_n(&key_mailbox.ready, DENTAKU_KEY_READY, __ATOMIC_RELEASE);
    for (;;) {
        for (unsigned i = 0; i < DENTAKU_KEY_COUNT; ++i) {
            if (key_mailbox.gpio[i] < 0)
                continue;
            uint32_t pressed = !ulp_lp_core_gpio_get_level((lp_io_num_t)key_mailbox.gpio[i]);
            if (dentaku_key_sample(&keys[i], pressed))
                dentaku_key_push(&key_mailbox, i + 1);
        }
        key_mailbox.heartbeat++;
        ulp_lp_core_delay_us(1000);
    }
}
