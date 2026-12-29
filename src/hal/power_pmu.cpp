#include "hal/power_pmu.h"
#include "config/board_pins.h"
#include <Wire.h>
#include <esp_sleep.h>
#include <esp_task_wdt.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <driver/rtc_io.h>

#define XPOWERS_CHIP_BQ25896
#include <XPowersLib.h>
#include <bq27220.h>

namespace {
XPowersPPM pmu;
BQ27220 gauge;
bool pmuReady = false;
bool gaugeReady = false;

void waitButtonsRelease() {
    pinMode(BS_PIN_ENC_KEY, INPUT_PULLUP);
    pinMode(BS_PIN_BACK_KEY, INPUT_PULLUP);
    uint32_t start = millis();
    while ((millis() - start) < 3000U) {
        if (digitalRead(BS_PIN_ENC_KEY) == HIGH && digitalRead(BS_PIN_BACK_KEY) == HIGH) break;
        delay(10);
    }
    delay(80);
}

void selectLauncherPartitionIfNeeded() {
    // loznoc/dualboot fica na particao TEST e intercepta qualquer DEEPSLEEP_RESET.
    const esp_partition_t* testPart =
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_TEST, nullptr);
    if (testPart != nullptr) {
        return;
    }

    // Fallback M5Launcher (FACTORY ou OTA_0)
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_t* launcher =
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
    if (!launcher) {
        launcher = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
    }
    if (launcher && running && launcher != running) {
        esp_ota_set_boot_partition(launcher);
    }
}
} // namespace

void PowerPmu::begin() {
    // Libera GPIO 6 do dominio RTC caso tenha acabado de acordar do deep sleep
    rtc_gpio_deinit((gpio_num_t)BS_PIN_BACK_KEY);

    pinMode(BS_PIN_PWR_EN, OUTPUT);
    digitalWrite(BS_PIN_PWR_EN, HIGH);

    Wire.begin(BS_PIN_I2C_SDA, BS_PIN_I2C_SCL);

    pmuReady = pmu.init(Wire, BS_PIN_I2C_SDA, BS_PIN_I2C_SCL, BS_I2C_ADDR_BQ25896);
    if (pmuReady) {
        pmu.disableWatchdog();
        pmu.enableMeasure();
        pmu.enableCharge();
    }

    gaugeReady = gauge.begin();
}

void PowerPmu::initWatchdog(uint32_t timeoutSec) {
    esp_task_wdt_init(timeoutSec, true);
    esp_task_wdt_add(NULL);
}

void PowerPmu::feedWatchdog() {
    esp_task_wdt_reset();
}

BatteryStatus PowerPmu::readBattery() {
    BatteryStatus st;
    if (gaugeReady) {
        st.voltageMv = gauge.getVoltage();
        int soc = gauge.getStateOfCharge();
        if (soc >= 0 && soc <= 100) {
            st.percent = static_cast<int8_t>(soc);
        }
    }
    if (pmuReady) {
        st.charging = pmu.isCharging();
        st.usbPresent = pmu.isVbusIn();
        if (st.voltageMv == 0) {
            st.voltageMv = pmu.getBattVoltage();
        }
    }
    if (st.percent < 0 && st.voltageMv > 0) {
        int pct = map(constrain((int)st.voltageMv, 3300, 4200), 3300, 4200, 0, 100);
        st.percent = static_cast<int8_t>(pct);
    }
    return st;
}

void PowerPmu::powerOff() {
    waitButtonsRelease();

    pinMode(BS_PIN_TFT_BL, OUTPUT);
    digitalWrite(BS_PIN_TFT_BL, LOW);
    pinMode(BS_PIN_PN532_RST, OUTPUT);
    digitalWrite(BS_PIN_PN532_RST, LOW);
    pinMode(BS_PIN_IR_TX, OUTPUT);
    digitalWrite(BS_PIN_IR_TX, LOW);
    pinMode(BS_PIN_PWR_EN, OUTPUT);
    digitalWrite(BS_PIN_PWR_EN, LOW);

    selectLauncherPartitionIfNeeded();

    rtc_gpio_init((gpio_num_t)BS_PIN_BACK_KEY);
    rtc_gpio_set_direction((gpio_num_t)BS_PIN_BACK_KEY, RTC_GPIO_MODE_INPUT_ONLY);
    rtc_gpio_pullup_en((gpio_num_t)BS_PIN_BACK_KEY);
    rtc_gpio_pulldown_dis((gpio_num_t)BS_PIN_BACK_KEY);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_enable_ext0_wakeup((gpio_num_t)BS_PIN_BACK_KEY, 0);

    esp_deep_sleep_start();
}

void PowerPmu::returnToLauncher() {
    // O bootloader loznoc/dualboot mantem o app atual em ESP.restart() (SW_CPU_RESET),
    // mas redireciona todo DEEPSLEEP_RESET direto para a tela do Dualboot Launcher!
    waitButtonsRelease();

    pinMode(BS_PIN_TFT_BL, OUTPUT);
    digitalWrite(BS_PIN_TFT_BL, LOW);

    selectLauncherPartitionIfNeeded();

    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_enable_timer_wakeup(15000ULL); // Acorda em 15ms direto no Dualboot Launcher
    esp_deep_sleep_start();
}
