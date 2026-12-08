/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments (the boot guard, the update entry and the
 * serial console are examples/hwtest's) */
/* A test for FELUCCA_HID_BATTERY (chip/usb.c): the MASTER knob is the battery. Turn it and the charge the FM-1 reports to
 * the computer over HID (usb_hid_battery) follows, 0 .. 100 %. On the computer the battery appears where it shows HID
 * batteries: on Linux a power_supply, `upower -d` or /sys/class/power_supply/hid-*-battery-1/capacity. Not a synth, and
 * nothing here reads the real battery.
 *
 *   screen   the charge being reported, big (red block: not known, the computer's read is stalled), a bar, READS (how many
 *            times the computer has read it: a number that never moves means nothing polls the interface), USB (red: not
 *            configured, blinking green: configured)
 *   serial   CDC at 115200 8N1 (the rate is ignored): a status line every 250 ms, and h help, p print now, n toggle "not
 *            known", c last crash, u UBOOT, r reboot
 *
 * Writes nothing to the flash but through the update entry. Two boots in a row that never reach the main loop's "healthy"
 * point drop into UBOOT, so a bad build can be replaced; the installer replaces it over USB-MIDI like any firmware. */
#include <stdint.h>
#define FELUCCA_HID_BATTERY 1
#define FELUCCA_CDC 1
#define FELUCCA_OTA 1             /* the update entry: the installer can replace this test over USB-MIDI */
#define FELUCCA_ID "FM-1_1300"    /* the identity the installer sees, == the package's (fm1pkg.py --product) */
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_timer.h"
#include "fm1_adc.h"
#include "fm1_lcd.h"
#include "fm1_flash.h"
#include "libc.c"
#include "usb.c"
#include "ota.c"

extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
extern uint32_t _rt_start[], _rt_end[], _rt_load[];   /* code that runs from RAM: the flash driver (fm1_flash.h) */

static volatile uint32_t ms;
static uint32_t boots_ok;
/* volatile (felucca-bsp#17): see examples/hwtest */
static volatile struct { uint32_t magic, pending, failed; } guard __attribute__((section(".noinit")));
void fm1_alnk0_irq(void) {}                     /* isr_alnk0 is linked but no audio runs */

void fm1_timer5_irq(void)                       /* 10 kHz: ms, USB at 2 kHz */
{
    static uint32_t sub, last, acc;
    uint32_t t = fm1_ticks();
    fm1_timer5_ack();
    acc += t - last;
    last = t;
    while (acc >= 1000u * FM1_TICKS_PER_US) {
        acc -= 1000u * FM1_TICKS_PER_US;
        ms++;
    }
    if (++sub == 5u) {
        sub = 0;
        usb_poll();
    }
}
extern void isr_timer5(void);
enum { RED = 0xF800, GRN = 0x07E0, WHT = 0xFFFF, BLK = 0, DIM = 0x2104, GRY = 0x8410, CYN = 0x07FF, YEL = 0xFFE0 };


/* ---- the update (ota.c): the installer's M-UPGRADE session over USB-MIDI ---- */
static uint8_t flash_ok;                        /* the expected flash part: the update may write it */
static uint32_t ota_now_ms(void) { return ms; }
static void ota_idle(void) { fm1_wdt_feed(); }
static int ota_in_area(uint32_t off, uint32_t n) { return FL_IN(off, n, OTA_AREA, OTA_AREA + OTA_AREA_LEN); }
static int ota_erase(uint32_t off)
{
    uint32_t took;
    if (!ota_in_area(off, 0x1000u) || (off & 0xFFFu))
        return -8;
    return fl_erase4k(off, &took);
}
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
    if (!ota_in_area(off, n))
        return -8;
    return fl_write(off, p, n);
}
static int ota_fread(uint32_t off, void *p, uint32_t n)
{
    return fl_read(off, p, n);
}
static void ota_show(uint32_t step, int32_t code)   /* the steps as a bar across the bottom; red on a failure */
{
    fm1_lcd_fill_rect(0, 200, 240, 24, BLK);
    if (step < 9u)
        fm1_lcd_fill_rect(0, 200, (step > 6u ? 6u : step) * 40u, 24, CYN);
    else
        fm1_lcd_fill_rect(0, 200, 240, 24, code == 1 ? GRN : RED);
}
static void ota_commit(const uint8_t *parm)
{
    guard.pending = 0;                          /* an intentional reset, not a failed boot */
    guard.failed = 0;
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_update(parm);
}

