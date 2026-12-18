// Copyright 2026 Marlin Ortner
// SPDX-License-Identifier: GPL-2.0-or-later

#include "analog.h"
#include QMK_KEYBOARD_H

// ----------------------
// Slider setup (volume control)
// ----------------------
#define SLIDER_PIN 29

// Volume follows fader *movement*. QMK's RP2040 ADC returns 10-bit values
// (0..1023). One volume tap per 16 counts gives 64 taps end to end — enough
// to cover the full 0-100% volume range with 2%-per-tap Linux bindings.
// The anchor only moves when a step fires, so resting noise cannot cause drift.
#define SLIDER_STEP 16

static uint32_t last_slider_read = 0;
static int32_t  slider_smooth     = -1; // exponential moving average (-1 = uninitialized)
static int16_t  slider_anchor     = -1; // smoothed value at last tap (-1 = uninitialized)

// ----------------------
// LEDs
// ----------------------
#define LED1_PIN 26 // left LED   -> dictating (holding button 1 / Hex active)
#define LED2_PIN 28 // middle LED -> microphone live (unmuted)
#define LED3_PIN 27 // right LED  -> profile: solid = Google Meet, slow blink = Teams

#define TEAMS_BLINK_MS 400

// ----------------------
// Profile switch (GP0)
// ----------------------
#define LAYER_SWITCH_PIN GP0

#define LAYER_MEET  0
#define LAYER_TEAMS 1

static bool switch_on     = false;
static bool switch_synced = false; // force a real read on first scan

// ----------------------
// LED state
// ----------------------
static bool leds_ready    = false;
static bool teams_mode    = false;
static bool mic_muted     = false; // assume mic starts live/unmuted at boot
static bool dictating     = false;

static uint32_t last_led_refresh = 0;

// ----------------------
// Mute / hang-up double tap and TTS hold
// ----------------------
#define DOUBLE_TAP_MS 350

enum custom_keycodes {
    MC_MUTE_HANGUP = SAFE_RANGE,
    MC_TTS,
};

static bool     tap_pending    = false;
static uint32_t tap_press_time = 0;

static void refresh_leds(void) {
    if (!leds_ready) {
        return;
    }

    // LED1: dictating while button 1 is held
    if (dictating) {
        writePinHigh(LED1_PIN);
    } else {
        writePinLow(LED1_PIN);
    }

    // LED2: microphone on (unmuted) = lit; muted = off
    if (mic_muted) {
        writePinLow(LED2_PIN);
    } else {
        writePinHigh(LED2_PIN);
    }

    // LED3: Google Meet = solid; Teams = slow blink
    if (teams_mode) {
        if ((timer_read32() / TEAMS_BLINK_MS) & 1) {
            writePinLow(LED3_PIN);
        } else {
            writePinHigh(LED3_PIN);
        }
    } else {
        writePinHigh(LED3_PIN);
    }
}

static void send_single_mute(void) {
    tap_code16_delay(LGUI(KC_MUTE), 10);
    mic_muted = !mic_muted;
    refresh_leds();
}

static void send_hangup(void) {
    if (teams_mode) {
        tap_code16_delay(LCS(KC_H), 10); // Teams: leave meeting / hang up
    } else {
        tap_code16_delay(LCTL(KC_W), 10); // Google Meet: no dedicated hang-up shortcut; close the Meet tab
    }
}

// ----------------------
// Keymap
// NOTE: physical key order is the reverse of LAYOUT order on this board.
// Button 1 = TTS (hold), Button 2 = Enter, Button 3 = Raise hand,
// Button 4 = Mute microphone (single tap) / Hang up call (double tap).
// ----------------------
const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [LAYER_MEET] = LAYOUT(
        MC_MUTE_HANGUP, // Button 4: single = Meta+Volume Mute, double = Ctrl+W (close Meet tab)
        LCA(KC_H),      // Button 3: Ctrl+Alt+H (Google Meet raise/lower hand, Linux)
        KC_ENT,         // Button 2: Enter
        MC_TTS          // Button 1: hold Alt+M (Hex dictation / TTS)
    ),
    [LAYER_TEAMS] = LAYOUT(
        MC_MUTE_HANGUP, // Button 4: single = Meta+Volume Mute, double = Ctrl+Shift+H (Teams hang up)
        LCS(KC_K),      // Button 3: Ctrl+Shift+K (Teams raise/lower hand)
        KC_ENT,         // Button 2: Enter
        MC_TTS          // Button 1: hold Alt+M (Hex dictation / TTS)
    ),
};

static void set_all_leds(bool on) {
    if (on) {
        writePinHigh(LED1_PIN);
        writePinHigh(LED2_PIN);
        writePinHigh(LED3_PIN);
    } else {
        writePinLow(LED1_PIN);
        writePinLow(LED2_PIN);
        writePinLow(LED3_PIN);
    }
}

