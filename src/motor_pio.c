// Independent hardware-timed PIO STEP pulses for the two A4988 drivers.
// Friend's original src/motor.c and include/motor.h remain unchanged.
// This module owns the STEP pins whenever motor_pio_init() has been called.
// Do NOT also call motor_init()/motor2_init() in a PIO-driven program.

#include "motor_pio.h"
#include "motor.h"                  // Teammate's GP10/11/12, GP6/7/9 pin map
#include "hardware/pio.h"
#include "hardware/pio_instructions.h"
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"

#define MOTOR_MIN_HZ 50u
#define MOTOR_MAX_HZ 1000u
// Each STEP loop takes 32 cycles HIGH + 32 LOW + 1 JMP = 65 cycles.
#define PIO_CYCLES_PER_STEP 65.0f

typedef struct {
    uint step_gpio;
    uint dir_gpio;
    uint enable_gpio;
    uint sm;
    bool active;
} MotorChannel;

static MotorChannel motors[2] = {
    {.step_gpio = MOTOR1_STEP_PIN, .dir_gpio = MOTOR1_DIR_PIN,
     .enable_gpio = MOTOR1_EN_PIN},
    {.step_gpio = MOTOR2_STEP_PIN, .dir_gpio = MOTOR2_DIR_PIN,
     .enable_gpio = MOTOR2_EN_PIN}
};
static bool initialized = false;
static PIO motor_pio;
static uint program_offset;

// 7-instruction, relocatable PIO program:
//     pull block          ; number_of_steps - 1 from TX FIFO
//     mov x, osr
//     mov isr, null       ; completion token = zero
// loop:
//     set pins, 1 [31]    ; STEP HIGH for 32 PIO cycles
//     set pins, 0 [31]    ; STEP LOW for 32 PIO cycles
//     jmp x--, loop      ; repeat the requested number of pulses
//     push block         ; completion token to RX FIFO
// State machine wraps to PULL and waits for next command.
static uint16_t instructions[7];
static const pio_program_t step_program = {
    .instructions = instructions,
    .length = 7,
    .origin = -1
};

static bool valid_id(MotorPioId id) {
    return id == MOTOR_PIO_BASE || id == MOTOR_PIO_FEED;
}

static void init_control_pins(MotorChannel *m) {
    // Disable A4988 before configuring DIR/STEP: EN is active-LOW.
    gpio_init(m->enable_gpio);
    gpio_put(m->enable_gpio, 1);
    gpio_set_dir(m->enable_gpio, GPIO_OUT);

    gpio_init(m->dir_gpio);
    gpio_put(m->dir_gpio, 1);
    gpio_set_dir(m->dir_gpio, GPIO_OUT);

    gpio_init(m->step_gpio);
    gpio_put(m->step_gpio, 0);
    gpio_set_dir(m->step_gpio, GPIO_OUT);
}

