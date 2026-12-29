#define ENABLE_LCD	1

#ifndef ENABLE_SOUND
# define ENABLE_SOUND	0
#endif

/* Use DMA for all drawing to LCD. Benefits aren't fully realised at the moment
 * due to busy loops waiting for DMA completion. */
#define USE_DMA		0

/**
 * Reducing VSYNC calculation to lower multiple.
 * When setting a clock IRQ to DMG_CLOCK_FREQ_REDUCED, count to
 * SCREEN_REFRESH_CYCLES_REDUCED to obtain the time required each VSYNC.
 * DMG_CLOCK_FREQ_REDUCED = 2^18, and SCREEN_REFRESH_CYCLES_REDUCED = 4389.
 * Currently unused.
 */
#define VSYNC_REDUCTION_FACTOR 16u
#define SCREEN_REFRESH_CYCLES_REDUCED (SCREEN_REFRESH_CYCLES/VSYNC_REDUCTION_FACTOR)
#define DMG_CLOCK_FREQ_REDUCED (DMG_CLOCK_FREQ/VSYNC_REDUCTION_FACTOR)

/* C Headers */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* RP2040 Headers */
#include <hardware/clocks.h>
#include <hardware/dma.h>
#include <hardware/flash.h>
#include <hardware/spi.h>
#include <hardware/sync.h>
#include <hardware/timer.h>
#include <hardware/vreg.h>
#include <pico/bootrom.h>
#include <pico/stdio.h>
#include <pico/stdlib.h>
#include <pico/multicore.h>
#include <sys/unistd.h>
#include <hardware/irq.h>

/* Project headers */
#include "hedley.h"
#include "peanut_gb.h"
#include "st7735.h"

/* DMA channel for LCD communication. */
/* Definition of ROM data variable. Must be declared like:
 * #include <pico.h>
 * const unsigned char __in_flash("rom") rom[] = {
 * 	...
 * };
 */
extern const unsigned char rom[];
unsigned char rom_bank0[16384];
static uint8_t ram[32768];
static int lcd_line_busy = 0;

/* Cartridge RAM is kept in flash at 1.5 MB, above the program and the ROM. */
#define SAVE_OFFSET	(1536 * 1024)
static bool save_dirty = false;
static uint64_t save_time;

static void save_to_flash(void)
{
	uint32_t irq = save_and_disable_interrupts();
	flash_range_erase(SAVE_OFFSET, sizeof(ram));
	flash_range_program(SAVE_OFFSET, ram, sizeof(ram));
	restore_interrupts(irq);
	save_dirty = false;
}

/* Multicore command structure. */
union core_cmd {
    struct {
	/* Does nothing. */
#define CORE_CMD_NOP		0
	/* Set line "data" on the LCD. Pixel data is in pixels_buffer. */
#define CORE_CMD_LCD_LINE	1
	/* Control idle mode on the LCD. Limits colours to 2 bits. */
#define CORE_CMD_IDLE_SET	2
	/* Set a specific pixel. For debugging. */
#define CORE_CMD_SET_PIXEL	3
	uint8_t cmd;
	uint8_t unused1;
	uint8_t unused2;
	uint8_t data;
    };
    uint32_t full;
};

struct gb_priv {
    uint32_t lcd_line_hashes[LCD_HEIGHT];
    uint dma_pixel_buffer_chan;
};
static struct gb_priv gb_priv = { 0 };

/* Pixel data is stored in here. */
static uint8_t pixels_buffer[LCD_WIDTH];

#define putstdio(x) write(1, x, strlen(x))

/**
 * Returns a byte from the ROM file at the given address.
 */
uint8_t gb_rom_read(struct gb_s *gb, const uint_fast32_t addr)
{
	(void) gb;
	if(addr < sizeof(rom_bank0))
		return rom_bank0[addr];

	return rom[addr];
}

/**
 * Returns a byte from the cartridge RAM at the given address.
 */
uint8_t gb_cart_ram_read(struct gb_s *gb, const uint_fast32_t addr)
{
	(void) gb;
	return ram[addr];
}

/**
 * Writes a given byte to the cartridge RAM at the given address.
 */
void gb_cart_ram_write(struct gb_s *gb, const uint_fast32_t addr,
		       const uint8_t val)
{
	if(ram[addr] != val)
	{
		ram[addr] = val;
		save_dirty = true;
		save_time = time_us_64();
	}
}