/* a fault: red screen, then reset; the record in fm1_crash survives and is shown on the next boot ('c') */
static void fm1_fault(const fm1_crash_t *c)
{
    (void)c;
    fm1_lcd_fill_rect(0, 0, 240, 240, RED);
    fm1_delay_ms(1500);
    fm1_reboot();
}

/* ---- text: a 5 x 7 face of the digits, A-F (hex) and the few letters the labels use; a glyph is seven rows of five bits,
 * the leftmost pixel the highest, drawn as runs of rectangles (the panel driver has nothing but rectangles) ---- */
static const uint8_t FONT[][7] = {
    { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E },   /* 0 */
    { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },   /* 1 */
    { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F },   /* 2 */
    { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E },   /* 3 */
    { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 },   /* 4 */
    { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },   /* 5 */
    { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E },   /* 6 */
    { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },   /* 7 */
    { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },   /* 8 */
    { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C },   /* 9 */
    { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 },   /* A */
    { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E },   /* B */
    { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E },   /* C */
    { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E },   /* D */
    { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F },   /* E */
    { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 },   /* F */
    { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 },   /* P */
    { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 },   /* R */
    { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F },   /* G */
    { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E },   /* S */
    { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 },   /* T */
    { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },   /* U */
    { 0, 0, 0, 0, 0, 0x0C, 0x0C },                   /* . */
    { 0x11, 0x11, 0x11, 0x11, 0x0A, 0x0A, 0x04 },    /* V */
    { 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03 },    /* % */
    { 0, 0, 0, 0, 0, 0, 0 },                         /* blank */
};
static uint32_t glyph(char c)
{
    if (c >= '0' && c <= '9')
        return (uint32_t)(c - '0');
    if (c >= 'A' && c <= 'F')
        return 10u + (uint32_t)(c - 'A');
    switch (c) {
    case 'P': return 16;
    case 'R': return 17;
    case 'G': return 18;
    case 'S': return 19;
    case 'T': return 20;
    case 'U': return 21;
    case '.': return 22;
    case 'V': return 23;
    case '%': return 24;
    }
    return 25;
}
static void text(uint32_t x, uint32_t y, uint32_t sc, const char *s, uint16_t col)
{
    for (; *s; s++, x += 6u * sc) {
        const uint8_t *g = FONT[glyph(*s)];
        uint32_t row, c;
        for (row = 0; row < 7u; row++)
            for (c = 0; c < 5u;) {
                uint32_t run = 0;
                while (c + run < 5u && ((g[row] >> (4u - (c + run))) & 1u))
                    run++;
                if (run) {
                    fm1_lcd_fill_rect(x + c * sc, y + row * sc, run * sc, sc, col);
                    c += run;
                } else
                    c++;
            }
    }
}
static void hex_str(char *b, uint32_t v, uint32_t digits)
{
    while (digits--)
        *b++ = "0123456789ABCDEF"[(v >> (4u * digits)) & 15u];
    *b = 0;
}
static void dec_str(char *b, uint32_t v)
{
    char t[10];
    uint32_t n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n)
        *b++ = t[--n];
    *b = 0;
}

/* ---- layout (240 x 240) ---- */
#define NUM_Y 36u
#define BAR_Y 120u
#define RD_Y 160u
#define USB_Y 198u
#define NONE 0x1000u                            /* nothing drawn yet (the screen was cleared) */
static uint32_t pct_shown, bar_shown, reads_shown, usb_shown;
static uint8_t known = 1;                       /* 0: the charge is "not known" (n) */
static uint32_t knob_pct, knob_avg;

