#pragma once
// =============================================================================
// pacman_input.h  —  Button input for ESP32-S3 Pac-Man
// =============================================================================
//
// GPIO pin assignments (from buttons.txt / esphardware.txt):
//   All buttons: 10k pull-up to VCC, press = GND → digitalRead = LOW = active
//
// Pac-Man IN0 @ 0x5000  (active-LOW, all bits default HIGH = 0xFF):
//   bit 0  UP     joystick
//   bit 1  LEFT   joystick
//   bit 2  RIGHT  joystick
//   bit 3  DOWN   joystick
//   bit 4  Rack Test (DIP, keep HIGH = off)
//   bit 5  COIN1
//   bit 6  COIN2  (not wired, stays HIGH)
//   bit 7  SERVICE (not wired, stays HIGH)
//
// Pac-Man IN1 @ 0x5040  (active-LOW, default 0xFF):
//   bit 5  START1
//   bit 6  START2  (not wired, stays HIGH)
//   bit 7  Cabinet: 1=upright (hardwired HIGH)
//   other bits: player-2 joystick + service (not wired)
//
// Pac-Man DSW1 @ 0x5080  (DIP switches, fixed in firmware):
//   0xC9 = normal difficulty, normal ghosts, bonus@10k, 3 lives, 1C1C
//   See bit layout in pacman_emulator.cpp
// =============================================================================

#include <Arduino.h>

// ── GPIO Pins ────────────────────────────────────────────────────────────────
#define BTN_UP_PIN      12
#define BTN_DOWN_PIN    14
#define BTN_LEFT_PIN     3
#define BTN_RIGHT_PIN   10
#define BTN_COIN_PIN    46   // COIN1  (was BTN_SELECT_PIN)
#define BTN_START_PIN   18   // START1

// ── DIP switch defaults ───────────────────────────────────────────────────────
// DSW1: bit7=1(normal ghosts), bit6=1(normal diff), bit5:4=00(bonus 10k),
//       bit3:2=10(3 lives), bit1:0=01(1 coin 1 credit)
#define DSW1_DEFAULT    0xC9u

// IN1 cabinet type: bit7=1 = upright (config bit, not a button)
#define IN1_DEFAULT     0xFFu

// =============================================================================
void pacman_input_init() {
    pinMode(BTN_UP_PIN,    INPUT);
    pinMode(BTN_DOWN_PIN,  INPUT);
    pinMode(BTN_LEFT_PIN,  INPUT);
    pinMode(BTN_RIGHT_PIN, INPUT);
    pinMode(BTN_COIN_PIN,  INPUT);
    pinMode(BTN_START_PIN, INPUT);
}

// IN0 @ 0x5000  ----------------------------------------------------------------
static inline uint8_t pacman_read_in0() {
    uint8_t v = 0xFF;
    if (!digitalRead(BTN_UP_PIN))    v &= ~0x01u;
    if (!digitalRead(BTN_LEFT_PIN))  v &= ~0x02u;
    if (!digitalRead(BTN_RIGHT_PIN)) v &= ~0x04u;
    if (!digitalRead(BTN_DOWN_PIN))  v &= ~0x08u;
    // bit4 = Rack Test: keep HIGH (0x10 stays set)
    if (!digitalRead(BTN_COIN_PIN))  v &= ~0x20u;  // COIN1
    return v;
}

// IN1 @ 0x5040  ----------------------------------------------------------------
static inline uint8_t pacman_read_in1() {
    uint8_t v = IN1_DEFAULT;   // bit7=1 upright, rest high
    if (!digitalRead(BTN_START_PIN)) v &= ~0x20u;  // START1
    return v;
}

// DSW1 @ 0x5080  ---------------------------------------------------------------
static inline uint8_t pacman_read_dsw1() {
    return DSW1_DEFAULT;
}
