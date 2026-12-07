/* The SD card, through SMHC0, the controller of the slot U-Boot booted from, as U-Boot leaves it: its clock,
   bus width and timing are kept, and the card is already selected and ready for data, so no card setup is done
   here (and the card's address, which only that setup tells, is never needed). Commands are polled and the data
   goes through the controller's FIFO a word at a time, as mainline U-Boot's sunxi_mmc.c does it; no DMA.

   Every card here is 16 GB or more, so SDHC or SDXC, which take sector numbers, not byte addresses. */
#include "sd.h"

typedef unsigned int uint32_t;
typedef unsigned long uint64_t;

#define SMHC0 0x04020000UL
#define REG(off) (*(volatile uint32_t *)(SMHC0 + (off)))
#define GCTRL   REG(0x00)
#define BKSIZ   REG(0x10)
#define BYTCNT  REG(0x14)
#define CMDR    REG(0x18)
#define CMDARG  REG(0x1c)
#define RESP0   REG(0x20)
#define RINTSTS REG(0x38)
#define STATUS  REG(0x3c)
#define FIFO    REG(0x200)   /* 0x100 on the oldest chips, 0x200 from the A31 on */

#define GCTRL_SOFT_RESET  (1u << 0)
#define GCTRL_FIFO_RESET  (1u << 1)
#define GCTRL_DMA_RESET   (1u << 2)
#define GCTRL_DMA_ENABLE  (1u << 5)
#define GCTRL_AHB_ACCESS  (1u << 31)   /* the CPU, not the DMA, moves the FIFO's data */

#define CMD_RESP          (1u << 6)
#define CMD_CHECK_CRC     (1u << 8)
#define CMD_DATA          (1u << 9)
#define CMD_WRITE         (1u << 10)
#define CMD_AUTO_STOP     (1u << 12)   /* CMD12 after the last block */
#define CMD_WAIT_PRE_OVER (1u << 13)
#define CMD_UPCLK_ONLY    (1u << 21)
#define CMD_START         (1u << 31)

#define INT_CMD_DONE      (1u << 2)
#define INT_DATA_OVER     (1u << 3)
#define INT_AUTO_CMD_DONE (1u << 14)
#define INT_ERRORS        0xbfc2u   /* response error, CRC errors, timeouts, FIFO under/overrun, start/end bit */

#define STATUS_FIFO_EMPTY (1u << 2)
#define STATUS_FIFO_FULL  (1u << 3)
#define STATUS_BUSY       (1u << 9)    /* the card holding DAT0 low, still writing */
#define FIFO_LEVEL(s)     (((s) >> 17) & 0x3fff)

#define SECTOR 512
#define CHUNK  256   /* sectors a command at most */

static void (*say)(const char *s);
static void (*say_dec)(unsigned long v);

static uint64_t now(void) {
    uint64_t v;
    __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(v) :: "memory");
    return v;
}

static uint64_t tick_hz(void) {
    uint64_t v;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v));
    return v ? v : 24000000UL;
}

/* waits until (reg & mask) == want, at most ms milliseconds; 0, or -1 on running out */
static int wait_for(volatile uint32_t *reg, uint32_t mask, uint32_t want, unsigned int ms) {
    uint64_t end = now() + tick_hz() / 1000 * ms;
    while ((*reg & mask) != want)
        if (now() > end) return -1;
    return 0;
}

/* after an error: the controller back to idle, as U-Boot does it, then the clock setting loaded again */
static void recover(void) {
    GCTRL |= GCTRL_SOFT_RESET | GCTRL_FIFO_RESET | GCTRL_DMA_RESET;
    wait_for(&GCTRL, GCTRL_SOFT_RESET | GCTRL_FIFO_RESET | GCTRL_DMA_RESET, 0, 10);
    CMDR = CMD_START | CMD_UPCLK_ONLY | CMD_WAIT_PRE_OVER;
    wait_for(&CMDR, CMD_START, 0, 10);
    RINTSTS = 0xffffffffu;
}

static int fail(const char *what, unsigned int idx, uint32_t ints) {
    if (say) {
        say("sd: CMD"); say_dec(idx); say(" "); say(what);
        say(", interrupts 0x");
        for (int k = 7; k >= 0; k--) { char h[2] = {"0123456789abcdef"[(ints >> (4 * k)) & 15], 0}; say(h); }
        say("\r\n");
    }
    recover();
    return -1;
}

