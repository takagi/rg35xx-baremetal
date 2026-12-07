/* The PMIC, an AXP717 at 0x34 on the R_TWI, spoken to with the TWI's plain byte-by-byte mode. The stock
   U-Boot has already set up the bus (pins, clock, rate) to talk to it, so this only runs transfers.

   AXP717 registers used: 0x91, the enables of CLDO1-4 and CPUSLDO (bit 0 is CLDO1); 0x93-0x9f, the LDO voltages,
   0.5 V + 0.1 V a step (CLDO1 at 0x9b). */
#include "pmu.h"

#define REG(a) (*(volatile unsigned int *)(a))
#define TWI        0x07081400UL
#define TWI_DATA   REG(TWI + 0x08)
#define TWI_CNTR   REG(TWI + 0x0C)
#define TWI_STAT   REG(TWI + 0x10)
#define TWI_DRV    REG(TWI + 0x200)

#define BUS_EN   0x40u
#define M_STA    0x20u
#define M_STP    0x10u
#define INT_FLAG 0x08u
#define A_ACK    0x04u

#define AXP 0x34

/* wait for the next state; its status code, or -1 if none came */
static int step(void) {
    for (long n = 0; n < 2000000; n++)
        if (TWI_CNTR & INT_FLAG)
            return (int)TWI_STAT;
    return -1;
}

/* go on from a state: INT_FLAG is cleared by writing 1 to it */
static int next(unsigned int bits) {
    TWI_CNTR = BUS_EN | INT_FLAG | bits;
    return step();
}

static void stop(void) {
    TWI_CNTR = BUS_EN | INT_FLAG | M_STP;
    for (long n = 0; n < 2000000 && (TWI_CNTR & M_STP); n++) {
    }
}

static int start(void) {
    TWI_CNTR = BUS_EN | M_STA;
    return step();
}

int pmu_read(int reg) {
    int v = -1;
    if (TWI_DRV & 1)
        return -2;   /* the TWI is in its packet mode: not used here */
    if (start() != 0x08) goto out;
    TWI_DATA = AXP << 1;
    if (next(0) != 0x18) goto out;
    TWI_DATA = (unsigned int)reg;
    if (next(0) != 0x28) goto out;
    if (next(M_STA) != 0x10) goto out;            /* repeated start */
    TWI_DATA = AXP << 1 | 1;
    if (next(0) != 0x40) goto out;
    if (next(0) != 0x58) goto out;                /* one byte, answered with no ACK: the last */
    v = (int)(TWI_DATA & 0xff);
out:
    stop();
    return v;
}

int pmu_write(int reg, int val) {
    int r = -1;
    if (TWI_DRV & 1)
        return -2;
    if (start() != 0x08) goto out;
    TWI_DATA = AXP << 1;
    if (next(0) != 0x18) goto out;
    TWI_DATA = (unsigned int)reg;
    if (next(0) != 0x28) goto out;
    TWI_DATA = (unsigned int)val;
    if (next(0) != 0x28) goto out;
    r = 0;
out:
    stop();
    return r;
}
