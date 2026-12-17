/* Optional SDL3 desktop device feeding Nimbus's PSP input engine. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct HxhGamepad HxhGamepad;
typedef struct HxhButtons {
  uint32_t buttons;
  uint8_t lx, ly;
} HxhButtons;
HxhGamepad* hxh_pad_open(void);
HxhButtons hxh_pad_poll(HxhGamepad* pad, int focused);
const char* hxh_pad_name(HxhGamepad* pad);
void hxh_pad_close(HxhGamepad* pad);
#ifdef __cplusplus
}
#endif
