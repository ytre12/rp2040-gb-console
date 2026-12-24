#include <hardware/spi.h>
#include <pico/stdlib.h>
#include "st7735.h"

#define PIN_CS	22
#define PIN_SCK	18
#define PIN_SDA	19
#define PIN_DC	20	/* marked A0 on the module */
#define PIN_RST	21
#define PIN_BL	26	/* marked LED on the module */

/* If the picture is shifted by a few pixels, try X 1, Y 2. */
#define X_OFFSET	0
#define Y_OFFSET	0
/* Landscape. Upside down: 0xA0. Red and blue swapped: add 0x08. */
#define MADCTL		0x60

static void command(uint8_t cmd, const uint8_t *data, size_t len)
{
	spi_set_format(spi0, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
	gpio_put(PIN_CS, 0);
	gpio_put(PIN_DC, 0);
	spi_write_blocking(spi0, &cmd, 1);
	gpio_put(PIN_DC, 1);
	if(len)
		spi_write_blocking(spi0, data, len);
	gpio_put(PIN_CS, 1);
}

static void set_window(unsigned x0, unsigned y0, unsigned x1, unsigned y1)
{
	const uint8_t x[4] = { 0, x0 + X_OFFSET, 0, x1 + X_OFFSET };
	const uint8_t y[4] = { 0, y0 + Y_OFFSET, 0, y1 + Y_OFFSET };

	command(0x2A, x, 4);
	command(0x2B, y, 4);
	command(0x2C, NULL, 0);
}

static void write_pixels(const uint16_t *pixels, size_t len)
{
	spi_set_format(spi0, 16, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
	gpio_put(PIN_CS, 0);
	spi_write16_blocking(spi0, pixels, len);
	gpio_put(PIN_CS, 1);
}

void st7735_hw_init(void)
{
	const uint pins[] = { PIN_CS, PIN_DC, PIN_RST, PIN_BL };

	for(unsigned i = 0; i < 4; i++)
	{
		gpio_init(pins[i]);
		gpio_set_dir(pins[i], GPIO_OUT);
	}
	gpio_put(PIN_CS, 1);
	gpio_set_function(PIN_SCK, GPIO_FUNC_SPI);
	gpio_set_function(PIN_SDA, GPIO_FUNC_SPI);
	spi_init(spi0, 24 * 1000 * 1000);
}

void st7735_init(void)
{
	static const uint16_t black[160];
	const uint8_t colmod = 0x05, madctl = MADCTL;

	gpio_put(PIN_RST, 0);
	sleep_ms(20);
	gpio_put(PIN_RST, 1);
	sleep_ms(150);
	command(0x01, NULL, 0);		/* software reset */
	sleep_ms(150);
	command(0x11, NULL, 0);		/* sleep out */
	sleep_ms(150);
	command(0x3A, &colmod, 1);	/* RGB565 */
	command(0x36, &madctl, 1);
	command(0x29, NULL, 0);		/* display on */

	set_window(0, 0, 159, 127);
	for(unsigned y = 0; y < 128; y++)
		write_pixels(black, 160);

	gpio_put(PIN_BL, 1);
}

void st7735_draw_line(unsigned y, const uint16_t *pixels, size_t len)
{
	set_window(0, y, len - 1, y);
	write_pixels(pixels, len);
}
