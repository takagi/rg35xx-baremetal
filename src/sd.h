#ifndef SD_H
#define SD_H

/* The SD card in the slot U-Boot booted from, through the controller as U-Boot leaves it. Sectors are 512
   bytes; buffers must be 4-byte aligned. Each call returns 0, or below 0 on an error, which it prints. */

/* Finds the boot partition in the card's GPT and with it the save area, the partition's last 16 MB, which bootcmd
   does not read. Prints what it found; returns 0, or below 0 if the card did not answer or has no such partition. */
int sd_init(void (*print)(const char *s), void (*print_dec)(unsigned long v));

/* any sectors of the card */
int sd_read(unsigned long lba, unsigned int n, void *buf);

/* the save area, by sector from its start: save_sectors of them, 0 if sd_init failed. Nothing outside it can be
   written. */
extern unsigned long save_sectors;
int save_read(unsigned long sector, unsigned int n, void *buf);
int save_write(unsigned long sector, unsigned int n, const void *buf);

#endif
