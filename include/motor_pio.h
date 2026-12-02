#ifndef GAMBLERS_MOTOR_PIO_H
#define GAMBLERS_MOTOR_PIO_H

#include <stdbool.h>
#include <stdint.h>

// Must match the game mapping: 0 = AIM/base/Motor 1, 1 = FEED/Motor 2.
typedef enum {
    MOTOR_PIO_BASE = 0,
    MOTOR_PIO_FEED = 1
} MotorPioId;

// Two independent PIO state machines, one for each A4988 STEP pin.
// Initializes both ENABLE pins HIGH (drivers disabled), with STEP low.
bool motor_pio_init(void);

// Starts exactly `steps` STEP pulses at `steps_per_second`.
// Returns immediately; returns false if uninitialized, busy, or invalid.
// Tested intended initial operating range: 50..1000 steps/s.
bool motor_pio_start(MotorPioId id, uint32_t steps,
                     bool clockwise, uint32_t steps_per_second);

// Poll for completion; turns off the driver when the last pulse is done.
bool motor_pio_busy(MotorPioId id);

// Stop current pulse sequence immediately and disable that A4988.
void motor_pio_stop(MotorPioId id);
void motor_pio_stop_all(void);

#endif
