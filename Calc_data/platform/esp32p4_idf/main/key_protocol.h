#pragma once
#include <stdint.h>
#define DENTAKU_KEY_QUEUE 32u
#define DENTAKU_KEY_COUNT 6u
#define DENTAKU_KEY_READY 0x4b455931u
// Single producer (LP), single consumer (HP). Only aligned 32-bit shared fields.
// Producer publishes write after slot; consumer publishes read after copying slot.
typedef struct {
    uint32_t write, read, dropped, heartbeat, ready;
    int32_t gpio[DENTAKU_KEY_COUNT];
    uint32_t events[DENTAKU_KEY_QUEUE];
} DentakuKeyMailbox;
static inline int dentaku_key_push(volatile DentakuKeyMailbox *box, uint32_t event) {
    uint32_t w = __atomic_load_n(&box->write, __ATOMIC_RELAXED);
    uint32_t r = __atomic_load_n(&box->read, __ATOMIC_ACQUIRE);
    if ((uint32_t)(w - r) >= DENTAKU_KEY_QUEUE) {
        box->dropped++;
        return 0;
    }
    box->events[w % DENTAKU_KEY_QUEUE] = event;
    __atomic_store_n(&box->write, w + 1, __ATOMIC_RELEASE);
    return 1;
}
static inline int dentaku_key_pop(volatile DentakuKeyMailbox *box, uint32_t *event) {
    uint32_t r = __atomic_load_n(&box->read, __ATOMIC_RELAXED);
    uint32_t w = __atomic_load_n(&box->write, __ATOMIC_ACQUIRE);
    if (r == w)
        return 0;
    *event = box->events[r % DENTAKU_KEY_QUEUE];
    __atomic_store_n(&box->read, r + 1, __ATOMIC_RELEASE);
    return 1;
}
typedef struct {
    uint32_t stable, sample, count;
} DentakuKeyDebounce;
static inline int dentaku_key_sample(DentakuKeyDebounce *state, uint32_t pressed) {
    if (pressed != state->sample) {
        state->sample = pressed;
        state->count = 1;
    } else if (state->count < 20)
        state->count++;
    if (state->count == 20 && state->stable != pressed) {
        state->stable = pressed;
        return pressed != 0;
    }
    return 0;
}
