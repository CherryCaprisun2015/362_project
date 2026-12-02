#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "motor.h"
#include "keypad.h"
#include "tft.h"
#include "hardware/i2c.h"
#include "card_sensor.h"
#include "motor_pio.h"

#define STEP_PIN 10

#define LCD_SDA 36
#define LCD_SCL 37
#define LCD_ADDR 0x3E


#define I2C_SDA_PIN 36
#define I2C_SCL_PIN 37

#define EEPROM_ADDR 0x50

#include "game_port_proton.h"

// //motor test
// int main(void) {
//     stdio_init_all();
//     sleep_ms(1000);
//     keypad_init();
//     if (!motor_pio_init()) {
//         puts("[MOTOR] Failed to claim two PIO state machines.");
//         while (true) sleep_ms(1000);
//     }
//     puts("[MOTOR] PIO motor bench test; no automatic motion.");
//     puts("1=base CW 20, 2=base CCW 20, 3=feed CW 20, 4=feed CCW 20");
//     puts("D=stop both. All tests run at 100 STEP pulses/s.");
//     bool was_base = false, was_feed = false;
//     while (true) {
//         char k = keypad_poll();
//         if (k == 'D') {
//             motor_pio_stop_all();
//             puts("[MOTOR] STOPPED BOTH");
//         } else if (k >= '1' && k <= '4') {
//             MotorPioId id = (k == '1' || k == '2') ? MOTOR_PIO_BASE : MOTOR_PIO_FEED;
//             bool cw = (k == '1' || k == '3');
//             bool started = motor_pio_start(id, 200u, cw, 100u);
//             printf("[MOTOR] Key=%c %s\n", k, started ? "moving 20 steps" : "busy/rejected");
//         }
//         bool b = motor_pio_busy(MOTOR_PIO_BASE);
//         bool f = motor_pio_busy(MOTOR_PIO_FEED);
//         if (was_base && !b) puts("[MOTOR] Base finished");
//         if (was_feed && !f) puts("[MOTOR] Feed finished");
//         was_base = b;
//         was_feed = f;
//         sleep_ms(2);
//     }
// }


// //main game :)
// int main(void) {
//     stdio_init_all();
//     sleep_ms(800);
//     game_proton_init();
//     Game game;
//     game_init(&game, game_proton_create_io());
//     puts("[GAME] Keypad: digits / # enter / * erase-back / D stop");

//     for (;;) {
//         game_proton_poll();
//         char key = keypad_poll();
//         if (key) game_on_key(&game, key);
//         game_update(&game);
//         sleep_ms(5);
//     }
// }

// OPTICAL SENS TEST W SPI tft

// // Take a measurement over several readings to reduce noise.
// static uint16_t average_sensor_reading(void) {
//     uint32_t sum = 0;
//     for (unsigned i = 0; i < 16; ++i) {
//         sum += card_sensor_sample();
//         sleep_ms(10);
//     }
//     return (uint16_t)(sum / 16u);
// }

// static void countdown(const char *message, unsigned seconds) {
//     printf("\n%s\n", message);
//     for (unsigned remaining = seconds; remaining > 0; --remaining) {
//         printf("  %u...\n", remaining);
//         fflush(stdout);
//         sleep_ms(1000);
//     }
// }

// // Automatic, timed calibration; does not require keypad or serial input.
// // Start with NO card in front of the sensor; follow the countdown messages.
// static void calibrate_without_keypad(void) {
//     countdown("[CAL 1/3] Keep the card AWAY from the sensor.", 5);
//     uint16_t no_card = average_sensor_reading();
//     printf("[CAL] No-card reading = %u\n", (unsigned)no_card);

//     countdown("[CAL 2/3] Place and HOLD a card about 2-4 mm in front of the sensor.", 6);
//     uint16_t with_card = average_sensor_reading();
//     printf("[CAL] Card-present reading = %u\n", (unsigned)with_card);

//     countdown("[CAL 3/3] REMOVE the card completely.", 4);

