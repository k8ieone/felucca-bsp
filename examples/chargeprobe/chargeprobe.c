/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments (the boot guard, the update entry and the
 * serial console are examples/hwtest's) */
/* The charger probe for the FM-1: it only reads, and shows what the chip can tell about USB power or the charger on this unit
 * (felucca-bsp and fm1-base's plat_battery_charging took three of the power registers, from the AC79 SDK's p33.h, as the charger's
 * state; on the first unit they stayed 0). A second place to look came from the reverse engineering of the stock firmware
 * (github.com/AL-255/FM-1-RE, docs/io/07-input.md): about every 512 ms it sets pin 149 (USB D-) as an input and reads bit 1
 * of 0x51004 (USB_IO_CON1: the pin's level), and keeps the result as a "charger / USB present" flag. Not verified; this probe shows
 * that register, and the USB lines' own levels, while it runs as a USB device (it does not switch the pin to a plain input as the
 * stock firmware does).
 *
 *   screen   five rows, each a register as eight cells, bit 7 at the left, lit = 1, and its value in hex at the right:
 *              A1  P3_LDO5V_CON  bit 5 (cyan) LDO5V_DET: 5 V on the chip's supply pin
 *              1A  P3_CHG_CON0   bit 0 (yellow) CHARGE_EN: the chip's own charger is on
 *              19  P3_CHG_READ   bit 0 (green) the charge-full flag
 *              I1  0x51004       USB_IO_CON1, its low byte; bit 1 (cyan) is the pin D-'s level, the flag the stock firmware reads
 *              SE  0x11800 >> 16 USB_CON0 bits 17 and 16: the single-ended levels of D+ (bit 1) and D- (bit 0)
 *            BATT the battery's ADC reading (PB1's divider, counts of 1023, a 16-reading average), the volts it
 *                 estimates (cyan, 6.61 mV a count, from the whole count as fm1-base's plat_battery_mv) and a bar
 *            USB  red: not configured, blinking green: a computer has configured the device; beside it the charge in
 *                 per cent (yellow) from a lithium-polymer cell's curve at rest, 0 % at the ADC's floor, 522 counts (3.45 V)
 *            bottom left, small: the flash chip's JEDEC id (856014 older units, B36014 newer)
 *   serial   CDC at 115200 8N1 (the rate is ignored): a status line every 250 ms, and h help, p print now, d dump all 256
 *            P33 registers, c last crash, u UBOOT, r reboot. The battery on it: batt= the rounded average, cnt= the same with
 *            its fraction (624.5; the filter's accumulator / 256), mv= the volts from the whole count (the screen's), mv_frac=
 *            from the fraction (diagnostic), raw_lo= / raw_hi= the lowest and highest raw reading of the last second. The
 *            USB lines: io0= 0x51000, io1= 0x51004, line= the D+/D- levels (bit 1, bit 0), ana6= P3_ANA_CON6 (always reads, the low 3
 *            bits 011 under M-VAVE's bootloader: zeros there mean the P33 reads fail)
 *
 * Nothing is written to the power registers or to the USB pins' registers beyond what the USB device does for itself; the image
 * reads, draws and sits behind the update entry. Two boots in a row that never reach the main loop's "healthy" point drop into
 * UBOOT, so a bad build can be replaced; the installer (tools/fm1_install.py, or a web installer) replaces it over USB-MIDI like
 * any firmware. */
#include <stdint.h>
#define FELUCCA_CDC 1
#define FELUCCA_OTA 1             /* the update entry: the installer can replace the probe over USB-MIDI */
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
static uint32_t jedec;                          /* the flash chip's id */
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
    { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E },    /* I */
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
    case 'I': return 25;
    }
    return 26;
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