static void draw_static(void)
{
    fm1_lcd_fill_rect(0, 0, 240, 240, BLK);
    text(4, RD_Y, 3, "READS", WHT);
    text(4, USB_Y, 3, "USB", WHT);
    pct_shown = bar_shown = reads_shown = usb_shown = NONE;
}
static void draw_pct(void)                      /* 8-times digits, centred; a red block when not known */
{
    uint32_t v = known ? knob_pct : 101u, w = known ? (knob_pct * 232u / 100u) : 0u;
    char s[6];
    if (v != pct_shown) {
        pct_shown = v;
        fm1_lcd_fill_rect(0, NUM_Y, 240, 56, BLK);
        if (known) {
            uint32_t n = knob_pct > 99u ? 3u : knob_pct > 9u ? 2u : 1u;
            dec_str(s, knob_pct);
            s[n] = '%';
            s[n + 1u] = 0;
            text((240u - (n + 1u) * 48u) / 2u, NUM_Y, 8, s, YEL);
        } else
            fm1_lcd_fill_rect(80, NUM_Y, 80, 56, RED);
    }
    if (w != bar_shown) {                       /* each part once (lit, then the rest dim): no flash on a redraw */
        bar_shown = w;
        if (w)
            fm1_lcd_fill_rect(4, BAR_Y, w, 16, known ? YEL : RED);
        if (w < 232u)
            fm1_lcd_fill_rect(4u + w, BAR_Y, 232u - w, 16, DIM);
    }
}
static void draw_reads(void)
{
    uint32_t r = hid_reads;
    char s[12];
    if (r == reads_shown)
        return;
    reads_shown = r;
    fm1_lcd_fill_rect(100, RD_Y, 136, 21, BLK);
    dec_str(s, r);
    text(100, RD_Y, 3, s, CYN);
}
static void draw_usb(uint32_t now)
{
    uint32_t st = usb.config ? 1u + ((now >> 9) & 1u) : 0u;    /* 0 red: not configured; 1, 2 green and dim: blinking */
    if (st == usb_shown)
        return;
    usb_shown = st;
    fm1_lcd_fill_rect(204, USB_Y - 3u, 28, 28, st == 0u ? RED : st == 1u ? GRN : DIM);
}