bool motor_pio_init(void) {
    if (initialized) return true;

    motor_pio = pio0;
    init_control_pins(&motors[0]);
    init_control_pins(&motors[1]);

    instructions[0] = (uint16_t)pio_encode_pull(false, true);
    instructions[1] = (uint16_t)pio_encode_mov(pio_x, pio_osr);
    instructions[2] = (uint16_t)pio_encode_mov(pio_isr, pio_null);
    instructions[3] = (uint16_t)(pio_encode_set(pio_pins, 1) | pio_encode_delay(31));
    instructions[4] = (uint16_t)(pio_encode_set(pio_pins, 0) | pio_encode_delay(31));
    instructions[5] = (uint16_t)pio_encode_jmp_x_dec(3); // Relocated when loaded
    instructions[6] = (uint16_t)pio_encode_push(false, true);

    if (!pio_can_add_program(motor_pio, &step_program)) return false;
    // Allocate two free SMs from PIO0; both use the same 7 instructions.
    int sm0 = pio_claim_unused_sm(motor_pio, false);
    if (sm0 < 0) return false;
    int sm1 = pio_claim_unused_sm(motor_pio, false);
    if (sm1 < 0) {
        pio_sm_unclaim(motor_pio, (uint)sm0);
        return false;
    }
    motors[0].sm = (uint)sm0;
    motors[1].sm = (uint)sm1;
    program_offset = pio_add_program(motor_pio, &step_program);

    for (uint i = 0; i < 2; ++i) {
        MotorChannel *m = &motors[i];
        pio_gpio_init(motor_pio, m->step_gpio);
        pio_sm_config c = pio_get_default_sm_config();
        sm_config_set_set_pins(&c, m->step_gpio, 1);
        sm_config_set_wrap(&c, program_offset, program_offset + 6);
        // Divider is set to an appropriate value before each move.
        sm_config_set_clkdiv(&c, 1000.0f);
        pio_sm_init(motor_pio, m->sm, program_offset, &c);
        pio_sm_set_consecutive_pindirs(motor_pio, m->sm, m->step_gpio, 1, true);
        pio_sm_exec(motor_pio, m->sm, pio_encode_set(pio_pins, 0));
        pio_sm_set_enabled(motor_pio, m->sm, true); // Blocks at PULL
        m->active = false;
    }
    initialized = true;
    return true;
}

bool motor_pio_start(MotorPioId id, uint32_t steps,
                     bool clockwise, uint32_t steps_per_second) {
    if (!initialized || !valid_id(id) || steps == 0 ||
        steps_per_second < MOTOR_MIN_HZ || steps_per_second > MOTOR_MAX_HZ) return false;
    MotorChannel *m = &motors[(uint)id];
    if (motor_pio_busy(id)) return false;

    float divider = (float)clock_get_hz(clk_sys) /
                    (PIO_CYCLES_PER_STEP * (float)steps_per_second);
    if (divider < 1.0f || divider >= 65536.0f) return false;

    gpio_put(m->dir_gpio, clockwise ? 1 : 0);
    pio_sm_set_enabled(motor_pio, m->sm, false);
    pio_sm_set_clkdiv(motor_pio, m->sm, divider);
    pio_sm_clkdiv_restart(motor_pio, m->sm);
    pio_sm_clear_fifos(motor_pio, m->sm);
    pio_sm_set_enabled(motor_pio, m->sm, true);
    gpio_put(m->enable_gpio, 0);
    sleep_us(5); // A4988 DIR / ENABLE setup before first STEP
    m->active = true;
    // The state machine blocks at PULL until this word arrives.
    pio_sm_put(motor_pio, m->sm, steps - 1u);
    return true;
}

bool motor_pio_busy(MotorPioId id) {
    if (!initialized || !valid_id(id)) return false;
    MotorChannel *m = &motors[(uint)id];
    if (!m->active) return false;
    if (!pio_sm_is_rx_fifo_empty(motor_pio, m->sm)) {
        (void)pio_sm_get(motor_pio, m->sm); // Consume completion token
        m->active = false;
        gpio_put(m->enable_gpio, 1);       // Disable coil drive when finished
    }
    return m->active;
}

void motor_pio_stop(MotorPioId id) {
    if (!valid_id(id)) return;
    MotorChannel *m = &motors[(uint)id];
    gpio_put(m->enable_gpio, 1); // First action: remove motor drive
    if (!initialized) return;
    // Abort any active PIO instruction, flush queued pulses, go back to PULL.
    pio_sm_set_enabled(motor_pio, m->sm, false);
    pio_sm_clear_fifos(motor_pio, m->sm);
    pio_sm_restart(motor_pio, m->sm);
    pio_sm_exec(motor_pio, m->sm, pio_encode_set(pio_pins, 0));
    pio_sm_exec(motor_pio, m->sm, pio_encode_jmp(program_offset));
    m->active = false;
    pio_sm_set_enabled(motor_pio, m->sm, true); // Wait at PULL
}

void motor_pio_stop_all(void) {
    motor_pio_stop(MOTOR_PIO_BASE);
    motor_pio_stop(MOTOR_PIO_FEED);
}
