/*
 * SSD1327 128×128 4bpp grayscale OLED — public interface for /dev/ssd1327 clients.
 *
 * Framebuffer layout (SSD1327_BUF_SIZE = 8192 bytes):
 *   byte[y * 64 + x/2]: upper nibble = pixel (x & ~1), lower nibble = pixel (x | 1).
 *   Each nibble is a 4-bit grayscale value: 0x0 = black, 0xF = white.
 *
 * Workflow:
 *   1. Draw into driver's internal framebuffer (DRAW_PIXEL, DRAW_STRING, write()).
 *   2. Flush to display (UPDATE or UPDATE_REGION).
 *
 * write() does NOT auto-flush — call DCMD_SSD1327_UPDATE explicitly.
 */

#ifndef SSD1327_H
#define SSD1327_H

#include <stdint.h>
#include <devctl.h>

#define SSD1327_WIDTH     128
#define SSD1327_HEIGHT    128
#define SSD1327_COLS      64                                      /* column-address units */
#define SSD1327_BUF_SIZE  (SSD1327_WIDTH * SSD1327_HEIGHT / 2)   /* 8192 bytes */

#define SSD1327_I2C_ADDR  0x3C

typedef enum {
    TEXT_ALIGN_NONE   = 0,
    TEXT_ALIGN_LEFT   = 1,
    TEXT_ALIGN_CENTER = 2,
    TEXT_ALIGN_RIGHT  = 3,
} text_align_t;

/* --- devctl argument structs --- */

/* DCMD_SSD1327_DRAW_PIXEL */
typedef struct {
    int32_t x;       /* 0 .. SSD1327_WIDTH-1  */
    int32_t y;       /* 0 .. SSD1327_HEIGHT-1 */
    uint8_t color;   /* 0x0 (black) .. 0xF (white) */
    uint8_t _pad[3];
} ssd1327_pixel_t;

/* DCMD_SSD1327_DRAW_STRING */
typedef struct {
    int32_t      x;
    int32_t      y;
    text_align_t align;
    uint8_t      color;       /* foreground 0x0–0xF */
    uint8_t      background;  /* background 0x0–0xF; 0 = transparent */
    uint8_t      scale;       /* 1 = normal size, 2 = double, … */
    uint8_t      _pad;
    char         text[64];    /* pre-formatted, NUL-terminated */
} ssd1327_string_t;

/* DCMD_SSD1327_UPDATE_REGION */
typedef struct {
    uint8_t col_start;   /* 0 .. SSD1327_COLS-1  (column-address units) */
    uint8_t col_end;
    uint8_t row_start;   /* 0 .. SSD1327_HEIGHT-1 */
    uint8_t row_end;
} ssd1327_region_t;

/* --- devctl commands --- */

/* Clear internal framebuffer (no display flush). */
#define DCMD_SSD1327_CLEAR         __DIOT(_DCMD_MISC, 0x80, int)

/* Flush entire internal framebuffer to display. */
#define DCMD_SSD1327_UPDATE        __DIOT(_DCMD_MISC, 0x81, int)

/* Flush a rectangle of the internal framebuffer to display. */
#define DCMD_SSD1327_UPDATE_REGION __DIOT(_DCMD_MISC, 0x82, ssd1327_region_t)

/* Draw a single pixel into the framebuffer (no flush). */
#define DCMD_SSD1327_DRAW_PIXEL    __DIOT(_DCMD_MISC, 0x83, ssd1327_pixel_t)

/* Render text into the framebuffer (no flush). */
#define DCMD_SSD1327_DRAW_STRING   __DIOT(_DCMD_MISC, 0x84, ssd1327_string_t)

/* Set hardware contrast 0–255. */
#define DCMD_SSD1327_CONTRAST      __DIOT(_DCMD_MISC, 0x85, int)

/* Invert display: pass 1 to invert, 0 to restore normal. */
#define DCMD_SSD1327_INVERT        __DIOT(_DCMD_MISC, 0x86, int)

/* Rotate display 180°: pass 1 to flip, 0 to restore. */
#define DCMD_SSD1327_FLIP          __DIOT(_DCMD_MISC, 0x87, int)

/* Turn display panel on (pass 0 as dummy int). */
#define DCMD_SSD1327_ON            __DIOT(_DCMD_MISC, 0x88, int)

/* Turn display panel off (pass 0 as dummy int). */
#define DCMD_SSD1327_OFF           __DIOT(_DCMD_MISC, 0x89, int)

#endif /* SSD1327_H */