/* one command moving n sectors (n >= 1) between the card at lba and buf */
static int transfer(unsigned int idx, uint64_t lba, unsigned int n, uint32_t *buf, int write) {
    if (wait_for(&STATUS, STATUS_BUSY, 0, 1000) || wait_for(&CMDR, CMD_START, 0, 10))
        return fail("card or controller still busy", idx, RINTSTS);
    RINTSTS = 0xffffffffu;
    GCTRL = (GCTRL & ~GCTRL_DMA_ENABLE) | GCTRL_AHB_ACCESS | GCTRL_FIFO_RESET;
    if (wait_for(&GCTRL, GCTRL_FIFO_RESET, 0, 10)) return fail("FIFO did not reset", idx, RINTSTS);
    BKSIZ = SECTOR;
    BYTCNT = n * SECTOR;
    CMDARG = (uint32_t)lba;
    CMDR = CMD_START | CMD_RESP | CMD_CHECK_CRC | CMD_DATA | CMD_WAIT_PRE_OVER |
           (write ? CMD_WRITE : 0) | (n > 1 ? CMD_AUTO_STOP : 0) | idx;

    /* the data, as the FIFO has room or words; 100 ms a sector at most */
    uint32_t words = n * SECTOR / 4, k = 0, wait_bit = write ? STATUS_FIFO_FULL : STATUS_FIFO_EMPTY;
    uint64_t end = now() + tick_hz() / 10 * (n + 1);
    while (k < words) {
        uint32_t s = STATUS, ints = RINTSTS;
        if (ints & INT_ERRORS) return fail(write ? "write failed" : "read failed", idx, ints);
        if (s & wait_bit) {
            if (now() > end) return fail("timed out moving data", idx, ints);
            continue;
        }
        if (write) {
            FIFO = buf[k++];
            continue;
        }
        uint32_t level = FIFO_LEVEL(s);
        if (level == 0) level = 1;
        while (level-- && k < words) buf[k++] = FIFO;
    }

    uint32_t done = n > 1 ? INT_AUTO_CMD_DONE : INT_DATA_OVER;
    if (wait_for(&RINTSTS, INT_CMD_DONE | done, INT_CMD_DONE | done, 1000) && !(RINTSTS & INT_ERRORS))
        return fail("did not finish", idx, RINTSTS);
    if (RINTSTS & INT_ERRORS) return fail(write ? "write failed" : "read failed", idx, RINTSTS);
    /* a write is done when the card lets go of DAT0 */
    if (write && wait_for(&STATUS, STATUS_BUSY, 0, 1000)) return fail("card busy after writing", idx, RINTSTS);
    RINTSTS = 0xffffffffu;
    return 0;
}

static int card_io(uint64_t lba, unsigned int n, uint32_t *buf, int write) {
    if ((uint64_t)buf & 3) {
        if (say) say("sd: buffer not 4-byte aligned\r\n");
        return -1;
    }
    while (n) {
        unsigned int m = n < CHUNK ? n : CHUNK;
        /* CMD17/18 read one / many blocks, CMD24/25 write one / many */
        unsigned int idx = write ? (m > 1 ? 25 : 24) : (m > 1 ? 18 : 17);
        if (transfer(idx, lba, m, buf, write)) return -1;
        lba += m;
        buf += m * SECTOR / 4;
        n -= m;
    }
    return 0;
}

int sd_read(unsigned long lba, unsigned int n, void *buf) {
    return card_io(lba, n, buf, 0);
}

/* ---------- the save area ---------- */

#define BOOT_READ_SECTORS (0x3000000UL / SECTOR)   /* what bootcmd reads of the boot partition (build.sh) */

unsigned long save_sectors;
static unsigned long save_start;

int save_read(unsigned long sector, unsigned int n, void *buf) {
    if (sector >= save_sectors || n > save_sectors - sector) return -1;
    return card_io(save_start + sector, n, buf, 0);
}

int save_write(unsigned long sector, unsigned int n, const void *buf) {
    if (sector >= save_sectors || n > save_sectors - sector) return -1;
    return card_io(save_start + sector, n, (uint32_t *)buf, 1);
}

static uint32_t sector_buf[SECTOR / 4];

static uint32_t le32(const unsigned char *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const unsigned char *p) {
    return le32(p) | (uint64_t)le32(p + 4) << 32;
}

/* the GPT entry's name, UTF-16, is "boot" */
static int named_boot(const unsigned char *e) {
    static const char want[] = "boot";
    for (int k = 0; k < 5; k++)
        if (e[56 + 2 * k] != (unsigned char)want[k] || e[57 + 2 * k]) return 0;
    return 1;
}

int sd_init(void (*print)(const char *s), void (*print_dec)(unsigned long v)) {
    say = print;
    say_dec = print_dec;
    const unsigned char *b = (const unsigned char *)sector_buf;
    /* the GPT header is sector 1 */
    if (sd_read(1, 1, sector_buf)) return -1;
    static const char sig[] = "EFI PART";
    for (int k = 0; k < 8; k++)
        if (b[k] != (unsigned char)sig[k]) { say("sd: no GPT on the card\r\n"); return -1; }
    uint64_t entries = le64(b + 72);
    uint32_t count = le32(b + 80), size = le32(b + 84);
    if (size < 128 || size > SECTOR || SECTOR % size || count > 128) { say("sd: GPT entries not understood\r\n"); return -1; }
    for (uint32_t k = 0; k < count; k++) {
        if (k % (SECTOR / size) == 0 && sd_read(entries + k / (SECTOR / size), 1, sector_buf)) return -1;
        const unsigned char *e = b + k % (SECTOR / size) * size;
        if (!named_boot(e)) continue;
        uint64_t first = le64(e + 32), last = le64(e + 40);
        say("sd: boot partition at sector "); say_dec(first); say(", "); say_dec((last - first + 1) / 2048); say(" MB");
        if (last + 1 - first <= BOOT_READ_SECTORS) { say(", no room past what bootcmd reads\r\n"); return -1; }
        save_start = first + BOOT_READ_SECTORS;
        save_sectors = last + 1 - save_start;
        say("; save area "); say_dec(save_sectors / 2048); say(" MB from sector "); say_dec(save_start); say("\r\n");
        return 0;
    }
    say("sd: no partition called boot\r\n");
    return -1;
}
