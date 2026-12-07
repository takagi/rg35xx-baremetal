#ifndef MENU_H
#define MENU_H

/* The overlay the MENU button opens to pick what runs. It draws straight into the framebuffer, over whatever
   was on screen, and redraws only when the cursor moves or Select is pressed or let go. */

/* buttons, as edges (newly pressed this frame), but MENU_INFO while held */
#define MENU_UP   1u
#define MENU_DOWN 2u
#define MENU_OK   4u
#define MENU_BACK 8u
#define MENU_INFO 16u   /* shows which build this is */

/* what menu_update() returns besides the index of a chosen item */
#define MENU_OPEN   (-1)   /* still open */
#define MENU_CLOSED (-2)   /* closed without choosing */

/* names are the items, current the one the cursor starts on */
void menu_open(volatile unsigned int *fb, int width, int height, const char *const *names, int count, int current);
int menu_update(unsigned int edges);

#endif
