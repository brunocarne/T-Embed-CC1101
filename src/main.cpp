#include <Arduino.h>
#include <RadioLib.h>
#include <modules/CC1101/CC1101.h>
#include <vector>
#include "config/board_pins.h"
#include "hal/spi_bus.h"
#include "hal/power_pmu.h"
#include "hal/input_encoder.h"
#include "hal/storage_sd.h"
#include "hal/logger.h"
#include "ui/display_ui.h"
#include "modules/subghz/subghz_br.h"
#include "modules/nrf24/nrf24_tools.h"
#include "modules/ir/ir_br.h"
#include "modules/ble/ble_iphone.h"
#include "modules/chameleon/chameleon_ultra.h"
#include "modules/blespam/ble_spam.h"
#include "modules/wifi/wifi_tools.h"
#include "modules/wifiatk/wifi_attacks.h"
#include "modules/carrier/carrier_menu.h"

namespace
{
    const std::vector<MenuCard> kMainMenuCards = {
        {"SUB", "Sub-GHz Brasil", "HT6P20B / EV1527 / RSSI / .SUB"},
        {"2.4", "nRF24L01 Plus", "Espectro 2.4 GHz (126 ch) & Test"},
        {"CAR", "Carrier", "Portadora Sub-GHz & 2.4 GHz"},
        {"IR ", "Infrared Brasil", "Captura Decoder, Presets & .IR"},
        {"BLE", "iPhone & BLE", "Transferir SD (iOS) / Scanner"},
        {"SPM", "BLE Spam", "Apple/Samsung/Google/MS Popup"},
        {"LF ", "Chameleon Ultra", "BLE 125 kHz EM410x & Gravar T5577"},
        {"WFI", "WiFi Tools", "STA/AP/Info/Sniffer/Canal"},
        {"WFA", "WiFi Ataques", "Deauth/Beacon Spam/Karma/Evil Portal"},
        {"SD ", "Cartao SD & Logs", "Navegador de Pastas / Montar / Log"},
        {"PWR", "Sistema & Power", "Bateria / Logs / Power Off"}};

    int gSelectedCard = 0;

    void showSystemLogsScreen()
    {
        Logger::flushToSd();
        const auto &logs = Logger::recentLines();
        if (logs.empty())
        {
            DisplayUI::drawToast("Sem logs em RAM", false, 800);
            return;
        }

        int sel = (int)logs.size() - 1;
        DisplayUI::drawListScreen("LOGS (/blacksh33p/logs)", logs, sel, "Back: Voltar");

        while (true)
        {
            PowerPmu::feedWatchdog();
            InputEvent ev = InputEncoder::poll();
            if (ev == InputEvent::Back)
                break;
            if (ev == InputEvent::ComboLauncher)
                PowerPmu::returnToLauncher();
            if (ev == InputEvent::Down && sel + 1 < (int)logs.size())
            {
                sel++;
                DisplayUI::drawListScreen("LOGS (/blacksh33p/logs)", logs, sel, "Back: Voltar");
            }
            else if (ev == InputEvent::Up && sel > 0)
            {
                sel--;
                DisplayUI::drawListScreen("LOGS (/blacksh33p/logs)", logs, sel, "Back: Voltar");
            }
            else if (ev == InputEvent::Select)
            {
                DisplayUI::drawInfoBox("DETALHE DO LOG", {logs[sel].substring(0, min((int)logs[sel].length(), 44)),
                                                          logs[sel].length() > 44 ? logs[sel].substring(44, min((int)logs[sel].length(), 88)) : "",
                                                          logs[sel].length() > 88 ? logs[sel].substring(88) : "",
                                                          "",
                                                          "Arquivo SD: /blacksh33p/logs/blacksh33p.log"});
                while (InputEncoder::poll() != InputEvent::Back)
                {
                    PowerPmu::feedWatchdog();
                    delay(15);
                }
                DisplayUI::drawListScreen("LOGS (/blacksh33p/logs)", logs, sel, "Back: Voltar");
            }
            delay(15);
        }
    }

    void runSdMenu()
    {
        const std::vector<String> items = {
            "Modo USB Pendrive (Montar no PC)",
            "Explorar Pastas e Arquivos SD",
            "Ver Logs (/blacksh33p/logs)",
            "Remontar Cartao SD Interno",
            "Status & Espaco do Cartao"};
        int sel = 0;
        DisplayUI::drawListScreen("CARTAO SD INTERNO", items, sel);

        while (true)
        {
            PowerPmu::feedWatchdog();
            InputEvent ev = InputEncoder::poll();
            if (ev == InputEvent::Back)
                break;
            if (ev == InputEvent::ComboLauncher)
                PowerPmu::returnToLauncher();
            if (ev == InputEvent::Down && sel + 1 < (int)items.size())
            {
                sel++;
                DisplayUI::drawListScreen("CARTAO SD INTERNO", items, sel);
            }
            else if (ev == InputEvent::Up && sel > 0)
            {
                sel--;
                DisplayUI::drawListScreen("CARTAO SD INTERNO", items, sel);
            }
            else if (ev == InputEvent::Select)
            {
                if (sel == 0)
                {
                    StorageSD::runUsbMassStorageScreen();
                }
                else if (sel == 1)
                {
                    while (true)
                    {
                        String chosen;
                        if (!StorageSD::browseInteractive("/", "", chosen))
                            break;
                        StorageSD::viewTextFileScreen(chosen);
                    }
                }
                else if (sel == 2)
                {
                    showSystemLogsScreen();
                }
                else if (sel == 3)
                {
                    StorageSD::unmount();
                    bool ok = StorageSD::mount();
                    DisplayUI::drawToast(ok ? "SD montado com sucesso!" : "Falha ao montar SD", !ok, 1000);
                }
                else if (sel == 4)
                {
                    DisplayUI::drawInfoBox("STATUS CARTAO SD", {StorageSD::isMounted() ? ("Estado: Montado @ " + String(StorageSD::mountedFreqHz() / 1000000UL) + " MHz") : "Estado: Desmontado",
                                                                "Total:  " + String((unsigned long)StorageSD::totalMB()) + " MB",
                                                                "Usado:  " + String((unsigned long)StorageSD::usedMB()) + " MB",
                                                                "Log SD: /blacksh33p/logs/blacksh33p.log"});
                    while (InputEncoder::poll() != InputEvent::Back)
                    {
                        PowerPmu::feedWatchdog();
                        delay(15);
                    }
                }
                DisplayUI::drawListScreen("CARTAO SD INTERNO", items, sel);
            }
            delay(15);
        }
    }

