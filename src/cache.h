#ifndef CACHE_H
#define CACHE_H

/* Turns on the MMU (identity map) with D/I caches, leaving the 2MB blocks that hold the framebuffer
   [fb_base, fb_base + fb_len) non-cacheable. Returns 1 on success, 0 if not at EL1 or the MMU is already on. */
int enable_cache(unsigned long fb_base, unsigned long fb_len);

/* For the other cores, after the first one has called enable_cache(): uses its page tables and leaves the
   caches alone, since invalidating by set/way would also wipe the L2 the cores share. Must run at EL1. */
void enable_cache_secondary(void);

/* Writes back and drops the cache lines covering [start, start + len), so a core running with its MMU off
   reads what is really in memory there. */
void dcache_clean_invalidate_range(const void *start, unsigned long len);

/* After writing code to [start, start + len) through the data cache (copying an app in): writes it back as far as
   instruction fetches see and drops stale instructions, on every core, so it can be run. */
void sync_code(const void *start, unsigned long len);

#endif
