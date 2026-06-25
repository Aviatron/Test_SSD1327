/*
 * ssd1327_test — SSD1327 display integrity test.
 *
 * Tests full and partial writes, text rendering, pixel patterns, and
 * grayscale output via the /dev/ssd1327 resource manager.
 *
 * Usage: ssd1327_test [-d /dev/ssd1327] [-p ms]
 *   -d dev   device node (default /dev/ssd1327)
 *   -p ms    pause33 between scenes in ms (default 2000)
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <devctl.h>

#include "ssd1327.h"

static int      fd;
static int      pause33_ms = 2000;
static int      scene    = 0;

/* -----------------------------------------------------------------------
 * Low-level helpers for building a local framebuffer (client-side)
 * ----------------------------------------------------------------------- */
static uint8_t lbuf[SSD1327_BUF_SIZE];

static void lpix(int x, int y, uint8_t c)
{
    if ((unsigned)x >= SSD1327_WIDTH || (unsigned)y >= SSD1327_HEIGHT) return;
    int     idx = (y * SSD1327_WIDTH + x) >> 1;
    uint8_t v   = c & 0x0F;
    if (x & 1) lbuf[idx] = (lbuf[idx] & 0xF0) | v;
    else        lbuf[idx] = (lbuf[idx] & 0x0F) | (uint8_t)(v << 4);
}

