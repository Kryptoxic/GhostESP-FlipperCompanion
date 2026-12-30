#pragma once
#include <furi.h>

// Flipper apps run entirely from RAM, so every log string costs memory even
// when it is never printed. Info and debug logs are compiled out by default.
// Set this to 1 to restore them and to report stack, UART queue and heap
// headroom when the app exits.
#define GHOST_ESP_DEBUG 0

#if !GHOST_ESP_DEBUG
#undef FURI_LOG_I
#undef FURI_LOG_D
// The dead branch keeps arguments type-checked and "used" at no runtime cost.
#define FURI_LOG_I(tag, format, ...)                  \
    do {                                              \
        if(0) FURI_LOG_W(tag, format, ##__VA_ARGS__); \
    } while(0)
#define FURI_LOG_D(tag, format, ...) FURI_LOG_I(tag, format, ##__VA_ARGS__)
#endif
