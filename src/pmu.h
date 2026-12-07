#ifndef PMU_H
#define PMU_H

/* the AXP717's register reg, or below 0 if the transfer failed */
int pmu_read(int reg);
/* 0, or below 0 if the transfer failed */
int pmu_write(int reg, int val);

#define PMU_CLDO1_VOLT 0x9b   /* the speaker amp's power: 0.5 V + 0.1 V a step */

#endif