//     if (card_sensor_calibrate(no_card, with_card)) {
//         card_sensor_status_t s = card_sensor_get_status();
//         printf("[CAL] SUCCESS: detect=%u release=%u\n",
//                (unsigned)s.detect_level, (unsigned)s.release_level);
//         printf("[CAL] Move cards past the sensor to test detection.\n");
//     } else {
//         printf("[CAL] FAILED: Difference between readings is too small.\n");
//         printf("[CAL] Check TCRT5000 wiring/distance, then reset to retry.\n");
//         printf("[CAL] Raw ADC data and TFT bars will still be shown.\n");
//     }
//     fflush(stdout);
// }

// // TFT status display using existing rectangle-only driver (no font needed).
// // Top: yellow = uncalibrated; blue = clear; green = card detected.
// // Middle: current 12-bit ADC reading. Bottom: card count modulo 10.
// static void show_tft(const card_sensor_status_t *s) {
//     uint16_t status_color = !s->calibrated ? TFT_YELLOW :
//                             s->card_present ? TFT_GREEN : TFT_BLUE;

//     tft_fill_rect(0, 0, TFT_WIDTH, 35, status_color);

//     tft_fill_rect(19, 79, 202, 22, TFT_WHITE);
//     tft_fill_rect(20, 80, 200, 20, TFT_BLACK);
//     uint16_t level = (uint16_t)((uint32_t)s->raw * 200u / 4095u);
//     if (level > 0) {
//         tft_fill_rect(20, 80, level, 20, TFT_NAVY);
//     }

//     tft_fill_rect(20, 139, 200, 20, TFT_BLACK);
//     uint16_t count_bar = (uint16_t)((s->card_count % 10u) * 20u);
//     if (count_bar > 0) {
//         tft_fill_rect(20, 139, count_bar, 20, TFT_GREEN);
//     }
// }

// int main(void) {
//     stdio_init_all();
//     sleep_ms(1500); // Allow serial monitor time to connect.

//     // NO keypad_init(), keypad_poll(), motor_init(), or I2C LCD code here.
//     card_sensor_init();
//     tft_init();
//     tft_fill_screen(TFT_BLACK);
//     tft_fill_rect(0, 0, TFT_WIDTH, 35, TFT_YELLOW);

//     printf("\n=== RP2350 CARD SENSOR + SPI TFT (NO KEYPAD) ===\n");
//     printf("Sensor: GP40 / ADC0 | TFT: existing SPI0 wiring\n");
//     printf("Keep the 12 V motor supply disconnected for this test.\n");
//     printf("Calibration starts automatically. To repeat, RESET the Proton.\n");
//     fflush(stdout);

//     calibrate_without_keypad();

//     uint64_t last_report = time_us_64();
//     uint64_t last_draw = 0;

//     while (true) {
//         card_sensor_update();

//         if (card_sensor_take_card_event()) {
//             card_sensor_status_t s = card_sensor_get_status();
//             printf("[CARD] Detected! Total=%lu\n", (unsigned long)s.card_count);
//         }

//         uint64_t now = time_us_64();
//         if (now - last_report >= 500000u) {
//             card_sensor_status_t s = card_sensor_get_status();
//             printf("[ADC] GP40=%4u calibrated=%d present=%d count=%lu\n",
//                    (unsigned)s.raw, (int)s.calibrated,
//                    (int)s.card_present, (unsigned long)s.card_count);
//             last_report = now;
//         }
//         if (now - last_draw >= 100000u) {
//             card_sensor_status_t s = card_sensor_get_status();
//             show_tft(&s);
//             last_draw = now;
//         }
//         sleep_ms(5);
//     }
// }


//Danis old test

// static void tft_show_status(bool running, bool dir_cw, uint32_t half_period_us, uint32_t step_count, char last_key) {
//     uint16_t bg = running ? TFT_NAVY : TFT_BLACK;
//     uint16_t banner = running ? TFT_GREEN : TFT_RED;

//     tft_fill_screen(bg);
//     tft_fill_rect(12, 16, 216, 44, banner);

