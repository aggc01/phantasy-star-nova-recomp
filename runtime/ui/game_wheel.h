/*
 * A game's weapon wheel (Phantasy Star Nova: packs/PCSG00351/wheel.c), between the game's hooks, the window's input
 * (window.c) and the overlay that draws it (overlay.cpp). The game's hooks set the window_wheel_* pointers; a game
 * without a wheel leaves them NULL and nothing here runs.
 */
#ifndef GAME_WHEEL_H
#define GAME_WHEEL_H
#ifdef __cplusplus
extern "C" {
#endif
enum { WHEEL_SETS = 6 };
typedef struct {
	int equipped, selected;          /* the set in use, the set pointed at (-1: none, the centre) */
	unsigned occupied;               /* bit i: set i has a weapon */
	const char *name[WHEEL_SETS];    /* each set's weapon type, as words (the game's hooks name them) */
	float x, y;                      /* the pointer, -1..1 from the centre */
	int paused;                      /* the game is paused while it is open */
} WindowWheel;
extern int (*window_wheel_request)(void);                          /* open it, if the game can now: 1 asked */
extern void (*window_wheel_point)(float x, float y, int relative);  /* move the pointer: by a mouse's counts, or a stick's -1..1 */
extern void (*window_wheel_step)(int dir);                         /* the next / previous set (keys) */
extern void (*window_wheel_close)(int select);                     /* close it, equipping the set pointed at (1) or not (0) */
extern int (*window_wheel_get)(WindowWheel *w);                    /* 1 while it is open (the overlay draws it) */
extern int (*window_wheel_busy)(void);                             /* asked for or open: the window routes input to it */
#ifdef __cplusplus
}
#endif
#endif
