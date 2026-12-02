// Gamblers: main game state machine.
// The keypad controls setup; the LCD shows prompts; the TFT shows player status.
// Hardware-specific motor, sensor, and display functions come from GameIO.
#include "game.h"
#include <stdio.h>
#include <string.h>

// Temporary motor-only dealing test. Sensor calibration at setup is preserved,
// but the feed stage advances after a fixed number of motor STEP pulses.
// Set to 0 to restore sensor-confirmed dealing without reverting this file.
#ifndef GAME_MOTOR_ONLY_TEST
#define GAME_MOTOR_ONLY_TEST 1
#endif

// Extra time allowed for motor moves; the sensor must also clear after a card.
#define GAME_ACTION_MARGIN_MS 2000u
#define GAME_SENSOR_CLEAR_MS 1500u

// Time helpers for monitoring motor motion and enforcing timeouts.
static uint32_t now(const Game *g) { return g->io.now_ms(g->io.user); }
static bool timed_out(const Game *g) {
    return (uint32_t)(now(g) - g->action_started_ms) > g->action_timeout_ms;
}
static uint32_t duration_ms(uint32_t steps, uint32_t speed) {
    return speed ? (uint32_t)(((uint64_t)steps * 1000u + speed - 1u) / speed) : 0u;
}
static uint16_t total_cards(const Game *g) {
    return (uint16_t)(g->settings.player_count * g->settings.cards_per_player);
}

// Build a snapshot of game progress for the TFT drawing code.
GameView game_view(const Game *g) {
    GameView v = {0};
    v.state = g->state;
    v.player_count = g->settings.player_count;
    v.cards_per_player = g->settings.cards_per_player;
    v.active_player = g->active_player;
    v.dealt_total = g->dealt_total;
    v.deck_remaining = GAME_DECK_CAPACITY - g->dealt_total;
    memcpy(v.dealt, g->dealt, sizeof(v.dealt));
    return v;
}

// Refresh the two LCD text rows and the TFT layout from the same game state.
static void paint(Game *g, const char *line0, const char *line1) {
    if (g->io.lcd_lines) g->io.lcd_lines(line0, line1, g->io.user);
    if (g->io.tft_layout) {
        GameView v = game_view(g);
        g->io.tft_layout(&v, g->io.user);
    }
}

// Show the current numeric entry while selecting players or cards per player.
static void input_prompt(Game *g) {
    char second[17];
    if (g->state == GAME_PLAYERS) {
        snprintf(second, sizeof(second), "2-8: %u  # OK", (unsigned)g->input_value);
        paint(g, "How many players?", second);
    } else {
        snprintf(second, sizeof(second), "1-13: %u # OK", (unsigned)g->input_value);
        paint(g, "Cards per player", second);
    }
}

// Switch to a new stage of the game and display the appropriate prompt.
static void go(Game *g, GameState state) {
    g->state = state;
    switch (state) {
    case GAME_WELCOME: paint(g, "GAMBLERS", "# = Setup"); break;
    case GAME_CAL_EMPTY: paint(g, "No card at exit", "# Sample empty"); break;
    case GAME_CAL_CARD: paint(g, "Hold card at IR", "# Sample card"); break;
    case GAME_CAL_REMOVE: paint(g, "Remove that card", "# When clear"); break;
    case GAME_PLAYERS:
    case GAME_CARDS: g->input_value = 0; g->input_digits = 0; input_prompt(g); break;
    case GAME_LAYOUT: paint(g, "Seating arrows", "# OK * Back"); break;
    case GAME_READY: paint(g, "Aim at Seat 1", "# Deal * Back"); break;
#if GAME_MOTOR_ONLY_TEST
    case GAME_DONE: paint(g, "Motion test done", "# = New game"); break;
#else
    case GAME_DONE: paint(g, "Deal complete!", "# = New game"); break;
#endif
    case GAME_STOPPED: paint(g, "MOTORS STOPPED", "# = New game"); break;
    case GAME_ERROR: paint(g, "DEALER ERROR", g->message); break;
    default: break;
    }
}

// Stop both motors and require manual alignment before starting a new deal.
void game_stop(Game *g) {
    if (g->io.move_stop) {
        g->io.move_stop(GAME_MOTOR_FEED, g->io.user);
        g->io.move_stop(GAME_MOTOR_AIM, g->io.user);
    }
    // After an aborted move the actual aim position is UNKNOWN. New game
    // requires manual realignment at Seat 1.
    g->aim_position = 0;
    go(g, GAME_STOPPED);
}