//     // Visual status bars for running state, direction, and speed tier
//     tft_fill_rect(12, 76, dir_cw ? 180 : 90, 28, TFT_BLUE);

//     uint16_t speed_w = (half_period_us <= 5000) ? 216 : (half_period_us <= 10000) ? 144 : 72;
//     tft_fill_rect(12, 118, speed_w, 28, TFT_YELLOW);

//     // Step progress indicator bar
//     uint16_t step_w = (uint16_t)((step_count % 200) * 216u / 200u);
//     tft_fill_rect(12, 162, 216, 24, TFT_WHITE);
//     if (step_w > 0) {
//         tft_fill_rect(12, 162, step_w, 24, TFT_GREEN);
//     }

//     (void)last_key;
// }

// int main(void) {
//     stdio_init_all();
//     sleep_ms(1500);

//     printf("[TEST] Motor + Keypad + SPI TFT\n");
//     printf("[KEYS] 1/2/3=speed, A=CW, B=CCW, 4=run, 5=stop, 6=reset count\n");

//     motor_init();
//     keypad_init();
//     tft_init();

//     bool running = false;
//     bool dir_cw = true;
//     uint32_t half_period_us = 20000; // ~25 steps/sec to start
//     uint32_t step_count = 0;
//     bool step_pin_high = false;
//     uint64_t last_edge_us = time_us_64();
//     bool ui_dirty = true;
//     char last_key = '-';

//     motor_set_dir(dir_cw);
//     gpio_put(STEP_PIN, 0);

//     while (true) {
//         char key = keypad_poll();
//         if (key != '\0') {
//             last_key = key;
//             switch (key) {
//                 case '1':
//                     half_period_us = 20000;
//                     ui_dirty = true;
//                     printf("[SPEED] Slow (~25 steps/s)\n");
//                     break;
//                 case '2':
//                     half_period_us = 10000;
//                     ui_dirty = true;
//                     printf("[SPEED] Medium (~50 steps/s)\n");
//                     break;
//                 case '3':
//                     half_period_us = 5000;
//                     ui_dirty = true;
//                     printf("[SPEED] Fast (~100 steps/s)\n");
//                     break;
//                 case 'A':
//                     dir_cw = true;
//                     motor_set_dir(dir_cw);
//                     ui_dirty = true;
//                     printf("[DIR] CW\n");
//                     break;
//                 case 'B':
//                     dir_cw = false;
//                     motor_set_dir(dir_cw);
//                     ui_dirty = true;
//                     printf("[DIR] CCW\n");
//                     break;
//                 case '4':
//                     running = true;
//                     last_edge_us = time_us_64();
//                     ui_dirty = true;
//                     printf("[STATE] Running\n");
//                     break;
//                 case '5':
//                     running = false;
//                     step_pin_high = false;
//                     gpio_put(STEP_PIN, 0);
//                     ui_dirty = true;
//                     printf("[STATE] Stopped (steps=%lu)\n", (unsigned long)step_count);
//                     break;
//                 case '6':
//                     step_count = 0;
//                     ui_dirty = true;
//                     printf("[COUNT] Reset to 0\n");
//                     break;
//                 default:
//                     break;
//             }
//         }

//         if (running) {
//             uint64_t now = time_us_64();
//             if ((now - last_edge_us) >= half_period_us) {
//                 last_edge_us = now;
//                 step_pin_high = !step_pin_high;
//                 gpio_put(STEP_PIN, step_pin_high ? 1 : 0);

//                 if (!step_pin_high) {
//                     step_count++;
//                     if (step_count % 50 == 0) {
//                         ui_dirty = true;
//                         printf("[MOTOR] Steps: %lu\n", (unsigned long)step_count);
//                     }
//                 }
//             }
//         }

//         if (ui_dirty) {
//             tft_show_status(running, dir_cw, half_period_us, step_count, last_key);
//             ui_dirty = false;
//         }

//         sleep_ms(1);
//     }
// }