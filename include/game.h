

#ifndef GAMBLERS_GAME_H
#define GAMBLERS_GAME_H

#include <stdbool.h>
#include <stdint.h>

#define GAME_MAX_PLAYERS 8u
#define GAME_DECK_CAPACITY 52u

typedef enum {
    GAME_WELCOME, GAME_CAL_EMPTY, GAME_CAL_CARD, GAME_CAL_REMOVE,
    GAME_PLAYERS, GAME_CARDS, GAME_LAYOUT, GAME_READY,
    GAME_TURNING, GAME_FEEDING, GAME_FEED_TAIL, GAME_WAIT_CLEAR,
    GAME_BETWEEN_CARDS, GAME_DONE, GAME_STOPPED, GAME_ERROR
} GameState;

typedef enum { GAME_MOTOR_AIM = 0, GAME_MOTOR_FEED = 1 } GameMotor;

typedef struct {
    uint8_t player_count;           // 2..8
    uint8_t cards_per_player;       // 1..13, total <= 52
    uint16_t aim_steps_per_rev;     // motor microsteps per mechanical revolution
    uint16_t aim_speed_hz;         // STEP pulses per second
    uint16_t feed_speed_hz;        // STEP pulses per second
    uint16_t feed_search_steps;    // upper limit until card detected
    uint16_t feed_tail_steps;      // additional steps after detection
    uint16_t pause_between_cards_ms;
} GameSettings;

typedef struct {
    GameState state;
    uint8_t player_count;
    uint8_t cards_per_player;
    uint8_t active_player;    // 0-based (0..player_count-1)
    uint8_t dealt[GAME_MAX_PLAYERS];
    uint16_t dealt_total;
    uint16_t deck_remaining;
} GameView;

// All platform/HAL functions must be nonblocking EXCEPT short display draws.
// move_start returns false if the relevant motor is unavailable or unsafe.
// move_busy becomes false only once ALL programmed pulses have completed.
// move_stop must stop pending pulses promptly and disable the motor as needed.
typedef struct {
    void *user;
    uint32_t (*now_ms)(void *user);
    void (*lcd_lines)(const char *row0, const char *row1, void *user);
    void (*tft_layout)(const GameView *view, void *user);
    bool (*move_start)(GameMotor which, uint32_t steps, bool clockwise,
                       uint32_t steps_per_second, void *user);
    bool (*move_busy)(GameMotor which, void *user);
    void (*move_stop)(GameMotor which, void *user);
    uint16_t (*sensor_sample)(void *user);
    bool (*sensor_calibrate)(uint16_t empty_sample, uint16_t card_sample, void *user);
    bool (*sensor_is_calibrated)(void *user);
    bool (*sensor_present)(void *user);
    bool (*sensor_take_event)(void *user);
} GameIO;

typedef struct {
    GameIO io;
    GameSettings settings;
    GameState state;
    uint8_t dealt[GAME_MAX_PLAYERS];
    uint8_t active_player;
    uint16_t dealt_total;
    uint16_t input_value;
    uint8_t input_digits;
    uint16_t empty_adc;
    int32_t aim_position;          // idealized position in microsteps relative to Seat 1
    int32_t pending_aim_target;
    uint32_t action_started_ms;
    uint32_t action_timeout_ms;
    char message[17];
} Game;

// Non-hardware state machine. Calls must run regularly in the main loop.
void game_init(Game *g, GameIO io);
void game_on_key(Game *g, char key);
void game_update(Game *g);
void game_stop(Game *g);        // 'D' emergency stop also calls this
GameView game_view(const Game *g);

#endif