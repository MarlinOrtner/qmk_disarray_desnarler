// Copyright 2026 Marlin Ortner
// SPDX-License-Identifier: GPL-2.0-or-later

#include "analog.h"
#include QMK_KEYBOARD_H

// ----------------------
// Slider setup (volume control)
// ----------------------
#define SLIDER_PIN 29

// Volume follows fader *movement*: one volume tap per SLIDER_STEP of
// travel (4096 / 64 = 64 steps end to end). The step size doubles as
// hysteresis, so ADC noise never fires a tap and the volume stays put
// when the fader rests anywhere.
#define SLIDER_STEP 64

static uint32_t last_slider_read = 0;
static int16_t  slider_anchor    = -1; // raw value at last tap, -1 = uninitialized

// ----------------------
// LEDs
// ----------------------
#define LED1_PIN 26 // left LED
#define LED2_PIN 28
#define LED3_PIN 27 // right LED

// ----------------------
// Toggle switch (kept as input so it doesn't float)
// ----------------------
#define LAYER_SWITCH_PIN GP0

// ----------------------
// Keymap (keys in physical order, left to right)
// ----------------------
const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [0] = LAYOUT(
        LALT(KC_M),    // Button 1: Alt+M            (activate TTS)
        LCA(KC_H),     // Button 2: Ctrl+Alt+H       (Google Meet raise/lower hand, Linux)
        KC_ENT,        // Button 3: Enter
        LGUI(KC_MUTE)  // Button 4: Meta+Volume Mute (mute microphone)
    ),
};

// ----------------------
// Called once at boot
// ----------------------
void matrix_init_user(void) {
    // Initialize switch pin and LEDs
    setPinInputHigh(LAYER_SWITCH_PIN);
    setPinOutput(LED1_PIN);
    setPinOutput(LED2_PIN);
    setPinOutput(LED3_PIN);

    // Short startup blink, then leave the left LED on
    for (int i = 0; i < 2; i++) {
        writePinHigh(LED1_PIN);
        writePinHigh(LED3_PIN);
        wait_ms(100);
        writePinLow(LED1_PIN);
        writePinLow(LED3_PIN);
        wait_ms(100);
    }
    writePinHigh(LED1_PIN);
}

// ----------------------
// matrix_scan_user: repeated loop
// ----------------------
void matrix_scan_user(void) {
    // ------ read slider --------
    if (timer_elapsed32(last_slider_read) < 20) {
        return;
    }
    last_slider_read = timer_read32();

    int16_t raw = analogReadPin(SLIDER_PIN);
    if (slider_anchor < 0) {
        slider_anchor = raw; // adopt current position at boot, no tap
        return;
    }

    while (raw - slider_anchor >= SLIDER_STEP) {
        tap_code(KC_AUDIO_VOL_UP);
        slider_anchor += SLIDER_STEP;
    }
    while (slider_anchor - raw >= SLIDER_STEP) {
        tap_code(KC_AUDIO_VOL_DOWN);
        slider_anchor -= SLIDER_STEP;
    }
}