// Enter an error state instead of continuing after a failed operation.
static void fail(Game *g, const char *message) {
    if (g->io.move_stop) {
        g->io.move_stop(GAME_MOTOR_FEED, g->io.user);
        g->io.move_stop(GAME_MOTOR_AIM, g->io.user);
    }
    snprintf(g->message, sizeof(g->message), "%-16.16s", message);
    go(g, GAME_ERROR);
}

// Initialize state, hardware callbacks, and baseline motion settings.
void game_init(Game *g, GameIO io) {
    memset(g, 0, sizeof(*g));
    g->io = io;
    g->settings.player_count = 2;
    g->settings.cards_per_player = 5;
#if GAME_MOTOR_ONLY_TEST
    // SHORT, UNCALIBRATED MOTION TEST ONLY, NOT REAL SEAT GEOMETRY.
    // For 2 players, aim motor moves 50 pulses to player 2.
    // Each of the two feed commands makes 100 pulses (not a card count).
    g->settings.aim_steps_per_rev = 100;
    g->settings.aim_speed_hz = 100;
    g->settings.feed_speed_hz = 100;
    g->settings.feed_search_steps = 100;
    g->settings.feed_tail_steps = 0; // Tail movement bypassed in this mode.
    g->settings.pause_between_cards_ms = 900;
    puts("[MOTOR TEST] Sensor calibrates at setup; no card sensing while feeding.");
    puts("[MOTOR TEST] Only 2 players x 1 feed motion each is allowed.");
#else
    // STARTING VALUES ONLY. 200-step motor x 1/16 microstepping,
    // 1:1 rotation drive. Adjust for actual gear ratio and microsteps.
    g->settings.aim_steps_per_rev = 3200;
    g->settings.aim_speed_hz = 500;
    g->settings.feed_speed_hz = 300;
    g->settings.feed_search_steps = 900;
    g->settings.feed_tail_steps = 120;
    g->settings.pause_between_cards_ms = 450;
#endif
    go(g, GAME_WELCOME);
}

// Seat 1 is zero; all other targets are within the same mechanical revolution.
// Return from last seat to Seat 1 via reverse motion (avoids cable winding).
static int32_t target_for_seat(const Game *g, uint8_t seat) {
    return (int32_t)(((uint32_t)seat * g->settings.aim_steps_per_rev +
                    g->settings.player_count / 2u) / g->settings.player_count);
}

// Start a one-card feed only if the optical sensor is ready and chute is clear.
static void begin_feed(Game *g) {
#if !GAME_MOTOR_ONLY_TEST
    // Normal operation: check the sensor before every card feed.
    if (!g->io.sensor_is_calibrated(g->io.user)) {
        fail(g, "Sensor not ready"); return;
    }
    if (g->io.sensor_present(g->io.user)) {
        fail(g, "Clear exit chute"); return;
    }
    (void)g->io.sensor_take_event(g->io.user);
#endif
    // Test mode deliberately does not consult the sensor while dealing.
    if (!g->io.move_start(GAME_MOTOR_FEED, g->settings.feed_search_steps,
                          true, g->settings.feed_speed_hz, g->io.user)) {
        fail(g, "Feed motor off"); return;
    }
    g->action_started_ms = now(g);
    g->action_timeout_ms = duration_ms(g->settings.feed_search_steps,
                                        g->settings.feed_speed_hz) + GAME_ACTION_MARGIN_MS;
    g->state = GAME_FEEDING;
#if GAME_MOTOR_ONLY_TEST
    printf("[MOTOR TEST] Motor 2 FEED: %u pulses at %u pulses/s\n",
           (unsigned)g->settings.feed_search_steps, (unsigned)g->settings.feed_speed_hz);
#endif
    char l0[17], l1[17];
#if GAME_MOTOR_ONLY_TEST
    snprintf(l0, sizeof(l0), "Feed test P%u", (unsigned)(g->active_player + 1u));
#else
    snprintf(l0, sizeof(l0), "Dealing P%u", (unsigned)(g->active_player + 1u));
#endif
    snprintf(l1, sizeof(l1), "Card %u of %u", (unsigned)(g->dealt[g->active_player] + 1u),
             (unsigned)g->settings.cards_per_player);
    paint(g, l0, l1);
}

