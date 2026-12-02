// TCRT5000L ADC driver for RP2350B Proton card dealer.
// This module does not control the motor or the TFT.

#include "card_sensor.h"
#include "board_pins.h"
#include "pico/stdlib.h"
#include "hardware/adc.h"

#ifndef CARD_SENSOR_GPIO
#error "Define CARD_SENSOR_GPIO as 40 in include/board_pins.h"
#endif

#ifndef CARD_SENSOR_ADC_CHANNEL
#error "Define CARD_SENSOR_ADC_CHANNEL as 0 in include/board_pins.h"
#endif

#define SENSOR_SAMPLES       16u
#define SENSOR_DEBOUNCE_US 25000u
#define MIN_CALIBRATION_GAP 100u

static card_sensor_status_t sensor;
static bool reflected_light_lowers_adc = true;
static bool candidate_state = false;
static uint64_t candidate_since_us = 0;
static bool event_pending = false;

void card_sensor_init(void) {
    adc_init();
    adc_gpio_init(CARD_SENSOR_GPIO);
    adc_select_input(CARD_SENSOR_ADC_CHANNEL);

    sensor = (card_sensor_status_t){0};
    candidate_state = false;
    event_pending = false;
    candidate_since_us = time_us_64();
    sensor.raw = card_sensor_sample();
}

uint16_t card_sensor_sample(void) {
    adc_select_input(CARD_SENSOR_ADC_CHANNEL);
    uint32_t sum = 0;
    for (uint32_t i = 0; i < SENSOR_SAMPLES; ++i) {
        sum += adc_read();
    }
    return (uint16_t)((sum + SENSOR_SAMPLES / 2u) / SENSOR_SAMPLES);
}

bool card_sensor_calibrate(uint16_t no_card, uint16_t with_card) {
    uint32_t high = no_card > with_card ? no_card : with_card;
    uint32_t low  = no_card > with_card ? with_card : no_card;
    uint32_t gap = high - low;
    if (gap < MIN_CALIBRATION_GAP) {
        return false;
    }

    reflected_light_lowers_adc = (with_card < no_card);
    uint32_t midpoint = (high + low) / 2u;
    uint32_t hysteresis = gap / 10u;
    if (hysteresis < 10u) hysteresis = 10u;

    sensor.no_card_sample = no_card;
    sensor.card_sample = with_card;
    sensor.detect_level = (uint16_t)(reflected_light_lowers_adc ?
                                     midpoint - hysteresis : midpoint + hysteresis);
    sensor.release_level = (uint16_t)(reflected_light_lowers_adc ?
                                      midpoint + hysteresis : midpoint - hysteresis);
    sensor.calibrated = true;
    sensor.card_present = false;
    candidate_state = false;
    event_pending = false;
    candidate_since_us = time_us_64();
    return true;
}

void card_sensor_update(void) {
    sensor.raw = card_sensor_sample();
    if (!sensor.calibrated) return;

    bool desired = sensor.card_present;
    if (!sensor.card_present) {
        // Require a stronger signal to enter 'card present'.
        desired = reflected_light_lowers_adc ?
                  (sensor.raw <= sensor.detect_level) :
                  (sensor.raw >= sensor.detect_level);
    } else {
        // Hysteresis prevents repeated events as one card moves past.
        desired = reflected_light_lowers_adc ?
                  !(sensor.raw >= sensor.release_level) :
                  !(sensor.raw <= sensor.release_level);
    }

    uint64_t now = time_us_64();
    if (desired != candidate_state) {
        candidate_state = desired;
        candidate_since_us = now;
    }

    if (desired != sensor.card_present &&
        (now - candidate_since_us) >= SENSOR_DEBOUNCE_US) {
        sensor.card_present = desired;
        if (desired) {
            sensor.card_count++;
            event_pending = true;
        }
    }
}

bool card_sensor_take_card_event(void) {
    bool result = event_pending;
    event_pending = false;
    return result;
}

card_sensor_status_t card_sensor_get_status(void) {
    return sensor;
}

void card_sensor_reset_count(void) {
    sensor.card_count = 0;
    event_pending = false;
}
