#ifndef GAMBLERS_GAME_PORT_PROTON_H
#define GAMBLERS_GAME_PORT_PROTON_H
#include "game.h"

// Initializes keypad, TFT, LCD and (only in hardware mode) card sensor.
// The two-motor HAL is deliberately disabled in hardware mode until the
// PIO drivers and BOTH actual A4988 pin maps are implemented and tested.
GameIO game_proton_create_io(void);
void game_proton_init(void);
void game_proton_poll(void);

#endif