/* Bresenham line into lbuf */
static void lline(int x0, int y0, int x1, int y1, uint8_t c)
{
    int dx = abs(x1-x0), dy = abs(y1-y0);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        lpix(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

/* Hollow rectangle */
static void lrect(int x, int y, int w, int h, uint8_t c)
{
    lline(x,     y,     x+w-1, y,     c);
    lline(x,     y+h-1, x+w-1, y+h-1, c);
    lline(x,     y,     x,     y+h-1, c);
    lline(x+w-1, y,     x+w-1, y+h-1, c);
}

/* Filled rectangle */
static void lfill(int x, int y, int w, int h, uint8_t c)
{
    for (int j = y; j < y+h; j++)
        for (int i = x; i < x+w; i++)
            lpix(i, j, c);
}

/* Midpoint circle */
static void lcircle(int cx, int cy, int r, uint8_t c)
{
    int x = r, y = 0, err = 0;
    while (x >= y) {
        lpix(cx+x, cy+y, c); lpix(cx+y, cy+x, c);
        lpix(cx-y, cy+x, c); lpix(cx-x, cy+y, c);
        lpix(cx-x, cy-y, c); lpix(cx-y, cy-x, c);
        lpix(cx+y, cy-x, c); lpix(cx+x, cy-y, c);
        y++;
        err += 1 + 2*y;
        if (2*(err-x) + 1 > 0) { x--; err += 1 - 2*x; }
    }
}

/* -----------------------------------------------------------------------
 * devctl wrappers
 * ----------------------------------------------------------------------- */
static void dclear(void)
{
    int dummy = 0;
    devctl(fd, DCMD_SSD1327_CLEAR, &dummy, sizeof(dummy), NULL);
}

static void dupdate(void)
{
    int dummy = 0;
    devctl(fd, DCMD_SSD1327_UPDATE, &dummy, sizeof(dummy), NULL);
}

static void dupdate_region(uint8_t cs, uint8_t ce, uint8_t rs, uint8_t re)
{
    ssd1327_region_t reg = { cs, ce, rs, re };
    devctl(fd, DCMD_SSD1327_UPDATE_REGION, &reg, sizeof(reg), NULL);
}

static void dpix(int x, int y, uint8_t c)
{
    ssd1327_pixel_t px = { x, y, c, {0,0,0} };
    devctl(fd, DCMD_SSD1327_DRAW_PIXEL, &px, sizeof(px), NULL);
}

static void dtext(int x, int y, text_align_t align,
                  uint8_t fg, uint8_t bg, uint8_t scale, const char *s)
{
    ssd1327_string_t ds;
    memset(&ds, 0, sizeof(ds));
    ds.x = x; ds.y = y;
    ds.align = align;
    ds.color = fg; ds.background = bg; ds.scale = scale;
    snprintf(ds.text, sizeof(ds.text), "%s", s);
    devctl(fd, DCMD_SSD1327_DRAW_STRING, &ds, sizeof(ds), NULL);
}

static void dcontrast(int v)
{
    devctl(fd, DCMD_SSD1327_CONTRAST, &v, sizeof(v), NULL);
}

static void dinvert(int en)
{
    devctl(fd, DCMD_SSD1327_INVERT, &en, sizeof(en), NULL);
}

/* Push lbuf to the driver framebuffer and flush to display */
static void push_lbuf(void)
{
    lseek(fd, 0, SEEK_SET);
    write(fd, lbuf, SSD1327_BUF_SIZE);
    dupdate();
}

/* Push only a row range from lbuf (col 0..63) */
static void push_lbuf_rows(uint8_t row_start, uint8_t row_end)
{
    off_t   off = (off_t)(row_start * SSD1327_COLS);
    size_t  len = (size_t)((row_end - row_start + 1) * SSD1327_COLS);
    lseek(fd, off, SEEK_SET);
    write(fd, &lbuf[off], len);
    dupdate_region(0, SSD1327_COLS - 1, row_start, row_end);
}

static void scene_header(const char *name)
{
    printf("[%d] %s\n", ++scene, name);
    fflush(stdout);
}

static void pause33(void)
{
    delay(pause33_ms);
}

/* -----------------------------------------------------------------------
 * Scene 1: Blank — clear display
 * ----------------------------------------------------------------------- */
static void test_blank(void)
{
    scene_header("Blank display (CLEAR + UPDATE)");
    dclear();
    dupdate();
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 2: Text alignment — all three alignment modes, multiple scales
 * ----------------------------------------------------------------------- */
static void test_text_alignment(void)
{
    scene_header("Text alignment: LEFT / CENTER / RIGHT + scales");
    dclear();

    /* Header */
    dtext(SSD1327_WIDTH/2, 0, TEXT_ALIGN_CENTER, 0x0F, 0, 1, "TEXT TEST");

    /* Scale 1 */
    dtext(0,               10, TEXT_ALIGN_LEFT,   0x0C, 0, 1, "Left-1");
    dtext(SSD1327_WIDTH/2, 10, TEXT_ALIGN_CENTER, 0x0C, 0, 1, "Ctr-1");
    dtext(SSD1327_WIDTH,   10, TEXT_ALIGN_RIGHT,  0x0C, 0, 1, "Rgt-1");

    /* Scale 2 */
    dtext(0,               22, TEXT_ALIGN_LEFT,   0x0F, 0, 2, "L2");
    dtext(SSD1327_WIDTH/2, 22, TEXT_ALIGN_CENTER, 0x0F, 0, 2, "C2");
    dtext(SSD1327_WIDTH,   22, TEXT_ALIGN_RIGHT,  0x0F, 0, 2, "R2");

    /* Numbers and symbols */
    dtext(SSD1327_WIDTH/2, 44, TEXT_ALIGN_CENTER, 0x08, 0, 1, "0123456789");
    dtext(SSD1327_WIDTH/2, 54, TEXT_ALIGN_CENTER, 0x06, 0, 1, "!@#$%^&*()");
    dtext(SSD1327_WIDTH/2, 64, TEXT_ALIGN_CENTER, 0x04, 0, 1, "ABCDEFGHIJ");
    dtext(SSD1327_WIDTH/2, 74, TEXT_ALIGN_CENTER, 0x04, 0, 1, "KLMNOPQRST");
    dtext(SSD1327_WIDTH/2, 84, TEXT_ALIGN_CENTER, 0x04, 0, 1, "abcdefghij");
    dtext(SSD1327_WIDTH/2, 94, TEXT_ALIGN_CENTER, 0x04, 0, 1, "klmnopqrst");

    /* Device label */
    dtext(SSD1327_WIDTH/2, 108, TEXT_ALIGN_CENTER, 0x07, 0, 1, "Mega14NG");
    dtext(SSD1327_WIDTH/2, 118, TEXT_ALIGN_CENTER, 0x05, 0, 1, "by Aviatron");

    dupdate();
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 3: Geometric shapes via DRAW_PIXEL devctl
 * ----------------------------------------------------------------------- */
static void test_shapes_devctl(void)
{
    scene_header("Shapes via DRAW_PIXEL devctl");
    dclear();

    /* Outer border */
    for (int i = 0; i < SSD1327_WIDTH; i++) {
        dpix(i, 0, 0x06); dpix(i, 127, 0x06);
    }
    for (int i = 1; i < 127; i++) {
        dpix(0, i, 0x06); dpix(127, i, 0x06);
    }

    /* Diagonal cross */
    for (int i = 4; i < 124; i++) {
        dpix(i, i * 120/123 + 4,       0x04);
        dpix(i, 127 - i * 120/123 - 4, 0x04);
    }

    /* Labels */
    dtext(SSD1327_WIDTH/2, 56, TEXT_ALIGN_CENTER, 0x0F, 0, 1, "SHAPES");
    dtext(SSD1327_WIDTH/2, 66, TEXT_ALIGN_CENTER, 0x07, 0, 1, "devctl");

    dupdate();
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 4: Shapes + text via local framebuffer + write()
 * ----------------------------------------------------------------------- */
static void test_shapes_lbuf(void)
{
    scene_header("Shapes + circles via write() + UPDATE");
    memset(lbuf, 0x00, SSD1327_BUF_SIZE);

    /* Border */
    lrect(0, 0, 128, 128, 0x08);
    lrect(2, 2, 124, 124, 0x04);

    /* Concentric circles */
    lcircle(63, 63, 50, 0x0F);
    lcircle(63, 63, 38, 0x0C);
    lcircle(63, 63, 26, 0x09);
    lcircle(63, 63, 14, 0x06);
    lcircle(63, 63,  5, 0x0F);

    /* Crosshair through center */
    lline(13, 63, 113, 63, 0x05);
    lline(63, 13, 63, 113, 0x05);

    push_lbuf();
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 5: Grayscale gradient — full framebuffer write()
 * ----------------------------------------------------------------------- */
static void test_gradient(void)
{
    scene_header("Grayscale gradient via write() + UPDATE");
    memset(lbuf, 0x00, SSD1327_BUF_SIZE);

    /* Horizontal gradient: column → shade 0x0..0xF */
    for (int y = 0; y < SSD1327_HEIGHT; y++) {
        for (int x = 0; x < SSD1327_WIDTH; x++) {
            uint8_t shade = (uint8_t)((x * 16) / SSD1327_WIDTH);
            lpix(x, y, shade);
        }
    }

    push_lbuf();
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 6: Checkerboard via write()
 * ----------------------------------------------------------------------- */
static void test_checkerboard(void)
{
    scene_header("Checkerboard 16x16 blocks via write() + UPDATE");
    memset(lbuf, 0x00, SSD1327_BUF_SIZE);

    for (int y = 0; y < SSD1327_HEIGHT; y++) {
        for (int x = 0; x < SSD1327_WIDTH; x++) {
            int bx = x / 16, by = y / 16;
            uint8_t shade = ((bx + by) & 1) ? 0x0F : 0x03;
            lpix(x, y, shade);
        }
    }

    push_lbuf();
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 7: Partial update — change only the right half column-by-column
 * ----------------------------------------------------------------------- */
static void test_partial_update(void)
{
    scene_header("Partial update: right half only (cols 32..63)");

    /* Step A: fill with gradient + labels, FULL UPDATE */
    memset(lbuf, 0x00, SSD1327_BUF_SIZE);
    for (int y = 0; y < SSD1327_HEIGHT; y++)
        for (int x = 0; x < SSD1327_WIDTH; x++)
            lpix(x, y, (uint8_t)((x * 16) / SSD1327_WIDTH));

    lline(63, 0, 63, 127, 0x0F);    /* vertical midline */
    push_lbuf();
    printf("    A: full gradient on screen\n");
    fflush(stdout);
    pause33();

    /* Step B: overwrite only right half (pixels x=64..127, col-addr 32..63)
     * with a vertical stripe pattern, then partial-flush just those columns */
    for (int y = 0; y < SSD1327_HEIGHT; y++) {
        for (int x = 64; x < SSD1327_WIDTH; x++) {
            uint8_t shade = ((x - 64) / 8) & 1 ? 0x0F : 0x02;
            lpix(x, y, shade);
        }
    }

    /* Write only the right-half bytes to the driver framebuffer.
     * Each row in lbuf: bytes 0..63 → col-addr 0..63 (pixels 0..127).
     * Right half = bytes 32..63 of each row. */
    for (int row = 0; row < SSD1327_HEIGHT; row++) {
        off_t off = (off_t)(row * SSD1327_COLS + 32);
        lseek(fd, off, SEEK_SET);
        write(fd, &lbuf[off], 32);
    }
    /* Partial flush: col_addr 32..63 (pixels 64..127), all rows */
    dupdate_region(32, 63, 0, 127);

    printf("    B: right half replaced with stripes (partial UPDATE_REGION)\n");
    fflush(stdout);
    pause33();

    /* Step C: restore full gradient via full update */
    memset(lbuf, 0x00, SSD1327_BUF_SIZE);
    for (int y = 0; y < SSD1327_HEIGHT; y++)
        for (int x = 0; x < SSD1327_WIDTH; x++)
            lpix(x, y, (uint8_t)((x * 16) / SSD1327_WIDTH));
    push_lbuf();
    printf("    C: full gradient restored (full UPDATE)\n");
    fflush(stdout);
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 8: Row-by-row partial update (progressive fill)
 * ----------------------------------------------------------------------- */
static void test_partial_rows(void)
{
    scene_header("Partial update: row-by-row progressive fill");
    memset(lbuf, 0x00, SSD1327_BUF_SIZE);
    push_lbuf();   /* clear */
    delay(300);

    /* Fill rows top-to-bottom in 8-row bands, updating each band */
    uint8_t shades[16] = {
        0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,
        0x07,0x06,0x05,0x04,0x03,0x02,0x01,0x00
    };
    for (int band = 0; band < 16; band++) {
        uint8_t rs = (uint8_t)(band * 8);
        uint8_t re = rs + 7;
        lfill(0, rs, SSD1327_WIDTH, 8, shades[band]);
        push_lbuf_rows(rs, re);
        delay(80);
    }
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 9: Hardware contrast sweep
 * ----------------------------------------------------------------------- */
static void test_contrast(void)
{
    scene_header("Hardware contrast sweep 0..255");

    /* Show checkerboard as reference */
    memset(lbuf, 0x00, SSD1327_BUF_SIZE);
    for (int y = 0; y < SSD1327_HEIGHT; y++)
        for (int x = 0; x < SSD1327_WIDTH; x++)
            lpix(x, y, ((x/8 + y/8) & 1) ? 0x0F : 0x05);
    push_lbuf();
    delay(500);

    printf("    sweeping down  (255 -> 0) ...\n"); fflush(stdout);
    for (int v = 255; v >= 0; v -= 8) { dcontrast(v); delay(40); }

    printf("    sweeping up    (0 -> 127) ...\n"); fflush(stdout);
    for (int v = 0; v <= 127; v += 4)  { dcontrast(v); delay(30); }

    printf("    restoring      -> 127\n"); fflush(stdout);
    dcontrast(127);
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 10: Invert test
 * ----------------------------------------------------------------------- */
static void test_invert(void)
{
    scene_header("Invert on/off");

    memset(lbuf, 0x00, SSD1327_BUF_SIZE);
    for (int y = 0; y < SSD1327_HEIGHT; y++)
        for (int x = 0; x < SSD1327_WIDTH; x++)
            lpix(x, y, (uint8_t)((y * 16) / SSD1327_HEIGHT));
    push_lbuf();
    delay(500);

    printf("    INVERT on\n");  fflush(stdout);
    dinvert(1);
    delay(1000);
    printf("    INVERT off\n"); fflush(stdout);
    dinvert(0);
    pause33();
}

/* -----------------------------------------------------------------------
 * Scene 11: Final — device logo
 * ----------------------------------------------------------------------- */
static void test_logo(void)
{
    scene_header("Final: device logo");
    dclear();

    /* Outer border */
    for (int i = 2; i < 126; i++) {
        dpix(i, 2, 0x07); dpix(i, 125, 0x07);
    }
    for (int i = 3; i < 125; i++) {
        dpix(2, i, 0x07); dpix(125, i, 0x07);
    }

    dtext(SSD1327_WIDTH/2, 44, TEXT_ALIGN_CENTER, 0x0F, 0, 2, "Mega14NG");
    /* Separator */
    for (int i = 8; i < 120; i++)
        dpix(i, 65, 0x05);
    dtext(SSD1327_WIDTH/2, 71, TEXT_ALIGN_CENTER, 0x0A, 0, 1, "by Aviatron");
    dtext(SSD1327_WIDTH/2, 100, TEXT_ALIGN_CENTER, 0x04, 0, 1, "DISPLAY OK");

    dupdate();
    pause33();
}

/* -----------------------------------------------------------------------
 * main
 * ----------------------------------------------------------------------- */
int main(int argc, char **argv)
{
    const char *dev = "/dev/oled";
    int c;
    while ((c = getopt(argc, argv, "d:p:")) != -1) {
        switch (c) {
        case 'd': dev = optarg; break;
        case 'p': pause33_ms = atoi(optarg); break;
        default:
            fprintf(stderr, "Usage: %s [-d /dev/ssd1327] [-p ms]\n", argv[0]);
            return 1;
        }
    }

    fd = open(dev, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "open %s: %s\n", dev, strerror(errno));
        return 1;
    }

    printf("SSD1327 display test — device %s, pause33 %d ms\n", dev, pause33_ms);
    printf("Display: %dx%d, framebuffer %d bytes\n\n",
           SSD1327_WIDTH, SSD1327_HEIGHT, SSD1327_BUF_SIZE);

    test_blank();
    test_text_alignment();
    test_shapes_devctl();
    test_shapes_lbuf();
    test_gradient();
    test_checkerboard();
    test_partial_update();
    test_partial_rows();
    test_contrast();
    test_invert();
    test_logo();

    printf("\nAll %d scenes complete. Display OK.\n", scene);
    close(fd);
    return 0;
}
