#pragma once
#include <dentaku_config.hpp>
#if defined(DENTAKU_IDF_LP) && DENTAKU_P4_LP_KEYS
bool dentakuLpKeysBegin();
unsigned dentakuLpKeysPop();
unsigned dentakuLpKeysDropped();
unsigned dentakuLpKeysHeartbeat();
#define DENTAKU_HAS_LP_KEYS 1
#else
#define DENTAKU_HAS_LP_KEYS 0
#endif
