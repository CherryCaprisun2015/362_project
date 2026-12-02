// Proton game adapter: LCD/TFT/keypad + dry-run or independent PIO motors.
// Keep this separate from the main game state machine.
#include "game_port_proton.h"
#include "keypad.h"
#include "lcd.h"
#include "tft.h"
#include "card_sensor.h"
#include "pico/stdlib.h"
#include <stdio.h>
#include <string.h>
#include "motor.h"
#include "hardware/gpio.h"

// SAFE visual demonstration: no motor GPIO or motor supply is controlled.
// Set to 0 only AFTER real nonblocking PIO motor callbacks are implemented.
#ifndef GAME_DRY_RUN
#define GAME_DRY_RUN 0
#endif

#if !GAME_DRY_RUN
#include "motor_pio.h"
static bool motor_ready = false;
#endif

static bool lcd_ready = false;

#if GAME_DRY_RUN
typedef struct { bool active; uint32_t ends; } SimMotor;
static SimMotor sim_motors[2];
static bool sim_sensor_armed = false;
static bool sim_sensor_consumed = false;
static uint32_t sim_card_at = 0;
static uint32_t sim_card_clears = 0;
static bool passed(uint32_t t) { return (int32_t)(to_ms_since_boot(get_absolute_time()) - t) >= 0; }
#endif

static uint32_t tick_ms(void *u) {
    (void)u;
    return (uint32_t)to_ms_since_boot(get_absolute_time());
}

static void lcd_rows(const char *first, const char *second, void *u) {
    (void)u;
    char a[17], b[17];
    snprintf(a, sizeof(a), "%-16.16s", first);
    snprintf(b, sizeof(b), "%-16.16s", second);
    // Serial log is still useful if the LCD fails or your teammate
    // uses a new driver whose lcd.h must be adapted here.
    printf("[LCD] |%s| |%s|\n", a, b);
    if (lcd_ready) {
        lcd_print_at(0, 0, a);
        lcd_print_at(0, 1, b);
    }
}

// Draw arrows without assuming a TFT font exists. 16-direction lookup
// approximates evenly spaced player positions. Seat 1 points up.
static const int8_t direction_x[16] = {
     0, 38, 71, 92, 100, 92, 71, 38,
     0,-38,-71,-92,-100,-92,-71,-38
};
static const int8_t direction_y[16] = {
    -100,-92,-71,-38,0,38,71,92,
     100,92,71,38,0,-38,-71,-92
};

static void line(int x0, int y0, int x1, int y1, uint16_t color) {
    int dx = x1 >= x0 ? x1 - x0 : x0 - x1;
    int dy = y1 >= y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        if (x0 >= 0 && y0 >= 0 && x0 < TFT_WIDTH && y0 < TFT_HEIGHT)
            tft_draw_pixel((uint16_t)x0, (uint16_t)y0, color);
        if (x0 == x1 && y0 == y1) break;
        int doubled = err * 2;
        if (doubled > -dy) { err -= dy; x0 += sx; }
        if (doubled < dx)  { err += dx; y0 += sy; }
    }
}

static void draw_digit(unsigned n, int x, int y, uint16_t color) {
    // 7-segment bit mask A B C D E F G, only digits 1..8 used.
    static const uint8_t segs[10] = {
        0x3F, 0x06, 0x5B, 0x4F, 0x66,
        0x6D, 0x7D, 0x07, 0x7F, 0x6F
    };
    uint8_t s = segs[n % 10];
    if (s & 0x01) tft_fill_rect(x+3,y,  9,2,color);     // A
    if (s & 0x02) tft_fill_rect(x+12,y+2,2,7,color);   // B
    if (s & 0x04) tft_fill_rect(x+12,y+11,2,7,color);  // C
    if (s & 0x08) tft_fill_rect(x+3,y+18,9,2,color);   // D
    if (s & 0x10) tft_fill_rect(x+1,y+11,2,7,color);   // E
    if (s & 0x20) tft_fill_rect(x+1,y+2,2,7,color);    // F
    if (s & 0x40) tft_fill_rect(x+3,y+9,9,2,color);    // G
}