/* ---- serial console ---- */
static void put(char c)
{
    if (!cdc.dtr || co_w - co_r >= CO_N)
        return;
    cdc_out[co_w % CO_N] = (uint8_t)c;
    RING_PUBLISH();
    co_w++;
}
static void puts_(const char *s) { while (*s) put(*s++); }
static void putd(const char *k, uint32_t v)
{
    char b[10];
    uint32_t n = 0;
    puts_(k);
    do { b[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n)
        put(b[--n]);
    put(' ');
}
static void puthex(const char *k, uint32_t v)
{
    uint32_t i;
    puts_(k);
    for (i = 8; i--;)
        put("0123456789ABCDEF"[(v >> (4u * i)) & 15u]);
    put(' ');
}
static void puthex2(uint32_t v)
{
    put("0123456789ABCDEF"[(v >> 4) & 15u]);
    put("0123456789ABCDEF"[v & 15u]);
    put(' ');
}

static void status(void)
{
    puts_("hidbattery ");
    putd("ms=", ms);
    putd("knob=", knob_avg);
    putd("pct=", knob_pct);
    putd("known=", known);
    putd("reads=", hid_reads);
    putd("setups=", usb.setups);
    putd("usb_cfg=", usb.config);
    puts_("\r\n");
}
static void report(void)                        /* what the computer reads next */
{
    usb_hid_battery(known ? (int)knob_pct : -1);
}

static void command(char c)
{
    switch (c) {
    case 'h':
        puts_("h help, p print, n toggle not known, c last crash, u UBOOT, r reboot\r\n");
        break;
    case 'p':
        status();
        break;
    case 'n':
        known = !known;
        report();
        puts_(known ? "known\r\n" : "not known: the computer's read is stalled\r\n");
        break;
    case 'c':                                   /* the last crash, if any */
        if (fm1_crash.magic != FM1_CRASH_MAGIC) {
            puts_("no crash on record\r\n");
            break;
        }
        putd("count=", fm1_crash.count); putd("vec=", fm1_crash.vec); putd("up_ms=", fm1_crash.uptime_ms);
        puthex("pc=", fm1_crash.pc); puthex("rets=", fm1_crash.rets); puthex("emu=", fm1_crash.emu);
        puthex("dbg=", fm1_crash.dbg); puthex("sp=", fm1_crash.sp);
        puts_("\r\n");
        break;
    case 'u':
        puts_("UBOOT\r\n");
        fm1_delay_ms(30);
        usb_detach();
        fm1_enter_uboot();
        break;
    case 'r':
        puts_("reboot\r\n");
        fm1_delay_ms(30);
        usb_detach();
        fm1_reboot();
        break;
    }
}

static void app_main(void)
{
    uint32_t last_status = 0, last_knob = 0, knob_acc = 0;
    uint32_t jedec = fl_jedec();
    flash_ok = jedec == 0x856014u || jedec == 0xB36014u;   /* the 1 MiB parts: Puya P25Q80 (stock), UC25HQ80 (newer units) */
    if (flash_ok)
        ota_boot_cleanup();                     /* what an interrupted update left behind */
    fm1_lcd_init();
    draw_static();
    fm1_adc_init();
    usb_start();
    fm1_timer5_start(isr_timer5, 4);
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    fm1_lcd_backlight(1);
    if (fm1_crash.magic == FM1_CRASH_MAGIC)     /* a yellow mark in the corner: the last run crashed ('c' has the details) */
        fm1_lcd_fill_rect(232, 232, 8, 8, YEL);
    for (;;) {
        uint32_t now = ms;
        fm1_wdt_feed();
        usb_retry(now);
        if (usb.uboot_req)                      /* the SysEx soft key */
            command('u');
        ota_service();                          /* the installer's handshake */
        if (usb.ota_req) {                      /* and its update: commits and resets, or comes back */
            usb.ota_req = 0;
            if (flash_ok)
                ota_session();
            draw_static();
        }
        if (!boots_ok && now > 2000u) {         /* it runs: the next boot is not a loop */
            boots_ok = 1;
            guard.pending = 0;
            guard.failed = 0;
        }
        if (now - last_knob >= 20u) {           /* the knob: 50 readings a second, a 4-reading average */
            int32_t k = fm1_adc_read(FM1_ADC_MASTER);
            last_knob = now;
            if (k >= 0) {
                knob_acc = knob_acc ? knob_acc - (knob_acc >> 2) + (uint32_t)k : (uint32_t)k << 2;
                knob_avg = (knob_acc + 2u) >> 2;
                knob_pct = (knob_avg * 100u + 511u) / 1023u;
                if (knob_pct > 100u)
                    knob_pct = 100u;
                report();
            }
        }
        draw_pct();
        draw_reads();
        draw_usb(now);
        while (ci_r != ci_w) {
            char c = (char)cdc_in[ci_r % CI_N];
            ci_r++;
            command(c);
        }
        if (now - last_status >= 250u) {
            last_status = now;
            status();
        }
    }
}

void fm1_cstart(void)
{
    uint32_t *s, *d;
    fm1_time_init();
    fm1_wdt_arm(0x0D);
    if (guard.magic != 0x48575431u || guard.pending > 1u || guard.failed > 1u) {   /* they only ever hold 0 or 1 */
        guard.magic = 0x48575431u;
        guard.failed = 0;
        guard.pending = 0;
    }
    if (guard.pending)
        guard.failed++;
    guard.pending = 1;
    if (guard.failed >= 2u) {
        guard.failed = 0;
        guard.pending = 0;
        fm1_enter_uboot();
    }
    fm1_irq_init();
    for (d = _bss_start; d < _bss_end; d++)
        *d = 0;
    for (s = _data_load, d = _data_start; d < _data_end; s++, d++)
        *d = *s;
    for (s = _rt_load, d = _rt_start; d < _rt_end; s++, d++)    /* the flash driver, run from RAM */
        *d = *s;
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS | FM1_GUARD_PC);
    app_main();
    for (;;)
        ;
}