/* ---- the registers: read four times a second (the power block's with interrupts off: the P33 bus is shared) ---- */
#define NREG 5
#define IO_CON0 (*(volatile uint32_t *)(uintptr_t)0x51000u)   /* USB_IO_CON0 (the USB device writes it) */
#define IO_CON1 (*(volatile uint32_t *)(uintptr_t)0x51004u)   /* USB_IO_CON1: what the stock firmware reads bit 1 of */
static const uint8_t REG_ADDR[3] = { 0xA1, 0x1A, 0x19 };      /* P3_LDO5V_CON, P3_CHG_CON0, P3_CHG_READ */
static const uint8_t REG_BIT[NREG] = { 5, 0, 0, 1, 8 };       /* the bit the SDK reads, or the stock firmware (8: none) */
static const uint16_t REG_COL[NREG] = { CYN, YEL, GRN, CYN, WHT };
static const char *const REG_NAME[NREG] = { "A1", "1A", "19", "I1", "SE" };
static uint8_t reg_val[NREG], ana6;
static uint32_t io0, io1, line;
static void regs_poll(void)
{
    uint32_t i;
    fm1_irq_off();
    for (i = 0; i < 3u; i++)
        reg_val[i] = fm1_p33_read(REG_ADDR[i]);
    ana6 = fm1_p33_read(0x06);
    fm1_irq_on();
    io0 = IO_CON0;
    io1 = IO_CON1;
    line = fm1_usb_line();
    reg_val[3] = (uint8_t)io1;
    reg_val[4] = (uint8_t)line;
}

/* ---- layout (240 x 240) ---- */
#define REG_Y(r) (4u + (r) * 30u)
#define CELL_X 46u
#define CELL_W 16u
#define CELL_H 24u
#define HEX_X 196u
#define BAT_Y 156u
#define BAR_Y 182u
#define USB_Y 198u
#define NONE 0x1000u                            /* nothing drawn yet (the screen was cleared) */
static uint32_t reg_shown[NREG], batt_shown, bar_shown, usb_shown, mv_shown, pct_shown;

/* the cell's volts and charge from the counts: 6.61 mV a count (a meter on one unit: 3.649 V at 552 counts, 3.726 V at 563,
 * both with the divider near 1:2 on a 3.3 V reference; down to 3.45 V, below which the count stays at 522), and a single lithium-polymer cell's curve at rest (the same as
 * fm1-base's device/batt_volts.h). An estimate: the scale is from one unit, and 100 % starts at 4.15 V (628 counts), where this unit's
 * charger leaves the cell (631 counts charging, 629 unplugged; the cell's own voltage there is not measured above 4.144 V, at 627 counts). */
#define UV_PER_COUNT 6610u
static uint32_t cell_mv(uint32_t counts) { return (counts * UV_PER_COUNT + 500u) / 1000u; }
/* from the average's accumulator, 256 times the average (acc / 256 counts): a fraction of a count, 1 mV steps instead of 6.6.
 * 256 and not fm1-base's 16: with 4 fractional bits the update acc - (acc >> 4) + b stops moving as soon as acc >> 4 equals b, up to
 * 15/16 of a count high after the input has dropped (601 -> 600 rests at 600.94: the display says 601 for good); with 8 the stall is
 * 15/256 of a count */
static uint32_t cell_mv16(uint32_t acc) { return (acc * UV_PER_COUNT + 128000u) / 256000u; }
static uint32_t cell_pct(uint32_t mv)           /* 0 % is the ADC's floor, 522 counts (3450 mV); not where the cell is empty */
{
    static const uint16_t CURVE[8][2] = { { 3450, 0 }, { 3600, 20 }, { 3700, 35 }, { 3800, 50 }, { 3900, 65 },
                                          { 4000, 80 }, { 4100, 90 }, { 4150, 100 } };
    uint32_t i;
    if (mv <= CURVE[0][0])
        return 0;
    for (i = 1; i < 8u; i++)
        if (mv < CURVE[i][0])
            return CURVE[i - 1][1] + (mv - CURVE[i - 1][0]) * (CURVE[i][1] - CURVE[i - 1][1]) / (CURVE[i][0] - CURVE[i - 1][0]);
    return 100;
}

