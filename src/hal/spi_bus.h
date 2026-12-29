#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

class SpiBus {
public:
    static void begin();
    static void bindSharedSpi(SPIClass* sharedBus);
    static void deselectAll();
    static bool lock(uint32_t timeoutMs = 250);
    static void unlock();
    static SPIClass& instance();

private:
    static SemaphoreHandle_t mutex_;
    static SPIClass* sharedSpi_;
};
