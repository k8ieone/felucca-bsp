/* SPDX-License-Identifier: MPL-2.0 */
/* The battery's HID interface (chip/usb.c FELUCCA_HID_BATTERY) against a model of the SIE and of a computer's HID driver.
 * Built once per layout (tests/run_usb_host_tests.sh): TEST_CDC 1 adds the console (tried presented and not), FELUCCA_USB_LAYOUT
 * 1 puts it first, TEST_UAC 1 adds the audio (split into functions, or with TEST_NOSPLIT in one; not with the console: that
 * leaves no IN endpoint for the battery's, an #error).
 * In each: the configuration's descriptors walk (lengths, the total, the interface count, interface numbers once each, the
 * HID interface last, the class descriptor, its one interrupt IN endpoint, as Linux's usbhid wants, and every endpoint of the
 * configuration once; the endpoint set up at SET_CONFIGURATION and its halt clearable), the report descriptor (the
 * bytes the computer asks for, parsed as a computer does: a Consumer Control application collection, which Linux's hid-input
 * needs before it looks at a battery, holding one Feature item, ID 1, Generic Device Controls "Battery Strength", 8 bits,
 * 0..100, and an Input button with its padding (ID 2, never sent), which Linux before 7.1 needs to keep the battery), the
 * class requests (GET_REPORT before the firmware has set a charge, after, at both ends of the range, with a value out of it;
 * the wrong report ID, type, interface; SET_IDLE), and bcdDevice's bit for the build.
 * It does not test the controller (its register sequences are the console's) nor a real computer's driver. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma GCC diagnostic push                        /* (as tests/uac_test.c: the register header casts the chip's 32-bit */
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"   /* addresses to pointers, which a 64-bit host warns about; */
#include "../chip/fm1_usb.h"                       /* the model below replaces every access, none is made) */
#pragma GCC diagnostic pop

#ifndef TEST_CDC
#define TEST_CDC 0
#endif
#ifndef TEST_UAC
#define TEST_UAC 0
#endif

/* ------------------------------------------------------- the SIE model --- */
static uint8_t regs[5][32], common[16], index_reg, last_read;
static uint8_t e0_in[1024];                              /* what EP0 sent back for the last request */
static uint32_t e0_in_len;
static uint32_t ep_enabled;                             /* the endpoints enabled since the last SET_CONFIGURATION (a bit each) */
static uint8_t last_csr0;                               /* the last CSR0 written: 0x48 an ack, 0x60 a stall, 0x0A the end of data */

static void mock_write(uint32_t r, uint32_t v)
{
    if (r == 14)
        index_reg = (uint8_t)(v & 7u);
    else if (r < 16)
        common[r] = (uint8_t)v;
    else if (index_reg == 0 && r == 17) {
        regs[0][17] = 0;                                /* EP0: each request handled at once */
        last_csr0 = (uint8_t)v;
    } else if ((index_reg == 3 || index_reg == 4) && r == 20)
        regs[index_reg][20] = (uint8_t)(v & 0x10u ? 0u : v);
    else
        regs[index_reg][r] = (uint8_t)v;
}
static void mock_rd(uint32_t r) { last_read = (uint8_t)r; }
static uint32_t mock_dt(void) { return last_read < 16 ? common[last_read] : regs[index_reg][last_read]; }
static void mock_buf(uint32_t ep, void *p) { (void)ep, (void)p; }
static void mock_ep4_buf(void *p) { (void)p; }
static void mock_send(uint32_t ep, void *p, uint32_t n) { (void)ep, (void)p, (void)n; }
static void mock_ep4_send(void *p, uint32_t n) { (void)p, (void)n; }
static void mock_ep0_send(void *p, uint32_t n)
{
    assert(e0_in_len + n <= sizeof e0_in);
    memcpy(e0_in + e0_in_len, p, n);
    e0_in_len += n;
}
static void mock_ep0_buf(void *p) { (void)p; }
static void mock_attach(void *p) { (void)p; }
static void mock_nop(void) {}
static void mock_enable(uint32_t m) { ep_enabled |= m; }
static uint32_t mock_one(void) { return 1; }
static uint32_t mock_zero(void) { return 0; }
static void mock_off(void) {}
static void fm1_delay_ms(uint32_t ms) { (void)ms; }