static void boot_led_dance(void) {
    // 1) Stretch awake, one LED at a time (left -> right)
    writePinHigh(LED1_PIN);
    wait_ms(80);
    writePinHigh(LED2_PIN);
    wait_ms(80);
    writePinHigh(LED3_PIN);
    wait_ms(120);
    set_all_leds(false);
    wait_ms(80);

    // 2) Confused look backwards (right -> left)
    writePinHigh(LED3_PIN);
    wait_ms(60);
    writePinHigh(LED2_PIN);
    wait_ms(60);
    writePinHigh(LED1_PIN);
    wait_ms(100);
    set_all_leds(false);
    wait_ms(80);

    // 3) Happy double-blink
    for (int i = 0; i < 2; i++) {
        set_all_leds(true);
        wait_ms(80);
        set_all_leds(false);
        wait_ms(80);
    }

    // 4) "Ta-daa!" and settle into status LEDs
    set_all_leds(true);
    wait_ms(150);
    set_all_leds(false);
    wait_ms(60);
}

// ----------------------
// Called once at boot
// ----------------------
void matrix_init_user(void) {
    // Initialize switch pin and LEDs
    setPinInputHigh(LAYER_SWITCH_PIN);
    setPinOutput(LED1_PIN);
    setPinOutput(LED2_PIN);
    setPinOutput(LED3_PIN);

    boot_led_dance();

    leds_ready = true;
    refresh_leds();
}

// ----------------------
// Profile indicator
// ----------------------
layer_state_t layer_state_set_user(layer_state_t state) {
    teams_mode = (get_highest_layer(state) == LAYER_TEAMS);
    refresh_leds();
    return state;
}

// ----------------------
// matrix_scan_user: repeated loop
// ----------------------
void matrix_scan_user(void) {
    // ------ profile switch: select Meet / Teams layer set ------
    bool new_mode = !readPin(LAYER_SWITCH_PIN);
    teams_mode    = new_mode;
    if (!switch_synced || new_mode != switch_on) {
        switch_synced = true;
        switch_on     = new_mode;
        layer_move(switch_on ? LAYER_TEAMS : LAYER_MEET);
        refresh_leds();
    }

    // ------ single tap timeout (mute microphone) ------
    if (tap_pending && timer_elapsed32(tap_press_time) > DOUBLE_TAP_MS) {
        tap_pending = false;
        send_single_mute();
    }

    // ------ refresh LEDs (also drives Teams blink) ------
    if (timer_elapsed32(last_led_refresh) >= 50) {
        last_led_refresh = timer_read32();
        refresh_leds();
    }

    // ------ read slider --------
    if (timer_elapsed32(last_slider_read) < 10) {
        return;
    }
    last_slider_read = timer_read32();

    int16_t raw = analogReadPin(SLIDER_PIN);
    if (slider_smooth < 0) {
        slider_smooth = raw; // first sample initializes the filter
        return;
    }
    slider_smooth = (slider_smooth * 3 + raw) / 4; // smooth ADC noise
    int16_t smoothed = (int16_t)slider_smooth;

    if (slider_anchor < 0) {
        slider_anchor = smoothed; // adopt current position at boot, no tap
        return;
    }

    while (smoothed - slider_anchor >= SLIDER_STEP) {
        tap_code_delay(KC_AUDIO_VOL_UP, 5);
        slider_anchor += SLIDER_STEP;
    }
    while (slider_anchor - smoothed >= SLIDER_STEP) {
        tap_code_delay(KC_AUDIO_VOL_DOWN, 5);
        slider_anchor -= SLIDER_STEP;
    }
}

// ----------------------
// Key event handling: TTS hold, mute single tap / hang-up double tap
// ----------------------
bool process_record_user(uint16_t keycode, keyrecord_t *record) {
    if (keycode == MC_TTS) {
        if (record->event.pressed) {
            dictating = true;
            register_code16(LALT(KC_M));
        } else {
            unregister_code16(LALT(KC_M));
            dictating = false;
        }
        refresh_leds();
        return false;
    }

    if (keycode == MC_MUTE_HANGUP) {
        if (record->event.pressed) {
            if (tap_pending && timer_elapsed32(tap_press_time) <= DOUBLE_TAP_MS) {
                // Second tap within the window: hang up instead of muting
                tap_pending = false;
                send_hangup();
            } else {
                // A stale pending tap timed out before scan could flush it
                if (tap_pending) {
                    tap_pending = false;
                    send_single_mute();
                }
                tap_pending    = true;
                tap_press_time = timer_read32();
            }
        }
        return false;
    }
    return true;
}
