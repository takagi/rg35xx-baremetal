/* The core: finds the screen, turns on the caches and the other cores, reads the buttons, lists the apps in the
   pack, runs the MENU button's menu, and loads and drives whichever app is chosen through the interface in core.h. */
#include "build_id.h"   /* BUILD_ID, written by build.sh */
#include "core.h"
#include "cache.h"
#include "smp.h"
#include "menu.h"
#include "text.h"
#include "pmu.h"
#include "audio.h"
#include "volume.h"
#include "sd.h"

#ifndef SMP_CORES
#define SMP_CORES 4
#endif

typedef unsigned int uint32_t;
typedef unsigned char uint8_t;
typedef unsigned long uint64_t;

#define FB_WIDTH  640
#define FB_HEIGHT 480

#define UART_RBR  (*(volatile uint8_t*)0x05000000UL)
#define UART_THR  (*(volatile uint8_t*)0x05000000UL)
#define UART_LSR  (*(volatile uint8_t*)0x05000014UL)
#define UART_USR  (*(volatile uint32_t*)0x0500007CUL)
#define LSR_DR    0x01
#define USR_TFNF  0x02

#define PIO_BASE  0x0300B000UL
#define PA_CFG0   (*(volatile uint32_t*)(PIO_BASE + 0x00))
#define PA_CFG1   (*(volatile uint32_t*)(PIO_BASE + 0x04))
#define PA_DAT    (*(volatile uint32_t*)(PIO_BASE + 0x10))
#define PE_CFG0   (*(volatile uint32_t*)(PIO_BASE + 0x90))
#define PE_DAT    (*(volatile uint32_t*)(PIO_BASE + 0xA0))

#define WDT_BASE  0x030090A0UL
#define WDT_CTRL  (*(volatile uint32_t*)(WDT_BASE + 0x10))
#define WDT_CFG   (*(volatile uint32_t*)(WDT_BASE + 0x14))
#define WDT_MODE  (*(volatile uint32_t*)(WDT_BASE + 0x18))

#define MRS(reg) ({ uint64_t _v; __asm__ volatile("mrs %0, " #reg : "=r"(_v)); _v; })
#define ISB() __asm__ volatile("isb" ::: "memory")

static void soft_reset(void) {
    WDT_CFG = 1;
    WDT_MODE = (0u << 4) | 1u;
    WDT_CTRL = (0xA57u << 1) | 1u;
    while (1) { }
}

/* ---------- UART ---------- */

/* Output goes into a ring buffer that uart_drain() moves into the UART's TX FIFO without waiting, once per frame.
   Writing straight to the UART stalled every report for ~35ms at 115200 baud, a visible hitch. */
#define OUT_SIZE 4096
static char out_buf[OUT_SIZE];
static unsigned int out_head, out_tail;

static void putchar_(char c) {
    unsigned int next = (out_head + 1) % OUT_SIZE;
    if (next == out_tail) return;  /* full: drop rather than stall */
    out_buf[out_head] = c;
    out_head = next;
}

static void uart_drain(void) {
    while (out_tail != out_head && (UART_USR & USR_TFNF)) {
        UART_THR = (uint8_t)out_buf[out_tail];
        out_tail = (out_tail + 1) % OUT_SIZE;
    }
}

static void print(const char *s) {
    while (*s) putchar_(*s++);
}