static void draw_tft(const GameView *v, void *u) {
    (void)u;
    tft_fill_screen(TFT_BLACK);
    uint16_t band = TFT_BLUE;
    if (v->state == GAME_DONE) band = TFT_GREEN;
    if (v->state == GAME_ERROR || v->state == GAME_STOPPED) band = TFT_RED;
    if (v->state >= GAME_TURNING && v->state <= GAME_BETWEEN_CARDS) band = TFT_YELLOW;
    tft_fill_rect(0,0,TFT_WIDTH,12,band);

    // Center: a stylized deck icon.
    tft_fill_rect(103,139,34,45,TFT_WHITE);
    tft_fill_rect(108,143,27,37,TFT_NAVY);
    tft_fill_rect(113,149,17,25,TFT_WHITE);

    for (uint8_t i=0; i<v->player_count && i<GAME_MAX_PLAYERS; i++) {
        uint8_t idx = (uint8_t)(((uint32_t)i * 16u + v->player_count/2u)/v->player_count);
        idx %= 16;
        int dx = direction_x[idx], dy = direction_y[idx];
        int sx = 120 + dx * 25/100;
        int sy = 161 + dy * 25/100;
        int tx = 120 + dx * 71/100;
        int ty = 161 + dy * 81/100;
        int label_x = 120 + dx * 96/100;
        int label_y = 161 + dy * 109/100;
        uint16_t color = TFT_BLUE;
        if (v->dealt[i] > 0) color = TFT_YELLOW;
        if (i == v->active_player && v->state >= GAME_TURNING && v->state <= GAME_BETWEEN_CARDS)
            color = TFT_GREEN;

        line(sx, sy, tx, ty, color);
        int back_x = tx - dx*13/100;
        int back_y = ty - dy*15/100;
        int ox = -dy*8/100;
        int oy = dx*8/100;
        line(tx,ty,back_x+ox,back_y+oy,color);
        line(tx,ty,back_x-ox,back_y-oy,color);
        tft_fill_rect((uint16_t)(label_x-13), (uint16_t)(label_y-12), 26,25, color);
        tft_fill_rect((uint16_t)(label_x-11), (uint16_t)(label_y-10), 22,21, TFT_BLACK);
        draw_digit((unsigned)i+1u, label_x-7, label_y-10, color);
    }
    // Visual progress: fraction of requested cards confirmed by sensor.
    uint16_t target = (uint16_t)(v->player_count * v->cards_per_player);
    uint16_t width = target ? (uint16_t)((uint32_t)v->dealt_total * 210u/target) : 0;
    tft_fill_rect(14,299,212,13,TFT_WHITE);
    tft_fill_rect(15,300,210,11,TFT_BLACK);
    if (width) tft_fill_rect(15,300,width,11,TFT_GREEN);
}

static bool move_start(GameMotor motor, uint32_t steps, bool clockwise,
                       uint32_t speed, void *u) {
    (void)u;
#if GAME_DRY_RUN
    if (motor > GAME_MOTOR_FEED || speed == 0) return false;
    uint32_t ms = (uint32_t)(((uint64_t)steps * 1000 + speed - 1)/speed);
    if (ms < 15) ms = 15;
    sim_motors[motor].active = true;
    sim_motors[motor].ends = tick_ms(NULL) + ms;
    if (motor == GAME_MOTOR_FEED && steps >= 200) {
        sim_sensor_armed = true;
        sim_sensor_consumed = false;
        sim_card_at = tick_ms(NULL) + 250;
        sim_card_clears = sim_card_at + 200;
    }
    printf("[DRY RUN] %s: %lu pulses at %lu/s %s\n",
        motor == GAME_MOTOR_AIM ? "AIM" : "FEED",
        (unsigned long)steps, (unsigned long)speed,
        clockwise ? "CW" : "CCW");
    return true;
#else
    // Motor 1 aims the rotating base; Motor 2 drives the card roller.
    if (!motor_ready) return false;
    MotorPioId id = motor == GAME_MOTOR_AIM ? MOTOR_PIO_BASE : MOTOR_PIO_FEED;
    return motor_pio_start(id, steps, clockwise, speed);
#endif
}

static bool move_busy(GameMotor motor, void *u) {
    (void)u;
#if GAME_DRY_RUN
    if (motor > GAME_MOTOR_FEED || !sim_motors[motor].active) return false;
    if (passed(sim_motors[motor].ends)) sim_motors[motor].active = false;
    return sim_motors[motor].active;
#else
    if (!motor_ready) return false;
    MotorPioId id = motor == GAME_MOTOR_AIM ? MOTOR_PIO_BASE : MOTOR_PIO_FEED;
    return motor_pio_busy(id);
#endif
}