static void draw_static(void)
{
    uint32_t r;
    char b[8];
    fm1_lcd_fill_rect(0, 0, 240, 240, BLK);
    for (r = 0; r < NREG; r++) {
        text(4, REG_Y(r) + 2u, 3, REG_NAME[r], WHT);
        reg_shown[r] = NONE;
    }
    text(4, BAT_Y, 3, "BATT", WHT);
    text(4, USB_Y, 3, "USB", WHT);
    hex_str(b, jedec, 6);
    text(4, 226, 2, b, GRY);
    batt_shown = bar_shown = usb_shown = mv_shown = pct_shown = NONE;
}
static void draw_reg(uint32_t r)
{
    uint32_t v = reg_val[r], d = reg_shown[r] == NONE ? 0xFFu : reg_shown[r] ^ v, b;
    char s[4];
    if (!d && reg_shown[r] != NONE)
        return;
    for (b = 0; b < 8u; b++)
        if (d & (1u << b))
            fm1_lcd_fill_rect(CELL_X + (7u - b) * (CELL_W + 2u), REG_Y(r), CELL_W, CELL_H,
                              !((v >> b) & 1u) ? DIM : b == REG_BIT[r] ? REG_COL[r] : WHT);
    if (d) {
        fm1_lcd_fill_rect(HEX_X, REG_Y(r) + 2u, 40, 21, BLK);
        hex_str(s, v, 2);
        text(HEX_X, REG_Y(r) + 2u, 3, s, WHT);
    }
    reg_shown[r] = v;
}
static void draw_batt(uint32_t v)               /* the average, counts of 1023: a number and a bar; the volts from the whole count */
{
    uint32_t w = v * 232u / 1023u;
    char s[6];
    if (v != batt_shown) {
        batt_shown = v;
        fm1_lcd_fill_rect(92, BAT_Y, 56, 21, BLK);
        dec_str(s, v);
        text(92, BAT_Y, 3, s, GRN);
    }
    if (v && cell_mv(v) != mv_shown) {            /* the estimated volts, 3.726V, beside the counts, as fm1-base's plat_battery_mv */
        uint32_t mv = cell_mv(v), p = cell_pct(mv);
        char t[8];
        mv_shown = mv;
        fm1_lcd_fill_rect(150, BAT_Y + 7u, 86, 14, BLK);
        t[0] = (char)('0' + mv / 1000u); t[1] = '.'; t[2] = (char)('0' + mv / 100u % 10u);
        t[3] = (char)('0' + mv / 10u % 10u); t[4] = (char)('0' + mv % 10u); t[5] = 'V'; t[6] = 0;
        text(150, BAT_Y + 7u, 2, t, CYN);
        if (p != pct_shown) {
            pct_shown = p;
            fm1_lcd_fill_rect(92, USB_Y, 100, 21, BLK);
            dec_str(t, p);
            t[p > 99u ? 3 : p > 9u ? 2 : 1] = '%';
            t[p > 99u ? 4 : p > 9u ? 3 : 2] = 0;
            text(92, USB_Y, 3, t, YEL);
        }
    }
    if (w != bar_shown) {                       /* each part once (lit, then the rest dim): no flash on a redraw */
        bar_shown = w;
        if (w)
            fm1_lcd_fill_rect(4, BAR_Y, w, 10, GRN);
        if (w < 232u)
            fm1_lcd_fill_rect(4u + w, BAR_Y, 232u - w, 10, DIM);
    }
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

static uint32_t batt_avg, batt_acc;              /* the average, rounded; its accumulator (256 times it) */
static uint32_t raw_lo, raw_hi, raw_min = 0xFFFFu, raw_max, raw_n;   /* the raw readings' lowest and highest, the last whole second */
static void putf1(const char *k, uint32_t acc)  /* acc / 256 with one decimal (tenths, truncated) */
{
    uint32_t t = acc * 10u / 256u;
    char b[12];
    uint32_t n = 0;
    puts_(k);
    dec_str(b, t / 10u);
    while (b[n])
        put(b[n++]);
    put('.');
    put((char)('0' + t % 10u));
    put(' ');
}
static void status(void)
{
    puts_("chargeprobe ");
    putd("ms=", ms);
    putd("batt=", batt_avg);
    putf1("cnt=", batt_acc);                    /* the average with its fraction: 624.5 */
    putd("acc=", batt_acc);
    putd("mv=", batt_avg ? cell_mv(batt_avg) : 0);                    /* from the whole count: the screen's, fm1-base's plat_battery_mv */
    putd("mv_frac=", batt_acc ? cell_mv16(batt_acc) : 0);             /* from the fraction (diagnostic, not on the screen) */
    putd("pct=", batt_avg ? cell_pct(cell_mv(batt_avg)) : 0);
    putd("raw_lo=", raw_lo);                    /* the raw readings of the last whole second: do they flicker between two counts? */
    putd("raw_hi=", raw_hi);
    puthex("ldo5v=", reg_val[0]); puthex("chgcon=", reg_val[1]); puthex("chgread=", reg_val[2]); puthex("ana6=", ana6);
    puthex("io0=", io0); puthex("io1=", io1); putd("line=", line);        /* the USB pins: 0x51000, 0x51004, D+ (2) and D- (1) levels */
    putd("p33err=", fm1_p33_timeouts);
    putd("usb_cfg=", usb.config);
    puthex("jedec=", jedec);
    puts_("\r\n");
}
static void p33_dump(void)                      /* every register of the chip's power block, read only: 16 a line */
{
    uint32_t a, i;
    uint8_t v[256];
    fm1_irq_off();
    for (a = 0; a < 256u; a++)
        v[a] = fm1_p33_read(a);
    fm1_irq_on();
    for (a = 0; a < 256u; a += 16u) {
        puthex2(a);
        puts_(": ");
        for (i = 0; i < 16u; i++)
            puthex2(v[a + i]);
        puts_("\r\n");
    }
    putd("p33err=", fm1_p33_timeouts);
    puts_("\r\n");
}

static void command(char c)
{
    switch (c) {
    case 'h':
        puts_("h help, p print, d dump the power registers, c last crash, u UBOOT, r reboot\r\n");
        break;
    case 'p':
        status();
        break;
    case 'd':
        p33_dump();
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
    uint32_t i, last_status = 0, last_bar = 0, last_regs = 0;
    jedec = fl_jedec();
    flash_ok = jedec == 0x856014u || jedec == 0xB36014u;   /* the 1 MiB parts: Puya P25Q80 (stock), UC25HQ80 (newer units) */
    if (flash_ok)
        ota_boot_cleanup();                     /* what an interrupted update left behind */
    fm1_lcd_init();
    regs_poll();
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
        if (now - last_bar >= 100u) {           /* the battery: ten readings a second, a 16-reading average (as fm1-base's, but with 8 fractional bits) */
            int32_t b = fm1_adc_read(FM1_ADC_BATT);
            last_bar = now;
            if (b > 0) {
                batt_acc = batt_acc ? batt_acc - (batt_acc >> 4) + ((uint32_t)b << 4) : (uint32_t)b << 8;
                batt_avg = (batt_acc + 128u) >> 8;
                if ((uint32_t)b < raw_min)
                    raw_min = (uint32_t)b;
                if ((uint32_t)b > raw_max)
                    raw_max = (uint32_t)b;
                if (++raw_n >= 10u) {           /* a whole second: published, started again */
                    raw_lo = raw_min;
                    raw_hi = raw_max;
                    raw_min = 0xFFFFu;
                    raw_max = 0;
                    raw_n = 0;
                }
            }
        }
        if (now - last_regs >= 250u) {
            last_regs = now;
            regs_poll();
        }
        for (i = 0; i < NREG; i++)
            draw_reg(i);
        draw_batt(batt_avg);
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
