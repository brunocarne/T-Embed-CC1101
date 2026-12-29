#pragma once
#include <Arduino.h>

struct BatteryStatus {
    uint16_t voltageMv = 0;
    int8_t percent = -1;
    bool charging = false;
    bool usbPresent = false;
};

class PowerPmu {
public:
    static void begin();
    static void initWatchdog(uint32_t timeoutSec = 12);
    static void feedWatchdog();
    static BatteryStatus readBattery();
    static void powerOff();
    static void returnToLauncher();
};