#define fm1_usb_ep_enable mock_enable
#define fm1_usb_ep_txbuf mock_buf
#define fm1_usb_ep_rxbuf mock_buf
#define fm1_usb_ep_send mock_send
#define fm1_usb_ep0_send mock_ep0_send
#define fm1_usb_ep0_buf mock_ep0_buf
#define fm1_usb_ep4_txbuf mock_ep4_buf
#define fm1_usb_ep4_rxbuf mock_ep4_buf
#define fm1_usb_ep4_send mock_ep4_send
#define fm1_usb_rx_sync mock_nop
#define fm1_usb_sie_on mock_one
#define fm1_usb_sie_done mock_one
#define fm1_usb_sie_wr_start mock_write
#define fm1_usb_sie_rd_start mock_rd
#define fm1_usb_sie_data mock_dt
#define fm1_usb_reset mock_nop
#define fm1_usb_off mock_off
#define fm1_usb_attach mock_attach
#define fm1_usb_host_attach mock_attach
#define fm1_usb_line mock_zero
#define fm1_usb_sof_take mock_zero
#define RING_PUBLISH() ((void)0)
#define FELUCCA_HID_BATTERY 1
#define FELUCCA_CDC TEST_CDC
#define FELUCCA_UAC TEST_UAC
#define FELUCCA_UAC_OUT TEST_UAC
#ifdef TEST_NOSPLIT
#define FELUCCA_UAC_SPLIT 0
#else
#define FELUCCA_UAC_SPLIT TEST_UAC
#endif
#define FELUCCA_UAC_48K 0
#define FELUCCA_OTA 0
#define FELUCCA_USB_HOST 0
#define HALF_FRAMES 256u
static uint32_t uac_test_clock(void) { static uint32_t t; return t += 24000u; }
#define FELUCCA_UAC_CLOCK() uac_test_clock()
#include "../chip/usb.c"

/* ------------------------------------------------------------ helpers --- */
static void request(uint8_t rt, uint8_t rq, uint16_t val, uint16_t idx, uint16_t len)   /* one EP0 SETUP, IN data kept */
{
    uint8_t s[8] = {rt, rq, (uint8_t)val, (uint8_t)(val >> 8), (uint8_t)idx, (uint8_t)(idx >> 8), (uint8_t)len,
                    (uint8_t)(len >> 8)};
    uint32_t guard = 0;
    e0_in_len = 0;
    last_csr0 = 0;
    memcpy(ep0buf, s, 8);
    regs[0][17] = 1;                                    /* RxPktRdy */
    common[S_INTRTX1] = 1;
    usb_poll();
    while (usb.e0_tx && guard++ < 16u)                  /* the rest of an IN data stage */
        usb_poll();
    common[S_INTRTX1] = 0;
    assert(!usb.e0_tx);
}
static int acked(void) { return last_csr0 == 0x48 && e0_in_len == 0; }
static int stalled(void) { return last_csr0 == 0x60 && e0_in_len == 0; }

/* a computer's walk of the configuration descriptor */
static void walk_config(void)
{
    uint8_t cfg[1024], seen_if[16] = {0}, ep_used[32] = {0};
    uint32_t total, i, off, n_if = 0, hid_if = 0xFFu, hid_eps = 0, cur_if = 0xFFu, last_if = 0xFFu, hid_seen = 0;
    request(0x80, 6, 0x0200, 0, 9);
    assert(e0_in_len == 9 && e0_in[0] == 9 && e0_in[1] == 2);
    total = e0_in[2] | (uint32_t)e0_in[3] << 8;
    n_if = e0_in[4];
    assert(total <= sizeof cfg);
    request(0x80, 6, 0x0200, 0, (uint16_t)total);
    assert(e0_in_len == total);
    memcpy(cfg, e0_in, total);
    for (off = 9; off < total; off += cfg[off]) {
        uint8_t len = cfg[off], type = cfg[off + 1];
        assert(len >= 2 && off + len <= total);
        if (type == 4) {                                /* interface */
            uint32_t num = cfg[off + 2], alt = cfg[off + 3];
            assert(len == 9 && num < 16u);
            if (!alt) {
                assert(!seen_if[num]);                  /* (once each) */
                seen_if[num] = 1;
                if (num != cur_if)
                    last_if = num;
            }
            cur_if = num;
            if (cfg[off + 5] == 3) {                    /* class HID */
                assert(!hid_seen);
                hid_seen = 1;
                hid_if = num;
                assert(cfg[off + 4] == 1 && cfg[off + 6] == 0 && cfg[off + 7] == 0);   /* one endpoint, no boot protocol */
            }
        } else if (type == 5) {                         /* endpoint */
            uint32_t ep = cfg[off + 2];
            uint32_t idx = (ep & 0x0Fu) | (ep >> 3 & 0x10u);   /* number and direction */
            assert(!ep_used[idx]);                      /* every endpoint of the configuration once */
            ep_used[idx] = 1;
            if (cur_if == hid_if && hid_seen) {         /* the battery's: interrupt IN, the one HID_EP says, polled slowly */
                hid_eps++;
                assert(len == 7 && ep == (0x80u | HID_EP) && cfg[off + 3] == 3 && cfg[off + 4] >= 2 && !cfg[off + 5]);
                assert(cfg[off + 6] >= 1);
            }
        } else if (type == 0x21) {                      /* HID */
            assert(len == 9 && cur_if == hid_if && hid_seen);
            assert(cfg[off + 2] == 0x11 && cfg[off + 3] == 0x01 && cfg[off + 5] == 1 && cfg[off + 6] == 0x22);
            assert((cfg[off + 7] | cfg[off + 8] << 8) == HID_RD_LEN);
        }
    }
    assert(off == total);
    assert(hid_seen && hid_eps == 1);
    for (i = 0; i < n_if; i++)
        assert(seen_if[i]);                             /* the interfaces numbered 0 .. n-1 */
    assert(hid_if == n_if - 1u && last_if == hid_if);   /* the battery is last */
    assert(hid_if == HID_IF);
}

