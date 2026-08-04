#include "osd.h"
#include <stdint.h>
#include "LCD_font.h"
#include "config_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include <sys/time.h>

static int fb_fd = -1;
static uint16_t *fb_mem = NULL;
static size_t fb_size = 0;
static int scr_w = 320, scr_h = 240; // default

static int osd_active = 0;
static uint64_t osd_expire_ms = 0;
static char osd_text[128];
static int osd_x=0, osd_y=0, osd_w=0, osd_h=0;
static uint16_t *saved_pixels = NULL;

static uint64_t now_ms(void) {
    struct timeval tv; gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000 + tv.tv_usec/1000;
}

int osd_init(void) {
    if (fb_fd >= 0) return 0;
    fb_fd = open("/dev/fb0", O_RDWR);
    if (fb_fd < 0) return -1;
    struct fb_var_screeninfo vinfo;
    struct fb_fix_screeninfo finfo;
    if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &finfo) == 0 && ioctl(fb_fd, FBIOGET_VSCREENINFO, &vinfo) == 0) {
        scr_w = vinfo.xres;
        scr_h = vinfo.yres;
        fb_size = finfo.smem_len;
    } else {
        fb_size = scr_w * scr_h * 2;
    }
    fb_mem = mmap(NULL, fb_size, PROT_READ|PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (fb_mem == MAP_FAILED) { close(fb_fd); fb_fd = -1; fb_mem = NULL; return -1; }
    return 0;
}

static void draw_pixel(int x, int y, uint16_t color) {
    if (!fb_mem) return;
    if (x < 0 || x >= scr_w || y < 0 || y >= scr_h) return;
    fb_mem[y * scr_w + x] = color;
}

static void draw_char(int x, int y, char c, uint16_t fg, uint16_t bg) {
    uint8_t uc = (uint8_t)c;
    if (uc < 32 || uc > 126) uc = (uint8_t)'?';
    const uint8_t *ch = OLED_F8x16[uc - 32];
    /* OLED_F8x16 is organized as 16 bytes per char: first 8 bytes = columns for upper page
       next 8 bytes = columns for lower page. Each byte's bit0..bit7 map to vertical pixels
       within that 8-pixel page (bit0 = top). So render column-major. */
    for (int col = 0; col < 8; col++) {
        uint8_t up = ch[col];
        uint8_t lo = ch[col + 8];
        for (int row = 0; row < 8; row++) {
            draw_pixel(x + col, y + row, (up & (1 << row)) ? fg : bg);
        }
        for (int row = 0; row < 8; row++) {
            draw_pixel(x + col, y + 8 + row, (lo & (1 << row)) ? fg : bg);
        }
    }
}

static void osd_restore_saved_pixels(int width, int height, int x, int y) {
    if (!saved_pixels) return;
    for (int row = 0; row < height; row++) {
        uint16_t *dst = fb_mem + (y + row) * scr_w + x;
        memcpy(dst, saved_pixels + row * width, width * 2);
    }
}

static int osd_save_pixels(void) {
    if (saved_pixels) {
        free(saved_pixels);
        saved_pixels = NULL;
    }
    saved_pixels = malloc(osd_w * osd_h * 2);
    if (!saved_pixels) return -1;
    for (int row = 0; row < osd_h; row++) {
        uint16_t *src = fb_mem + (osd_y + row) * scr_w + osd_x;
        memcpy(saved_pixels + row * osd_w, src, osd_w * 2);
    }
    return 0;
}

static void osd_render_text(const char *txt) {
    int len = strlen(txt);
    osd_w = len * 8 + 8;
    osd_h = 16 + 8;
    osd_x = 0;
    osd_y = scr_h - osd_h;

    // draw background black
    for (int row = 0; row < osd_h; row++) {
        for (int col = 0; col < osd_w; col++) draw_pixel(osd_x + col, osd_y + row, 0x0000);
    }
    // draw text in white with padding 4,4
    int cx = osd_x + 4;
    int cy = osd_y + 4;
    for (int i = 0; i < len; i++) draw_char(cx + i*8, cy, txt[i], 0xFFFF, 0x0000);
}

static int osd_prepare_text(const char *txt) {
    int len = strlen(txt);
    int old_w = osd_w;
    int old_h = osd_h;
    int old_x = osd_x;
    int old_y = osd_y;

    osd_w = len * 8 + 8;
    osd_h = 16 + 8;
    osd_x = 0;
    osd_y = scr_h - osd_h;

    if (saved_pixels) {
        if (old_w > 0 && old_h > 0) {
            osd_restore_saved_pixels(old_w, old_h, old_x, old_y);
        }
        free(saved_pixels);
        saved_pixels = NULL;
    }

    if (osd_save_pixels() != 0) return -1;
    osd_render_text(txt);
    return 0;
}

void osd_show_text(const char *text, int timeout_ms) {
    if (osd_init() != 0) return;
    strncpy(osd_text, text, sizeof(osd_text)-1);
    osd_text[sizeof(osd_text)-1] = '\0';
    if (osd_prepare_text(osd_text) != 0) return;
    osd_active = 1;
    osd_expire_ms = now_ms() + (uint64_t)timeout_ms;
}

void osd_show_volume(int percent, int timeout_ms) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Vol: %d%%", percent);
    osd_show_text(buf, timeout_ms);
}

void osd_tick(void) {
    if (!osd_active) return;
    uint64_t t = now_ms();
    if (t > osd_expire_ms) {
        /* restore original region and deactivate */
        osd_restore_saved_pixels(osd_w, osd_h, osd_x, osd_y);
        free(saved_pixels); saved_pixels = NULL;
        osd_active = 0;
    }
}

void osd_close(void) {
    if (saved_pixels) { free(saved_pixels); saved_pixels = NULL; }
    if (fb_mem) { munmap(fb_mem, fb_size); fb_mem = NULL; }
    if (fb_fd >= 0) { close(fb_fd); fb_fd = -1; }
}
