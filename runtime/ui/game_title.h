/*
 * A game's title screen on a PC, between the game's hooks (Phantasy Star Nova: packs/PCSG00351/title.c) and the overlay
 * that draws the rows the game does not have (overlay.cpp build_title): a "QUIT GAME" row under the game's own, and the
 * words for what to press when a keyboard and a mouse are in use. A game without such hooks leaves window_title_get NULL.
 */
#ifndef GAME_TITLE_H
#define GAME_TITLE_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
	const char *words;      /* capitals and spaces */
	float x, y;             /* the words' centre, on the game's 960 x 544 picture */
	float alpha;            /* 0..1, the row fading in or out */
	int lit;                /* the row the player is on (gold), else blue */
} WindowTitleRow;
extern int (*window_title_get)(WindowTitleRow *rows, int limit);   /* the rows to draw now; 0: none */
extern int (*window_title_live)(void);                             /* the title screen is up (nothing to save there); 2: with its words */
void window_touch_to_point(int tx, int ty, float *x, float *y);    /* window.c: the touch panel (twice the picture) to window points */
void window_hud_to_point(int tx, int ty, float *x, float *y);      /* ... where a wide picture puts what the game's HUD draws there */
void window_quit_ask(void);                                        /* window.c, any thread: the quit card, on the next turn of its loop */
void window_quit_ask_end(void);                                    /* ... for the game's own End Game: the title screen as well (overlay.h QUIT_END) */
#ifdef __cplusplus
}
#endif
#endif
