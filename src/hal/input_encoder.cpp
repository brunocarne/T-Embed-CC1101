#include "hal/input_encoder.h"
#include "config/board_pins.h"
#include <RotaryEncoder.h>

namespace {
RotaryEncoder* encoder = nullptr;
long lastPos = 0;
uint32_t lastSelectMs = 0;
uint32_t lastBackMs = 0;
uint32_t comboStartMs = 0;
bool prevSelectDown = false;
bool prevBackDown = false;

void IRAM_ATTR checkEncoderISR() {
    if (encoder) encoder->tick();
}
}

void InputEncoder::begin() {
    pinMode(BS_PIN_ENC_KEY, INPUT_PULLUP);
    pinMode(BS_PIN_BACK_KEY, INPUT_PULLUP);

    encoder = new RotaryEncoder(BS_PIN_ENC_A, BS_PIN_ENC_B, RotaryEncoder::LatchMode::TWO03);
    attachInterrupt(digitalPinToInterrupt(BS_PIN_ENC_A), checkEncoderISR, CHANGE);
    attachInterrupt(digitalPinToInterrupt(BS_PIN_ENC_B), checkEncoderISR, CHANGE);
    lastPos = encoder->getPosition();
}

InputEvent InputEncoder::poll() {
    if (!encoder) return InputEvent::None;
    encoder->tick();

    bool selDown = (digitalRead(BS_PIN_ENC_KEY) == LOW);
    bool backDown = (digitalRead(BS_PIN_BACK_KEY) == LOW);
    uint32_t now = millis();

    // Combo Encoder + Back por 3s -> volta para Dualboot Launcher
    if (selDown && backDown) {
        if (comboStartMs == 0) comboStartMs = now;
        if ((now - comboStartMs) >= 3000) {
            comboStartMs = 0;
            return InputEvent::ComboLauncher;
        }
        return InputEvent::None;
    } else {
        comboStartMs = 0;
    }

    long pos = encoder->getPosition();
    if (pos > lastPos) {
        lastPos = pos;
        return InputEvent::Down;
    }
    if (pos < lastPos) {
        lastPos = pos;
        return InputEvent::Up;
    }

    if (selDown && !prevSelectDown && (now - lastSelectMs) > 180) {
        lastSelectMs = now;
        prevSelectDown = true;
        return InputEvent::Select;
    }
    if (!selDown) prevSelectDown = false;

    if (backDown && !prevBackDown && (now - lastBackMs) > 180) {
        lastBackMs = now;
        prevBackDown = true;
        return InputEvent::Back;
    }
    if (!backDown) prevBackDown = false;

    return InputEvent::None;
}
