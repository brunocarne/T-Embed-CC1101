#pragma once
#include <Arduino.h>

enum class InputEvent : uint8_t {
    None = 0,
    Up,
    Down,
    Select,
    Back,
    ComboLauncher
};

class InputEncoder {
public:
    static void begin();
    static InputEvent poll();
};