// Choose the next player in round-robin order and aim before feeding.
static void begin_next_card(Game *g) {
    if (g->dealt_total >= total_cards(g)) { go(g, GAME_DONE); return; }
    g->active_player = (uint8_t)(g->dealt_total % g->settings.player_count);
    int32_t target = target_for_seat(g, g->active_player);
    int32_t delta = target - g->aim_position;
    if (delta == 0) { begin_feed(g); return; }
    bool clockwise = delta >= 0;
    uint32_t steps = (uint32_t)(clockwise ? delta : -delta);
    if (!g->io.move_start(GAME_MOTOR_AIM, steps, clockwise,
                          g->settings.aim_speed_hz, g->io.user)) {
        fail(g, "Aim motor off"); return;
    }
    g->pending_aim_target = target;
    g->action_started_ms = now(g);
    g->action_timeout_ms = duration_ms(steps, g->settings.aim_speed_hz) +
                            GAME_ACTION_MARGIN_MS;
    g->state = GAME_TURNING;
#if GAME_MOTOR_ONLY_TEST
    printf("[MOTOR TEST] Motor 1 AIM: %lu pulses at %u pulses/s\n",
           (unsigned long)steps, (unsigned)g->settings.aim_speed_hz);
#endif
    char l0[17];
    snprintf(l0, sizeof(l0), "Aim at P%u", (unsigned)(g->active_player + 1u));
    paint(g, l0, clockwise ? "Turning clockwise" : "Turning backwards");
}

// Handle keypad presses during setup; ignore ordinary keys while dealing.
// D always stops the motors, and # typically confirms the current screen.
void game_on_key(Game *g, char key) {
    // Dedicated stop key at ALL times. The motors must also have a physical
    // power cutoff: software keypad polling is not a safety-rated E-stop.
    if (key == 'D') { game_stop(g); return; }
    if (g->state >= GAME_TURNING && g->state <= GAME_BETWEEN_CARDS) return;

    switch (g->state) {
    case GAME_WELCOME:
        if (key == '#') {
            if (g->io.sensor_is_calibrated(g->io.user)) go(g, GAME_PLAYERS);
            else go(g, GAME_CAL_EMPTY);
        }
        break;
    case GAME_CAL_EMPTY:
        if (key == '#') { g->empty_adc = g->io.sensor_sample(g->io.user); go(g, GAME_CAL_CARD); }
        break;
    case GAME_CAL_CARD:
        if (key == '#') {
            uint16_t card = g->io.sensor_sample(g->io.user);
            if (!g->io.sensor_calibrate(g->empty_adc, card, g->io.user)) {
                fail(g, "Retry IR calib");
            } else go(g, GAME_CAL_REMOVE);
        }
        break;
    case GAME_CAL_REMOVE:
        if (key == '#' && !g->io.sensor_present(g->io.user)) go(g, GAME_PLAYERS);
        break;
    case GAME_PLAYERS:
    case GAME_CARDS:
        // Numeric entry supports up to two digits; * deletes and # confirms.
        if (key >= '0' && key <= '9') {
            if (g->input_digits < 2u) {
                g->input_value = (uint16_t)(g->input_value * 10u + (uint16_t)(key - '0'));
                ++g->input_digits;
                input_prompt(g);
            }
        } else if (key == '*') {
            g->input_value /= 10u;
            if (g->input_digits) --g->input_digits;
            input_prompt(g);
        } else if (key == '#') {
            if (g->state == GAME_PLAYERS) {
                if (g->input_value < 2u || g->input_value > GAME_MAX_PLAYERS) {
                    paint(g, "Players must be", "between 2 and 8");
                } else {
                    g->settings.player_count = (uint8_t)g->input_value;
                    go(g, GAME_CARDS);
                }
            } else {
                if (g->input_value < 1u || g->input_value > 13u ||
                    g->input_value * g->settings.player_count > GAME_DECK_CAPACITY) {
                    paint(g, "Invalid quantity", "Max 52 total");
                } else {
                    g->settings.cards_per_player = (uint8_t)g->input_value;
                    go(g, GAME_LAYOUT);
                }
            }
        }
        break;
    case GAME_LAYOUT:
        if (key == '#') go(g, GAME_READY);
        if (key == '*') go(g, GAME_CARDS);
        break;
    case GAME_READY:
        // Operator must physically point the dispenser toward Seat 1.
        if (key == '*') go(g, GAME_LAYOUT);
        if (key == '#') {
#if GAME_MOTOR_ONLY_TEST
            // Prevent accidental long, repeated motor motion during debugging.
            if (g->settings.player_count != 2 || g->settings.cards_per_player != 1) {
                paint(g, "Motor-only test", "Use 2P x 1 card");
                return;
            }
#endif
            // Preserve normal startup calibration and clear-chute check.
            if (!g->io.sensor_is_calibrated(g->io.user)) { fail(g, "Calibrate IR"); return; }
            if (g->io.sensor_present(g->io.user)) { fail(g, "Clear exit chute"); return; }
            memset(g->dealt, 0, sizeof(g->dealt));
            g->dealt_total = 0;
            // Assumes operator physically aimed dispenser at Seat 1.
            g->aim_position = 0;
            begin_next_card(g);
        }
        break;
    case GAME_DONE:
    case GAME_STOPPED:
    case GAME_ERROR:
        if (key == '#') {
            memset(g->dealt, 0, sizeof(g->dealt));
            g->dealt_total = 0;
            g->aim_position = 0;
            go(g, GAME_WELCOME);
        }
        break;
    default: break;
    }
}