    void runPowerMenu()
    {
        const std::vector<String> items = {
            "Ver Logs de Erro (Tela & SD)",
            "Power Off (Acorda no Back)",
            "Voltar ao Dualboot Launcher",
            "Info Bateria & Hardware"};
        int sel = 0;
        DisplayUI::drawListScreen("SISTEMA & POWER", items, sel);

        while (true)
        {
            PowerPmu::feedWatchdog();
            InputEvent ev = InputEncoder::poll();
            if (ev == InputEvent::Back)
                break;
            if (ev == InputEvent::ComboLauncher)
                PowerPmu::returnToLauncher();
            if (ev == InputEvent::Down && sel + 1 < (int)items.size())
            {
                sel++;
                DisplayUI::drawListScreen("SISTEMA & POWER", items, sel);
            }
            else if (ev == InputEvent::Up && sel > 0)
            {
                sel--;
                DisplayUI::drawListScreen("SISTEMA & POWER", items, sel);
            }
            else if (ev == InputEvent::Select)
            {
                if (sel == 0)
                {
                    showSystemLogsScreen();
                }
                else if (sel == 1)
                {
                    Logger::info("PWR", "Entrando em Power Off (deep sleep EXT0 GPIO 6)");
                    Logger::flushToSd();
                    DisplayUI::drawToast("Desligando (Back religa)...", false, 500);
                    PowerPmu::powerOff();
                }
                else if (sel == 2)
                {
                    Logger::info("PWR", "Reiniciando para Dualboot Launcher");
                    Logger::flushToSd();
                    PowerPmu::returnToLauncher();
                }
                else if (sel == 3)
                {
                    BatteryStatus bat = PowerPmu::readBattery();
                    DisplayUI::drawInfoBox("BLACK SH33P HW", {"Placa:   " BS_BOARD_NAME,
                                                              "Versao:  " BS_FW_VERSION,
                                                              "Bateria: " + String(bat.percent) + "% (" + String(bat.voltageMv) + " mV)",
                                                              "SD Bus:  HSPI " + String(StorageSD::mountedFreqHz() / 1000000UL) + " MHz",
                                                              "Watchdog: Ativo (12s)"});
                    while (InputEncoder::poll() != InputEvent::Back)
                    {
                        PowerPmu::feedWatchdog();
                        delay(15);
                    }
                }
                DisplayUI::drawListScreen("SISTEMA & POWER", items, sel);
            }
            delay(15);
        }
    }
} // namespace

void setup()
{
    Serial.begin(115200);
    Logger::begin();
    PowerPmu::begin();
    PowerPmu::initWatchdog(12);
    SpiBus::begin();
    InputEncoder::begin();

    // IMPORTANTE: DisplayUI::begin() inicializa o controlador HSPI do TFT_eSPI
    // e vincula essa mesma instancia HSPI ao SpiBus antes do SD/CC1101/nRF24!
    DisplayUI::begin();
    StorageSD::mount();
    DisplayUI::loadThemeFromSd();

    Logger::info("BOOT", String("Black Sh33p ") + BS_FW_VERSION + " pronto");
    DisplayUI::drawSplash();
    delay(200);
    DisplayUI::drawMainMenu(kMainMenuCards, gSelectedCard);
}

void loop()
{
    PowerPmu::feedWatchdog();
    InputEvent ev = InputEncoder::poll();

    if (ev == InputEvent::ComboLauncher)
    {
        Logger::info("PWR", "Combo 3s -> Dualboot Launcher");
        Logger::flushToSd();
        PowerPmu::returnToLauncher();
    }
    else if (ev == InputEvent::Down)
    {
        gSelectedCard = (gSelectedCard + 1) % (int)kMainMenuCards.size();
        DisplayUI::drawMainMenu(kMainMenuCards, gSelectedCard);
    }
    else if (ev == InputEvent::Up)
    {
        gSelectedCard = (gSelectedCard - 1 + (int)kMainMenuCards.size()) % (int)kMainMenuCards.size();
        DisplayUI::drawMainMenu(kMainMenuCards, gSelectedCard);
    }
    else if (ev == InputEvent::Select)
    {
        switch (gSelectedCard)
        {
        case 0:
            SubGhzBR::runMenu();
            break;
        case 1:
            Nrf24Tools::runMenu();
            break;
        case 2:
            CarrierMenu::runMenu();
            break;
        case 3:
            IrBR::runMenu();
            break;
        case 4:
            BleIphone::runMenu();
            break;
        case 5:
            BleSpam::runMenu();
            break;
        case 6:
            ChameleonUltra::runMenu();
            break;
        case 7:
            WifiTools::runMenu();
            break;
        case 8:
            WifiAttacks::runMenu();
            break;
        case 9:
            runSdMenu();
            break;
        case 10:
            runPowerMenu();
            break;
        }
        DisplayUI::drawMainMenu(kMainMenuCards, gSelectedCard);
    }

    delay(15);
}