/**
 * Ignore all errors.
 */
void gb_error(struct gb_s *gb, const enum gb_error_e gb_err, const uint16_t val)
{
	(void) gb;

	/* Unknown read or write addresses are harmless: skip them. */
	if(gb_err == GB_INVALID_READ || gb_err == GB_INVALID_WRITE)
		return;

	while(1)
	{
		printf("GB error %d, value 0x%04X\n", gb_err, val);
		sleep_ms(1000);
	}
}

static void core1_lcd_draw_line(const uint_fast8_t line)
{
	/* Game Boy palette in RGB565: white, light, dark, black. */
	static const uint16_t palette[4] = { 0xFFFF, 0xAD55, 0x52AA, 0x0000 };
	static uint16_t fb[LCD_WIDTH];

	for(unsigned x = 0; x < LCD_WIDTH; x++)
		fb[x] = palette[pixels_buffer[x] & 3];

	/* 144 lines -> 128: every 9th line is dropped. */
	st7735_draw_line(line - line / 9, fb, LCD_WIDTH);
	__atomic_store_n(&lcd_line_busy, 0, __ATOMIC_SEQ_CST);
}

_Noreturn
void main_core1(void)
{
	union core_cmd cmd;

	st7735_init();
	while(1)
	{
		cmd.full = multicore_fifo_pop_blocking();
		if(cmd.cmd == CORE_CMD_LCD_LINE)
			core1_lcd_draw_line(cmd.data);
	}
}

/* Buttons connect the pin to GND. Order: up, down, left, right, A, B, select, start. */
#define BTN_FIRST	2
#define BTN_COUNT	8

// static void buttons_init(void)
// {
// 	static const uint pins[BTN_COUNT] = { 12, 13, 14, 15, 6, 7, 8, 9 };

// 	for(uint i = 0; i < BTN_COUNT; i++)
// 	{
// 		gpio_init(pins[i]);
// 		gpio_pull_up(pins[i]);
// 	}
// }

// static void buttons_read(struct gb_s *gb)
// {
// 	/* 0 means pressed, both for the GPIO and for the emulator. */
// 	gb->direct.joypad_bits.up = gpio_get(12);
// 	gb->direct.joypad_bits.down = gpio_get(13);
// 	gb->direct.joypad_bits.left = gpio_get(14);
// 	gb->direct.joypad_bits.right = gpio_get(15);
// 	gb->direct.joypad_bits.a = gpio_get(6);
// 	gb->direct.joypad_bits.b = gpio_get(7);
// 	gb->direct.joypad_bits.start = gpio_get(8);
// 	gb->direct.joypad_bits.select = gpio_get(9);
// }

static void buttons_init(void)
{
	static const uint pins[BTN_COUNT] = { 14, 15, 16, 17, 6, 7, 8, 9 };

	for(uint i = 0; i < BTN_COUNT; i++)
	{
		gpio_init(pins[i]);
		gpio_pull_up(pins[i]);
	}
}

static void buttons_read(struct gb_s *gb)
{
	/* 0 means pressed, both for the GPIO and for the emulator. */
	gb->direct.joypad_bits.up = gpio_get(14);
	gb->direct.joypad_bits.down = gpio_get(15);
	gb->direct.joypad_bits.left = gpio_get(16);
	gb->direct.joypad_bits.right = gpio_get(17);
	gb->direct.joypad_bits.a = gpio_get(6);
	gb->direct.joypad_bits.b = gpio_get(7);
	gb->direct.joypad_bits.select = gpio_get(8);
	gb->direct.joypad_bits.start = gpio_get(9);
}

#if ENABLE_LCD
void lcd_draw_line(struct gb_s *gb, const uint8_t pixels[LCD_WIDTH],
		   const uint_fast8_t line)
{
	union core_cmd cmd;

	if(line % 9 == 8)
		return;

	/* Wait until previous line is sent. */
	while(__atomic_load_n(&lcd_line_busy, __ATOMIC_SEQ_CST))
		tight_loop_contents();

	//memcpy(pixels_buffer, pixels, LCD_WIDTH);
	dma_hw->sniff_data = 0;
	//line_to_copy = line;
	dma_channel_set_read_addr(gb_priv.dma_pixel_buffer_chan, pixels, false);
	dma_channel_set_write_addr(gb_priv.dma_pixel_buffer_chan, pixels_buffer, true);
	dma_channel_wait_for_finish_blocking(gb_priv.dma_pixel_buffer_chan);

	if(gb_priv.lcd_line_hashes[line] == dma_hw->sniff_data)
		return;

	gb_priv.lcd_line_hashes[line] = dma_hw->sniff_data;

	/* Populate command. */
	cmd.cmd = CORE_CMD_LCD_LINE;
	cmd.data = line;

	__atomic_store_n(&lcd_line_busy, 1, __ATOMIC_SEQ_CST);
	multicore_fifo_push_blocking(cmd.full);
}
#endif

