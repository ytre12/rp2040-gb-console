#pragma once
#include <stdint.h>
#include <stddef.h>

void st7735_hw_init(void);
void st7735_init(void);
void st7735_draw_line(unsigned y, const uint16_t *pixels, size_t len);