static void putdec(uint64_t v) {
    char buf[21];
    int n = 0;
    do { buf[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) putchar_(buf[--n]);
}

static void putsdec(long v) {
    if (v < 0) { putchar_('-'); v = -v; }
    putdec((uint64_t)v);
}

static void puthex(uint64_t v, int digits) {
    for (int k = digits - 1; k >= 0; k--)
        putchar_("0123456789abcdef"[(v >> (4 * k)) & 0xF]);
}

static void print_smp_status(int cores, const struct smp_status *st) {
    print("psci version 0x"); puthex((uint64_t)st->psci_version, 8); print("\r\n");
    for (int n = 0; n < SMP_CORES && n < SMP_MAX_CORES; n++) {
        print("core "); putdec(n);
        if (n > 0) { print(": cpu_on "); putsdec(st->cpu_on[n]); print(","); }
        if (st->entry_el[n]) { print(" up, entered at EL"); putdec(st->entry_el[n]); }
        else print(" not up");
        print("\r\n");
    }
    print("running on "); putdec(cores); print(" core(s)\r\n");
}

/* ---------- timer ---------- */

static uint64_t ticks(void) {
    ISB();
    return MRS(cntvct_el0);
}

static uint64_t timer_freq;

/* "label: 26.86 ms/frame (37.2 fps)" for dt ticks over frames frames */
static void print_rate(const char *label, uint64_t dt, unsigned int frames) {
    uint64_t us = dt * 1000000UL / timer_freq / frames;
    print(label); print(": ");
    putdec(us / 1000); print(".");
    putdec((us % 1000) / 100); putdec((us % 100) / 10);
    print(" ms/frame (");
    putdec(timer_freq * 10UL * frames / dt / 10); print(".");
    putdec(timer_freq * 10UL * frames / dt % 10);
    print(" fps)");
}

/* ---------- screen ---------- */

/* Where the display reads from. It is wherever the vendor U-Boot put its boot logo, which moves when U-Boot's
   heap use changes, so main() reads it from U-Boot's device tree (find_fb). FB_DEFAULT is the address found
   by filling memory with one colour, used if no tree has it. */
#define FB_DEFAULT 0x7bf1d4c0UL
static uint64_t fb_base = FB_DEFAULT;
#define FB_ADDR ((volatile uint32_t*)fb_base)

/* U-Boot's display driver records the boot logo's buffer in the display node of its own device tree, as
   boot_fb0 = "7bf23940,280,1e0,20,a00,0,0,280,1e0" (address, width, height, bits per pixel, bytes per line, crop).
   The tree it passes to the kernel (x0) gets a copy only on some boot paths, so if that one has none, look for
   U-Boot's tree near the top of DRAM, where U-Boot relocated itself. Reading the display engine's registers
   instead hung the bus. */
#define FDT_MAGIC      0xd00dfeedu
#define FDT_BEGIN_NODE 1
#define FDT_END_NODE   2
#define FDT_PROP       3
#define FDT_NOP        4

static uint32_t be32(const volatile uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static int str_eq(const volatile char *a, const char *b) {
    while (*b && *a == *b) { a++; b++; }
    return *a == 0 && *b == 0;
}

/* the value of the first property called name in the flattened tree at fdt, or 0 */
static const volatile uint8_t *fdt_prop(uint64_t fdt, const char *name, uint32_t *len) {
    if (fdt < 0x40000000UL || fdt >= 0x80000000UL || (fdt & 3)) return 0;
    const volatile uint8_t *h = (const volatile uint8_t *)fdt;
    if (be32(h) != FDT_MAGIC) return 0;
    uint32_t size = be32(h + 4);
    if (size > 0x400000) return 0;
    const volatile uint8_t *p = h + be32(h + 8), *end = h + size;
    const volatile char *strings = (const volatile char *)(h + be32(h + 12));
    while (p + 4 <= end) {
        uint32_t tok = be32(p);
        p += 4;
        if (tok == FDT_BEGIN_NODE) {
            while (p < end && *p) p++;
            p = (const volatile uint8_t *)(((uint64_t)p + 4) & ~3UL);   /* past the name's NUL, aligned */
        } else if (tok == FDT_PROP) {
            uint32_t n = be32(p), nameoff = be32(p + 4);
            if (str_eq(strings + nameoff, name)) {
                *len = n;
                return p + 8;
            }
            p += 8 + ((n + 3) & ~3U);
        } else if (tok != FDT_END_NODE && tok != FDT_NOP) {
            break;   /* FDT_END or garbage */
        }
    }
    return 0;
}

/* the address at the start of boot_fb0, or 0 */
static uint64_t fb_in_fdt(uint64_t fdt) {
    uint32_t len = 0;
    const volatile uint8_t *v = fdt_prop(fdt, "boot_fb0", &len);
    uint64_t a = 0;
    for (uint32_t k = 0; v && k < len && v[k] != ',' && v[k]; k++) {
        uint8_t c = v[k];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        a = a * 16 + (uint64_t)d;
    }
    return a;
}

/* where the logo buffer is, and which tree said so */
static uint64_t find_fb(uint64_t fdt, uint64_t *from) {
    uint64_t fb = fb_in_fdt(fdt);
    *from = fdt;
    for (uint64_t a = 0x7b000000UL; !fb && a < 0x7c000000UL; a += 4)
        if (*(volatile uint32_t *)a == 0xedfe0dd0u) {   /* FDT_MAGIC as stored, big endian */
            fb = fb_in_fdt(a);
            *from = a;
        }
    return fb;
}

/* draw_rows for the apps: each core fills its band of rows into its own buffer and copies them to the screen,
   which is mapped uncached, a whole row at a time */
static uint32_t row_bufs[CORE_MAX_PARTS][FB_WIDTH] __attribute__((aligned(64)));
static void (*row_fn)(int y, unsigned int *out, int part);

static void draw_job(int part, int nparts) {
    uint32_t *row = row_bufs[part];
    for (int y = FB_HEIGHT * part / nparts; y < FB_HEIGHT * (part + 1) / nparts; y++) {
        row_fn(y, row, part);
        volatile uint32_t *fb = FB_ADDR + y * FB_WIDTH;
        for (int x = 0; x < FB_WIDTH; x++)
            fb[x] = row[x];
    }
}

static void draw_rows(void (*row)(int y, unsigned int *out, int part)) {
    row_fn = row;
    smp_run(draw_job);
}

/* ---------- buttons ---------- */

/* pins, all pulled low when pressed: PA0-12 are A, B, Y, X, Start, Select, Up, R2, Left, Right, L1, L2, R1;
   PE0 is Down and PE3 Menu */
static void buttons_init(void) {
    PA_CFG0 = 0x00000000;                 /* PA0-7 input */
    PA_CFG1 = PA_CFG1 & 0xFFF00000;       /* PA8-12 input, the rest left alone */
    PE_CFG0 = PE_CFG0 & 0xFFFF0000;       /* PE0-3 input: Down, Vol+, Vol-, MENU */
}

static uint32_t buttons(void) {
    static const uint32_t pa[13] = {
        BTN_A, BTN_B, BTN_Y, BTN_X, BTN_START, BTN_SELECT, BTN_UP, BTN_R2, BTN_LEFT, BTN_RIGHT, BTN_L1, BTN_L2, BTN_R1,
    };
    uint32_t a = ~PA_DAT, e = ~PE_DAT, held = 0;
    for (int k = 0; k < 13; k++)
        if (a & (1u << k)) held |= pa[k];
    if (e & (1u << 0)) held |= BTN_DOWN;
    if (e & (1u << 3)) held |= BTN_MENU;
    return held;
}

/* the side buttons, which the core keeps for the volume (volume.c) */
static unsigned vol_buttons(void) {
    uint32_t e = ~PE_DAT;
    return ((e & (1u << 1)) ? VOL_UP : 0) | ((e & (1u << 2)) ? VOL_DOWN : 0);
}

/* ---------- the speaker amp's power ---------- */

/* The stock U-Boot leaves the amp's power, the PMIC's CLDO1, on but at 1.8 V; at that the amp's sound dies away
   in a few seconds. Mainline Linux has it at 3.3 V (vcc-spkr-amp), as here. */
static void speaker_power(void) {
    int was = pmu_read(PMU_CLDO1_VOLT);
    print("speaker amp power (CLDO1): ");
    if (was < 0) { print("PMIC not answering\r\n"); return; }
    if (was != 0x1c) pmu_write(PMU_CLDO1_VOLT, 0x1c);
    int now = pmu_read(PMU_CLDO1_VOLT);
    putdec(500 + 100 * (uint64_t)was); print(" mV");
    if (now != was) { print(" -> "); putdec(500 + 100 * (uint64_t)(now < 0 ? 0 : now)); print(" mV"); }
    print("\r\n");
}

/* ---------- the app pack ---------- */

/* build.sh puts the apps at 0x1480000 in the boot partition, which `sunxi_flash read 45000000 boot 3000000`
   leaves here: a table of contents, then the app images it points to (offsets from PACK_ADDR). Each entry carries
   a checksum, so an app that bootcmd did not read in full (an older bootcmd reading less) is skipped, not run. */
#define PACK_ADDR  0x46480000UL
#define PACK_END   0x48000000UL
#define PACK_MAGIC 0x4b504752u   /* "RGPK" */
#define MAX_APPS   32

#define PACK_VERSION 2
struct pack {
    uint32_t magic, version, count, reserved;
    struct { uint32_t offset, size, sum, reserved; } apps[];
};

/* the 32-bit sum of the image's little-endian words, the last one padded with zeros as in the pack */
static uint32_t image_sum(const uint8_t *image, uint32_t size) {
    const uint32_t *w = (const uint32_t *)image;
    uint32_t sum = 0;
    for (uint32_t n = 0; n < (size + 3) / 4; n++) sum += w[n];
    return sum;
}

static struct slot {
    const uint8_t *image;        /* in the pack */
    uint32_t size;
    const struct app_header *header;
    const char *name;            /* read from the pack copy, so the menu needs nothing loaded */
} slots[MAX_APPS];
static int napps;

/* p is an address at APP_BASE inside the slot's image: where that byte is in the pack, or 0 if outside */
static const void *in_pack(const struct slot *s, const void *p) {
    uint64_t a = (uint64_t)p;
    if (a < APP_BASE || a >= APP_BASE + s->size) return 0;
    return s->image + (a - APP_BASE);
}

static void scan_pack(void) {
    const struct pack *pk = (const struct pack *)PACK_ADDR;
    if (pk->magic != PACK_MAGIC || pk->version != PACK_VERSION) {
        print("no app pack (version 2) at 0x46480000\r\n");
        return;
    }
    for (uint32_t k = 0; k < pk->count && napps < MAX_APPS; k++) {
        struct slot *s = &slots[napps];
        uint64_t start = PACK_ADDR + pk->apps[k].offset;
        s->image = (const uint8_t *)start;
        s->size = pk->apps[k].size;
        const struct app_header *h = (const struct app_header *)s->image;
        const struct app *a = 0;
        if (start + s->size > PACK_END || s->size < sizeof *h || image_sum(s->image, s->size) != pk->apps[k].sum ||
            h->magic != APP_MAGIC || h->abi != CORE_ABI ||
            (uint64_t)h->bss_start < APP_BASE || (uint64_t)h->bss_end > APP_LIMIT ||
            !(a = in_pack(s, h->app)) || !in_pack(s, a->name)) {
            print("app "); putdec(k); print(" in the pack is not usable, skipped\r\n");
            continue;
        }
        s->header = h;
        s->name = in_pack(s, a->name);
        print("app "); putdec(napps); print(": "); print(s->name);
        print(", "); putdec(s->size); print(" bytes\r\n");
        napps++;
    }
}

/* copies slot k to APP_BASE, clears its bss and makes its code runnable; returns its struct app */
static const struct app *load_app(int k) {
    const struct slot *s = &slots[k];
    audio_stop_all();
    uint64_t *dst = (uint64_t *)APP_BASE;
    const uint64_t *src = (const uint64_t *)s->image;
    for (uint32_t n = 0; n < (s->size + 7) / 8; n++) dst[n] = src[n];
    for (char *p = s->header->bss_start; p < s->header->bss_end; p++) *p = 0;
    sync_code((const void *)APP_BASE, s->size);
    return ((const struct app_header *)APP_BASE)->app;
}

/* with nothing to run, say so on the screen and wait for a reset from the UART */
static void no_apps(void) {
    static const char msg[] = "NO APPS IN THE BOOT PARTITION";
    for (int k = 0; k < FB_WIDTH * FB_HEIGHT; k++) FB_ADDR[k] = 0xff000000u;
    for (int k = 0; msg[k]; k++)
        text_char(FB_ADDR, FB_WIDTH, 32 + 18 * k, 224, (unsigned char)msg[k], 0xffffffffu, 0xff000000u, 2, 1);
    while (1) {
        uart_drain();
        if (UART_LSR & LSR_DR) soft_reset();
    }
}

/* ---------- the loop ---------- */

/* what the apps get; filled in by main() once the screen and the timer are known */
static struct core core;

void main(uint64_t fdt) {
    uint64_t from = 0;
    uint64_t fb = find_fb(fdt, &from);
    /* only trust it if it is in DRAM and the whole screen fits */
    if (fb >= 0x40000000UL && fb + FB_WIDTH * FB_HEIGHT * 4UL <= 0x80000000UL && !(fb & 3)) fb_base = fb;
    int cached = enable_cache(fb_base, FB_WIDTH * FB_HEIGHT * 4UL);
    print(cached ? "\r\ncore start (cache on)\r\n" : "\r\ncore start (cache OFF)\r\n");
    print("build " BUILD_ID "\r\n");
    print("fdt "); puthex(fdt, 8); print(", boot_fb0 "); puthex(fb, 8); print(" from tree at "); puthex(from, 8);
    print(fb_base == fb ? ", drawing there\r\n" : ", drawing at the default\r\n");
    buttons_init();
    speaker_power();
    audio_init();
    sd_init(print, putdec);

    timer_freq = MRS(cntfrq_el0);
    if (timer_freq == 0) timer_freq = 24000000UL;
    core = (struct core){
        .fb = FB_ADDR, .width = FB_WIDTH, .height = FB_HEIGHT,
        .timer_freq = timer_freq, .ticks = ticks,
        .run_parallel = smp_run, .draw_rows = draw_rows,
        .print = print, .print_dec = putdec,
        .audio_rate = AUDIO_RATE, .audio_room = audio_room, .audio_write = audio_write,
        .audio_play = audio_play, .audio_stop = audio_stop,
        .card_read = sd_read, .save_sectors = save_sectors, .save_read = save_read, .save_write = save_write,
    };
    volume_init(FB_ADDR, FB_WIDTH, FB_HEIGHT, timer_freq);

    if (cached) {
        struct smp_status st;
        int cores = smp_start(SMP_CORES, &st);
        print_smp_status(cores, &st);
    }

    scan_pack();
    if (!napps) no_apps();

    /* the first app in the pack starts at boot */
    int current = 0, menu_shown = 0;
    const struct app *app = load_app(current);
    app->start(&core, (uint32_t)ticks());

    /* frame-rate report about once a second; a stretch with the menu up is not reported */
    uint64_t report_start = ticks(), last_start = 0, worst_gap = 0;
    unsigned int frames = 0;
    int menu_seen = 0;
    uint32_t prev = 0;
    /* buttons still down from the menu (the A that chose, the B that closed it): kept from the app until let go */
    uint32_t swallow = 0;

    while (1) {
        uint64_t now = ticks();
        uart_drain();
        audio_service();
        if (UART_LSR & LSR_DR) {
            volatile uint8_t b = UART_RBR;
            (void)b;
            soft_reset();
        }
        uint32_t held = buttons(), pressed = held & ~prev;
        prev = held;
        swallow &= held;
        volume_keys(vol_buttons(), now);

        if (menu_shown) {
            /* B or MENU closes it; choosing another app starts that one, choosing the running one carries on; while Select
               is held, it shows which build this is */
            uint32_t keys = ((pressed & BTN_UP) ? MENU_UP : 0) | ((pressed & BTN_DOWN) ? MENU_DOWN : 0) |
                            ((pressed & BTN_A) ? MENU_OK : 0) | ((pressed & (BTN_B | BTN_MENU)) ? MENU_BACK : 0) |
                            ((held & BTN_SELECT) ? MENU_INFO : 0);
            int chosen = menu_update(keys);
            volume_draw(now);
            if (chosen != MENU_OPEN) {
                menu_shown = 0;
                swallow = held;
            }
            if (chosen >= 0 && chosen != current) {
                current = chosen;
                app = load_app(current);
                app->start(&core, (uint32_t)now);
            }
            while (ticks() < now + timer_freq / 60) { }
            continue;
        }
        if (pressed & BTN_MENU) {
            if (app->leave) app->leave(&core);
            static const char *names[MAX_APPS];
            for (int k = 0; k < napps; k++) names[k] = slots[k].name;
            menu_open(FB_ADDR, FB_WIDTH, FB_HEIGHT, names, napps, current);
            menu_shown = menu_seen = 1;
            last_start = 0;
            continue;
        }

        if (last_start && now - last_start > worst_gap) worst_gap = now - last_start;
        last_start = now;
        uint64_t deadline = app->frame_hz ? now + timer_freq / app->frame_hz : now;
        app->frame(&core, held & ~swallow, pressed & ~swallow, deadline);
        uint64_t vol_at = ticks();
        volume_draw(vol_at);
        frames++;
        /* waiting for the next frame, the volume bar (a layer of its own) moves on at 60 a second */
        if (app->frame_hz)
            for (uint64_t t; (t = ticks()) < deadline;)
                if (t - vol_at >= timer_freq / 60) {
                    vol_at = t;
                    volume_keys(vol_buttons(), t);
                    volume_draw(t);
                }

        uint64_t t = ticks();
        if (t - report_start >= timer_freq) {
            if (!menu_seen && frames) {
                print(app->name); print(" ");
                print_rate("frame", t - report_start, frames);
                print(", worst ");
                putdec(worst_gap * 1000UL / timer_freq); print(" ms\r\n");
                if (app->report) app->report(&core);
            }
            menu_seen = 0;
            frames = 0;
            worst_gap = 0;
            report_start = t;
        }
    }
}