int main(void)
{
	static struct gb_s gb;
	enum gb_init_error_e ret;

	/* Initialise USB serial connection for debugging. */
	stdio_init_all();
	//(void) getchar();
	putstdio("INIT: ");

	buttons_init();

	/* Peripheral clock follows the system clock. */
	clock_configure(clk_peri, 0,
			CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS,
			clock_get_hz(clk_sys), clock_get_hz(clk_sys));
	st7735_hw_init();
	memset(gb_priv.lcd_line_hashes, 0xFF, sizeof(gb_priv.lcd_line_hashes));

	/* Start Core1, which processes requests to the LCD. */
	putstdio("CORE1 ");
	multicore_launch_core1(main_core1);

	/* Initialise GB context. */
	memcpy(rom_bank0, rom, sizeof(rom_bank0));
	ret = gb_init(&gb, &gb_rom_read, &gb_cart_ram_read,
		      &gb_cart_ram_write, &gb_error, &gb_priv);
	putstdio("GB ");

	if(ret != GB_INIT_NO_ERROR)
	{
		printf("Error: %d\n", ret);
		goto sleep;
	}

#if ENABLE_LCD
	gb_init_lcd(&gb, &lcd_draw_line);
	{
		/* initialise pixel buffer copy DMA. */
		static dma_channel_config dma_config;
		gb_priv.dma_pixel_buffer_chan = dma_claim_unused_channel(true);
		dma_config = dma_channel_get_default_config(gb_priv.dma_pixel_buffer_chan);
		channel_config_set_transfer_data_size(&dma_config, DMA_SIZE_32);
		channel_config_set_read_increment(&dma_config, true);
		channel_config_set_write_increment(&dma_config, true);
		dma_sniffer_enable(gb_priv.dma_pixel_buffer_chan, 0x0, true);
		channel_config_set_sniff_enable(&dma_config, true);

#if 0
		irq_set_exclusive_handler(DMA_IRQ_1, core0_irq_dma_lcd_line_copy);
		dma_channel_set_irq1_enabled(gb_priv.dma_pixel_buffer_chan, true);
		irq_set_enabled(DMA_IRQ_1, true);
#endif

		dma_channel_configure(
			gb_priv.dma_pixel_buffer_chan,
			&dma_config,
			pixels_buffer,
			0, /* We don't have a pointer to the pixel buffer here. */
			LCD_WIDTH/sizeof(uint32_t),
			false
		);
	}
	putstdio("LCD ");
	/* Draw every second frame to save CPU time. */
	gb.direct.frame_skip = 1;
#endif
#if ENABLE_SOUND
	audio_init();
	putstdio("AUDIO ");
#endif

	/* Load the save. */
	memcpy(ram, (const void *)(XIP_BASE + SAVE_OFFSET), sizeof(ram));

	uint64_t next_frame = time_us_64();
	while(1)
	{
#if ENABLE_SOUND
		static uint16_t stream[1098];
#endif
		buttons_read(&gb);
		/* Write the save once the game has stopped changing it for 1 s. */
		if(save_dirty && time_us_64() - save_time > 1000000)
			save_to_flash();
		gb.gb_frame = 0;

		do {
			__gb_step_cpu(&gb);
		} while(HEDLEY_LIKELY(gb.gb_frame == 0));

#if ENABLE_SOUND
		audio_callback(NULL, stream, 1098);
#endif
		/* Original Game Boy: 59.73 frames per second. */
		next_frame += 16742;
		if(time_us_64() < next_frame)
			sleep_until(from_us_since_boot(next_frame));
		else
			next_frame = time_us_64();
	}

	/* Sleep forever. */
sleep:
	stdio_flush();
	while(1)
		__wfi();

	HEDLEY_UNREACHABLE();
}