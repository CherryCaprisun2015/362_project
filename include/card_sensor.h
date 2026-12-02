#pragma once

// TCRT5000L reflective card detector on RP2350B GP40 / ADC0.
// Call card_sensor_update() regularly in the main loop.

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t raw;              // Latest filtered 12-bit ADC reading (0..4095)
    uint16_t no_card_sample;   // Calibration sample with no card
    uint16_t card_sample;      // Calibration sample with a card present
    uint16_t detect_level;     // Threshold for entering card-present state
    uint16_t release_level;    // Threshold for leaving card-present state
    bool calibrated;
    bool card_present;
    uint32_t card_count;       // Number of distinct card-present transitions
} card_sensor_status_t;

void card_sensor_init(void);
uint16_t card_sensor_sample(void);

// Return false if readings are too similar to distinguish reliably.
// Supports either polarity, though the schematic usually produces
// lower readings when a reflective card approaches the TCRT5000.
bool card_sensor_calibrate(uint16_t no_card, uint16_t with_card);

void card_sensor_update(void);
bool card_sensor_take_card_event(void);  // Consumes one pending event
card_sensor_status_t card_sensor_get_status(void);
void card_sensor_reset_count(void);
