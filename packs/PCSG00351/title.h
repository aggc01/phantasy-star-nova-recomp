/* The title screen on a PC (title.c): what pcmenu.c joins to the game and the window, and nova_menu.c asks. */
#ifndef PSN_TITLE_H
#define PSN_TITLE_H
#include "rt.h"
typedef union SDL_Event SDL_Event;
void psn_title_join(void);
void psn_title_tick(Cpu *c);
void psn_title_pad(uint32_t *b, uint8_t s[4]);
int psn_title_event(const SDL_Event *e);
int psn_title_rows(void);                 /* the rows are up (not PRESS START, not a fade) */
int psn_title_quit_rect(float r[4]);      /* the QUIT GAME row's zone, on the 960 x 544 picture */
void psn_title_quit(void);                /* ask before quitting */
#endif