static void move_stop(GameMotor motor, void *u) {
    (void)u;
#if GAME_DRY_RUN
    if (motor <= GAME_MOTOR_FEED) sim_motors[motor].active = false;
#else
    if (motor_ready) {
        MotorPioId id = motor == GAME_MOTOR_AIM ? MOTOR_PIO_BASE : MOTOR_PIO_FEED;
        motor_pio_stop(id);
    }
#endif
}

static uint16_t sensor_sample(void *u) {
    (void)u;
#if GAME_DRY_RUN
    return 1000;
#else
    return card_sensor_sample();
#endif
}
static bool sensor_calibrate(uint16_t empty, uint16_t card, void *u) {
    (void)u;
#if GAME_DRY_RUN
    (void)empty; (void)card;
    return true;
#else
    return card_sensor_calibrate(empty, card);
#endif
}
static bool sensor_calibrated(void *u) {
    (void)u;
#if GAME_DRY_RUN
    return true;
#else
    return card_sensor_get_status().calibrated;
#endif
}
static bool sensor_present(void *u) {
    (void)u;
#if GAME_DRY_RUN
    return sim_sensor_armed && passed(sim_card_at) && !passed(sim_card_clears);
#else
    return card_sensor_get_status().card_present;
#endif
}
static bool sensor_event(void *u) {
    (void)u;
#if GAME_DRY_RUN
    if (!sim_sensor_armed || sim_sensor_consumed || !passed(sim_card_at)) return false;
    sim_sensor_consumed = true;
    sim_sensor_armed = false;  // event consumed; physical card presence was simulated
    return true;
#else
    return card_sensor_take_card_event();
#endif
}

void game_proton_init(void) {

    // Disable both A4988 drivers at startup.
    // ENABLE is active LOW, so HIGH means disabled.

    gpio_init(MOTOR1_EN_PIN);
    gpio_put(MOTOR1_EN_PIN, 1);
    gpio_set_dir(MOTOR1_EN_PIN, GPIO_OUT);

    gpio_init(MOTOR2_EN_PIN);
    gpio_put(MOTOR2_EN_PIN, 1);
    gpio_set_dir(MOTOR2_EN_PIN, GPIO_OUT);

    keypad_init();

    tft_init();
    tft_fill_screen(TFT_BLACK);
    // Teammate's native AiP31068L LCD: 7-bit I2C address 0x3E.
    // Her lcd.h declares lcd_scan_bus(), lcd_init(), and lcd_print_at(),
    // but it does NOT declare lcd_is_present().  Only use the public API.
    uint8_t found_addr = lcd_scan_bus();
    if (found_addr == 0x3Eu) {
        lcd_init(0x3Eu);
        lcd_ready = true;  // ACK detected; this does not verify visible text.
    } else {
        printf("[GAME] LCD 0x3E not found; scan returned 0x%02X\n", found_addr);
        lcd_ready = false;
    }
#if GAME_DRY_RUN
    printf("[GAME] DRY RUN: both motors and card events simulated; NO PHYSICAL DEALING.\n");
#else
    card_sensor_init();
    motor_ready = motor_pio_init();
    printf("[GAME] REAL SENSOR and TWO-MOTOR PIO mode selected. PIO init=%s\n",
           motor_ready ? "OK" : "FAILED");
    if (!motor_ready) puts("[GAME] Motors disabled; cannot start physical dealing.");
#endif
    if (!lcd_ready) printf("[GAME] LCD unavailable. Prompts also logged to serial.\n");
}

void game_proton_poll(void) {
#if !GAME_DRY_RUN
    card_sensor_update();
#endif
}

GameIO game_proton_create_io(void) {
    GameIO io = {0};
    io.now_ms = tick_ms;
    io.lcd_lines = lcd_rows;
    io.tft_layout = draw_tft;
    io.move_start = move_start;
    io.move_busy = move_busy;
    io.move_stop = move_stop;
    io.sensor_sample = sensor_sample;
    io.sensor_calibrate = sensor_calibrate;
    io.sensor_is_calibrated = sensor_calibrated;
    io.sensor_present = sensor_present;
    io.sensor_take_event = sensor_event;
    return io;
}