// Nonblocking update: call repeatedly in the main loop while dealing.
// Normal mode requires sensor-confirmed cards; motor-only test mode only
// counts completed motor movements (and must NOT be used to deal real cards).
void game_update(Game *g) {
    if (g->state < GAME_TURNING || g->state > GAME_BETWEEN_CARDS) return;

    switch (g->state) {
    case GAME_TURNING:
        // Once aimed at the next seat, begin dispensing its next card.
        if (!g->io.move_busy(GAME_MOTOR_AIM, g->io.user)) {
            g->aim_position = g->pending_aim_target;
            begin_feed(g);
        } else if (timed_out(g)) fail(g, "Aim motor timeout");
        break;
    case GAME_FEEDING:
#if GAME_MOTOR_ONLY_TEST
        // MOTOR TEST ONLY: a completed feed motion counts as a test iteration.
        // No card sensor event is checked; THIS DOES NOT CONFIRM A CARD WAS DEALT.
        if (!g->io.move_busy(GAME_MOTOR_FEED, g->io.user)) {
            ++g->dealt[g->active_player];
            ++g->dealt_total;
            g->state = GAME_BETWEEN_CARDS;
            g->action_started_ms = now(g);
            g->action_timeout_ms = g->settings.pause_between_cards_ms;
            char l0[17], l1[17];
            snprintf(l0, sizeof(l0), "P%u feed done", (unsigned)(g->active_player + 1u));
            snprintf(l1, sizeof(l1), "Motor test only");
            printf("[MOTOR TEST] Feed motion complete: %u/%u\n",
                   (unsigned)g->dealt_total, (unsigned)total_cards(g));
            paint(g, l0, l1);
        } else if (timed_out(g)) {
            fail(g, "Feed motor timeout");
        }
#else
        // NORMAL MODE: require TCRT5000 detection and chute clearance.
        if (g->io.sensor_take_event(g->io.user)) {
            g->io.move_stop(GAME_MOTOR_FEED, g->io.user);
            if (!g->io.move_start(GAME_MOTOR_FEED, g->settings.feed_tail_steps,
                                  true, g->settings.feed_speed_hz, g->io.user)) {
                fail(g, "Feed tail failed"); return;
            }
            g->action_started_ms = now(g);
            g->action_timeout_ms = duration_ms(g->settings.feed_tail_steps,
                  g->settings.feed_speed_hz) + GAME_ACTION_MARGIN_MS;
            g->state = GAME_FEED_TAIL;
        } else if (!g->io.move_busy(GAME_MOTOR_FEED, g->io.user)) {
            fail(g, "No card detected");
        } else if (timed_out(g)) fail(g, "Feed motor timeout");
#endif
        break;
    case GAME_FEED_TAIL:
        // Finish a short extra movement so the detected card fully exits.
        if (!g->io.move_busy(GAME_MOTOR_FEED, g->io.user)) {
            g->state = GAME_WAIT_CLEAR;
            g->action_started_ms = now(g);
            g->action_timeout_ms = GAME_SENSOR_CLEAR_MS;
        } else if (timed_out(g)) fail(g, "Feed tail timeout");
        break;
    case GAME_WAIT_CLEAR:
        // Do not count the card until it has cleared the optical sensor.
        if (!g->io.sensor_present(g->io.user)) {
            ++g->dealt[g->active_player];
            ++g->dealt_total;
            g->state = GAME_BETWEEN_CARDS;
            g->action_started_ms = now(g);
            g->action_timeout_ms = g->settings.pause_between_cards_ms;
            char l0[17], l1[17];
            snprintf(l0, sizeof(l0), "P%u card done", (unsigned)(g->active_player + 1u));
            snprintf(l1, sizeof(l1), "Done %u/%u", (unsigned)(uint8_t)g->dealt_total,
                     (unsigned)(uint8_t)total_cards(g));
            paint(g, l0, l1);
        } else if (timed_out(g)) fail(g, "Sensor stuck on");
        break;
    case GAME_BETWEEN_CARDS:
        // Pause briefly before selecting the next player/card.
        if (timed_out(g)) begin_next_card(g);
        break;
    default: break;
    }
}
