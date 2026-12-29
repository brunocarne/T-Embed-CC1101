#include "hal/spi_bus.h"
#include "config/board_pins.h"

SemaphoreHandle_t SpiBus::mutex_ = nullptr;
SPIClass* SpiBus::sharedSpi_ = nullptr;

void SpiBus::begin() {
    if (!mutex_) {
        mutex_ = xSemaphoreCreateRecursiveMutex();
    }
    deselectAll();
}

void SpiBus::bindSharedSpi(SPIClass* sharedBus) {
    sharedSpi_ = sharedBus;
    deselectAll();
}

void SpiBus::deselectAll() {
    const int csPins[] = {
        BS_PIN_TFT_CS,
        BS_PIN_SD_CS,
        BS_PIN_CC1101_CS,
        BS_PIN_NRF24_CS
    };
    for (int pin : csPins) {
        if (pin >= 0) {
            pinMode(pin, OUTPUT);
            digitalWrite(pin, HIGH);
        }
    }
    if (BS_PIN_NRF24_CE >= 0) {
        pinMode(BS_PIN_NRF24_CE, OUTPUT);
        digitalWrite(BS_PIN_NRF24_CE, LOW);
    }
}

bool SpiBus::lock(uint32_t timeoutMs) {
    if (!mutex_) return true;
    return xSemaphoreTakeRecursive(mutex_, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

void SpiBus::unlock() {
    if (mutex_) {
        xSemaphoreGiveRecursive(mutex_);
    }
}

SPIClass& SpiBus::instance() {
    if (sharedSpi_) {
        return *sharedSpi_;
    }
    return SPI;
}