/* the report descriptor, as a computer's parser reads the items */
static void check_report_desc(void)
{
    uint32_t i = 0, page = 0, usage = 0, id = 0, size = 0, count = 0, feature = 0, lmin = 0xFFFFu, lmax = 0, depth = 0;
    uint32_t in_var = 0, in_pad = 0;
    request(0x81, 6, 0x2200, HID_IF, 255);
    assert(e0_in_len == HID_RD_LEN && !memcmp(e0_in, HID_REPORT_DESC, HID_RD_LEN));
    while (i < e0_in_len) {
        uint8_t b = e0_in[i], sz = b & 3u, tag = b & 0xFCu;
        uint32_t v = 0, k;
        assert(sz != 3u && b != 0xFE);                  /* (short items only) */
        assert(i + 1u + sz <= e0_in_len);
        for (k = 0; k < sz; k++)
            v |= (uint32_t)e0_in[i + 1 + k] << (8 * k);
        switch (tag) {
        case 0x04: page = v; break;                     /* usage page */
        case 0x08: usage = v; break;                    /* usage */
        case 0x84: id = v; break;                       /* report ID */
        case 0x74: size = v; break;
        case 0x94: count = v; break;
        case 0x14: lmin = v; break;
        case 0x24: lmax = v; break;
        case 0xB0:                                      /* Feature: the battery's usage, ID 1, 8 bits, 0..100 */
            feature++;
            assert(page == 6 && usage == 0x20 && id == 1 && size == 8 && count == 1 && lmin == 0 && lmax == 100);
            break;
        case 0x80:                                      /* Input: a button Linux maps (before 7.1 it keeps no battery without
                                                         * an input device), and its padding; ID 2, never sent */
            assert(id == 2 && size == 1);
            if (!(v & 1u)) {                            /* data, variable */
                in_var++;
                assert(page == 9 && usage == 1 && count == 1 && lmin == 0 && lmax == 1 && v == 2);
            } else {                                    /* constant */
                in_pad++;
                assert(count == 7 && v == 3);
            }
            break;
        case 0xA0:                                      /* collection: the outer one an application Linux takes as input */
            if (!depth)
                assert(v == 1 && page == 0x0C && usage == 1);
            depth++;
            break;
        case 0xC0: assert(depth); depth--; break;       /* end collection */
        default: assert(0);
        }
        i += 1u + sz;
    }
    assert(depth == 0 && feature == 1 && in_var == 1 && in_pad == 1);
}

/* the endpoint at SET_CONFIGURATION, and its halt */
static void check_endpoint(void)
{
    ep_enabled = 0;
    memset(regs, 0, sizeof regs);
    request(0x00, 9, 1, 0, 0);                          /* SET_CONFIGURATION 1 */
    assert(usb.config == 1u);
    assert(ep_enabled & (1u << HID_EP));                /* enabled, nothing queued: its polls are NAKed */
    assert(regs[HID_EP][S_TXMAXP] == 0xFF && regs[HID_EP][S_TXCSR1] == 0x48 && !(regs[HID_EP][S_TXCSR1] & 1u));
    request(0x02, 1, 0, (uint16_t)(0x80u | HID_EP), 0); /* CLEAR_FEATURE(ENDPOINT_HALT): taken */
    assert(acked());
    request(0x02, 1, 0, 0x85, 0);                       /* an endpoint it has not */
    assert(stalled());
}

