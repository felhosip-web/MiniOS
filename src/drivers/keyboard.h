#ifndef KEYBOARD_H
#define KEYBOARD_H
void keyboard_init(void);
char keyboard_getchar(void);                          /* alszik (varakozasi soron), amig nincs billentyu */
/* Megszakithato valtozat: -1-et ad, ha *abort nem nulla (pl. a folyamatot leallitottak). */
int  keyboard_getchar_abortable(volatile int *abort);
#endif