int main(void)
{
    static const uint8_t DEV_BCD = 13;
    uint8_t dev[18];
    int p;

    usb_start();
    assert(usb.up);
    request(0x00, 9, 1, 0, 0);                          /* SET_CONFIGURATION 1 */
    assert(usb.config == 1u);
    walk_config();
    check_endpoint();
    check_report_desc();
#if TEST_CDC
    assert(HID_EP == 4u);                               /* beside the console: EP4 */
    usb_cdc_switch(0);                                  /* presented without it: the plain configuration, EP2 */
    usb_start();
    assert(usb.up && !usb_cdc_on && HID_EP == 2u);
    request(0x00, 9, 1, 0, 0);
    walk_config();
    check_endpoint();
    check_report_desc();
    usb_cdc_switch(1);
    usb_start();
    assert(usb.up && usb_cdc_on && HID_EP == 4u);
    request(0x00, 9, 1, 0, 0);
    walk_config();
    check_endpoint();
#else
    assert(HID_EP == 2u);
#endif

    request(0x80, 6, 0x0100, 0, 18);                    /* the device descriptor: bcdDevice says this build has the battery */
    memcpy(dev, e0_in, 18);
    assert(e0_in_len == 18 && (dev[DEV_BCD] & 0x20));

    request(0x81, 6, 0x2100, HID_IF, 9);                /* the class descriptor on its own */
    assert(e0_in_len == 9 && e0_in[1] == 0x21 && e0_in[6] == 0x22);
    request(0x81, 6, 0x2200, HID_IF, 4);                /* the report descriptor, cut to what was asked */
    assert(e0_in_len == 4 && !memcmp(e0_in, HID_REPORT_DESC, 4));
    request(0x81, 6, 0x2200, HID_IF + 1, 64);           /* not our interface */
    assert(stalled());
    request(0x81, 6, 0x2300, HID_IF, 64);               /* no physical descriptors */
    assert(stalled());

    /* no charge set yet: the computer's read is stalled, it shows nothing rather than 0 % */
    request(0xA1, 1, 0x0301, HID_IF, 2);
    assert(stalled() && hid_reads == 0);
    usb_hid_battery(55);
    request(0xA1, 1, 0x0301, HID_IF, 2);
    assert(e0_in_len == 2 && e0_in[0] == 1 && e0_in[1] == 55 && last_csr0 == 0x0A && hid_reads == 1);
    request(0xA1, 1, 0x0301, HID_IF, 8);                /* a longer read: the report's two bytes, a short packet ends it */
    assert(e0_in_len == 2 && e0_in[1] == 55);
    request(0xA1, 1, 0x0301, HID_IF, 1);                /* cut short */
    assert(e0_in_len == 1 && e0_in[0] == 1);
    for (p = 0; p <= 100; p++) {                        /* every value, as set */
        usb_hid_battery(p);
        request(0xA1, 1, 0x0301, HID_IF, 2);
        assert(e0_in_len == 2 && e0_in[0] == 1 && e0_in[1] == p);
    }
    usb_hid_battery(101);                               /* out of range: not known */
    request(0xA1, 1, 0x0301, HID_IF, 2);
    assert(stalled());
    usb_hid_battery(-1);
    request(0xA1, 1, 0x0301, HID_IF, 2);
    assert(stalled());
    usb_hid_battery(80);
    request(0xA1, 1, 0x0302, HID_IF, 2);                /* another ID */
    assert(stalled());
    request(0xA1, 1, 0x0101, HID_IF, 2);                /* an Input report: none is held (the driver asks at start-up) */
    assert(stalled());
    request(0xA1, 1, 0x0102, HID_IF, 2);
    assert(stalled());
    request(0xA1, 1, 0x0301, HID_IF + 1, 2);            /* another interface */
    assert(stalled());
    request(0xA1, 1, 0x0301, 0, 2);
    assert(stalled());
    assert(hid_reads == 1 + 1 + 1 + 101);               /* (only the answered reads count: the stalled ones did not) */
    request(0xA1, 2, 0, HID_IF, 1);                     /* GET_IDLE, GET_PROTOCOL, SET_REPORT: not taken */
    assert(stalled());
    request(0xA1, 3, 0, HID_IF, 1);
    assert(stalled());
    request(0x21, 9, 0x0301, HID_IF, 0);
    assert(stalled());

    request(0x21, 0x0A, 0, HID_IF, 0);                  /* SET_IDLE: taken */
    assert(acked());
    request(0x21, 0x0A, 0, HID_IF + 1, 0);
    assert(stalled());

    /* a bus reset and a new configuration: the charge is still there */
    request(0x00, 9, 1, 0, 0);
    request(0xA1, 1, 0x0301, HID_IF, 2);
    assert(e0_in_len == 2 && e0_in[1] == 80);

    printf("hid_test: ok\n");
    return 0;
}
