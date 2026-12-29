#include "modules/nrf24/nrf24_tools.h"
#include "config/board_pins.h"
#include "config/theme.h"
#include "hal/spi_bus.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/logger.h"
#include "ui/display_ui.h"
#include <RadioLib.h>

namespace {
Module* nrfMod = nullptr;
nRF24* nrf = nullptr;
constexpr uint8_t kPipeAddr[5] = { 0x01, 0x23, 0x45, 0x67, 0x89 };

bool initNrf24(int& outCode) {
    outCode = -999;
    if (!SpiBus::lock(400)) {
        Logger::error("NRF24", "Timeout mutex SPI");
        return false;
    }
    SpiBus::deselectAll();
    delay(15);

    if (!nrf || !nrfMod) {
        nrfMod = new Module(BS_PIN_NRF24_CS, BS_PIN_NRF24_IRQ, BS_PIN_NRF24_CE, RADIOLIB_NC, SpiBus::instance());
        nrf = new nRF24(nrfMod);
    }

    // Ajuste obrigatorio RadioLib 7.x para nRF24 no T-Embed Plus (ver page_nrf24.h)
    nrfMod->spiConfig.widths[RADIOLIB_MODULE_SPI_WIDTH_STATUS] = Module::BITS_0;
    nrfMod->spiConfig.statusPos = 0;

    int st = nrf->begin(2476, 1000, 0, 5);
    outCode = st;
    if (st == RADIOLIB_ERR_NONE) {
        nrf->setAddressWidth(5);
        nrf->setAutoAck(false);
        nrf->setReceivePipe(0, kPipeAddr);
        Logger::info("NRF24", "nRF24L01 Plus inicializado com sucesso (HSPI)");
    } else {
        Logger::error("NRF24", "nrf->begin falhou, code=" + String(st));
    }
    SpiBus::deselectAll();
    SpiBus::unlock();
    return (st == RADIOLIB_ERR_NONE);
}

void stopNrf24() {
    if (nrf && SpiBus::lock(200)) {
        SpiBus::deselectAll();
        nrf->standby();
        digitalWrite(BS_PIN_NRF24_CE, LOW);
        SpiBus::deselectAll();
        SpiBus::unlock();
    }
}

void runSpectrum24GHz() {
    int errCode = 0;
    if (!initNrf24(errCode)) {
        DisplayUI::drawToast(("Erro nRF24 code: " + String(errCode)).c_str(), true, 1300);
        return;
    }

    constexpr int kChannels = 126;
    uint8_t energy[kChannels] = {0};

    DisplayUI::clear();
    DisplayUI::drawHeader("NRF24 2.4GHZ SCAN");
    DisplayUI::drawFooter("2400 - 2525 MHz (126 ch)", "Back: Sair");

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();

        for (int ch = 0; ch < kChannels; ch++) {
            if ((ch & 31) == 0) PowerPmu::feedWatchdog();
            if (SpiBus::lock(100)) {
                SpiBus::deselectAll();
                nrf->setFrequency(2400 + ch);
                nrf->startReceive();
                delayMicroseconds(160);
                bool busy = nrf->isCarrierDetected();
                nrf->standby();
                SpiBus::deselectAll();
                SpiBus::unlock();
                if (busy) {
                    energy[ch] = min(255, energy[ch] + 45);
                } else {
                    energy[ch] = (energy[ch] > 8) ? (energy[ch] - 8) : 0;
                }
            }
        }

        if (SpiBus::lock(200)) {
            auto& tft = DisplayUI::tft();
            tft.fillRect(10, bs_theme::kContentY + 2, 300, 112, bs_theme::kBgBlack);
            tft.setTextSize(1);
            tft.setTextColor(bs_theme::kTextMuted, bs_theme::kBgBlack);
            tft.setCursor(14, bs_theme::kContentY + 4);
            tft.print("Wi-Fi Ch1(12)    Ch6(37)    Ch11(62)    BLE/ISM");

            for (int ch = 0; ch < kChannels; ch++) {
                int h = map(energy[ch], 0, 255, 2, 86);
                uint16_t col = (energy[ch] > 110) ? bs_theme::kRedBright :
                               (energy[ch] > 40)  ? bs_theme::kRedAccent : bs_theme::kCardGray;
                tft.fillRect(28 + ch * 2, bs_theme::kContentY + 110 - h, 2, h, col);
            }
            SpiBus::deselectAll();
            SpiBus::unlock();
        }
        delay(20);
    }
    stopNrf24();
}

void runHardwareTest() {
    int errCode = 0;
    bool ok = initNrf24(errCode);
    stopNrf24();
    DisplayUI::drawInfoBox("NRF24L01 PLUS CHECK", {
        ok ? "Status: [OK] Modulo integrado ativo" : ("Status: [ERRO] code=" + String(errCode)),
        "Bus:    HSPI Compartilhado (TFT/SD)",
        "Pinos:  CS=44  CE=43  SCK=11 MOSI=9 MISO=10",
        "Banda:  2.400 - 2.525 GHz (126 canais)",
        "Log salvo em /blacksh33p/logs/"
    });
    while (InputEncoder::poll() != InputEvent::Back) {
        PowerPmu::feedWatchdog();
        delay(15);
    }
}

uint8_t gRawChannel = 76;
uint8_t gLastRawPacket[32] = {0};
size_t gLastRawLen = 0;

void runRawReceiver() {
    int errCode = 0;
    if (!initNrf24(errCode)) {
        DisplayUI::drawToast(("Erro nRF24 code: " + String(errCode)).c_str(), true, 1300);
        return;
    }

    uint32_t gotCount = 0;
    auto renderStatus = [&]() {
        DisplayUI::drawInfoBox("NRF24 RX RAW", {
            "Canal: " + String(gRawChannel) + " (" + String(2400 + gRawChannel) + " MHz)",
            "Endereco: 01:23:45:67:89",
            "Pacotes capturados: " + String(gotCount),
            "Girar: muda canal",
            "Back: Sair"
        });
    };
    renderStatus();

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Up && gRawChannel < 125) {
            gRawChannel++;
            if (SpiBus::lock(100)) { SpiBus::deselectAll(); nrf->setFrequency(2400 + gRawChannel); SpiBus::deselectAll(); SpiBus::unlock(); }
            renderStatus();
        } else if (ev == InputEvent::Down && gRawChannel > 0) {
            gRawChannel--;
            if (SpiBus::lock(100)) { SpiBus::deselectAll(); nrf->setFrequency(2400 + gRawChannel); SpiBus::deselectAll(); SpiBus::unlock(); }
            renderStatus();
        }

        if (SpiBus::lock(100)) {
            SpiBus::deselectAll();
            uint8_t buf[32] = {0};
            int state = nrf->receive(buf, 32);
            SpiBus::deselectAll();
            SpiBus::unlock();
            if (state == RADIOLIB_ERR_NONE) {
                memcpy(gLastRawPacket, buf, 32);
                gLastRawLen = 32;
                gotCount++;
                char hexLine[80];
                int o = 0;
                for (int b = 0; b < 16 && o < 70; b++) o += snprintf(hexLine + o, sizeof(hexLine) - o, "%02X ", buf[b]);
                Logger::info("NRF24", "RX RAW ch=" + String(gRawChannel) + " " + String(hexLine));
                renderStatus();
            }
        }
        delay(10);
    }
    stopNrf24();
}

void runRawTransmitter() {
    int errCode = 0;
    if (!initNrf24(errCode)) {
        DisplayUI::drawToast(("Erro nRF24 code: " + String(errCode)).c_str(), true, 1300);
        return;
    }

    uint32_t sentCount = 0;
    bool haveCapture = (gLastRawLen > 0);
    auto renderStatus = [&]() {
        DisplayUI::drawInfoBox("NRF24 TX RAW", {
            "Canal: " + String(gRawChannel) + " (" + String(2400 + gRawChannel) + " MHz)",
            haveCapture ? "Payload: ultimo capturado (32B)" : "Payload: padrao teste 0xAA/0x55",
            "Pacotes enviados: " + String(sentCount),
            "OK: Enviar 1x | Girar: continuo",
            "Back: Sair"
        });
    };
    renderStatus();

    bool continuous = false;
    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Up || ev == InputEvent::Down) {
            continuous = !continuous;
            renderStatus();
        }

        if (ev == InputEvent::Select || continuous) {
            uint8_t buf[32];
            if (haveCapture) {
                memcpy(buf, gLastRawPacket, 32);
            } else {
                for (int i = 0; i < 32; i++) buf[i] = (i % 2 == 0) ? 0xAA : 0x55;
            }
            if (SpiBus::lock(200)) {
                SpiBus::deselectAll();
                nrf->transmit(buf, 32, 0);
                SpiBus::deselectAll();
                SpiBus::unlock();
                sentCount++;
            }
            if (!continuous) renderStatus();
            else if ((sentCount % 20) == 0) renderStatus();
        }
        delay(continuous ? 10 : 15);
    }
    stopNrf24();
}
} // namespace

void Nrf24Tools::runMenu() {
    const std::vector<String> items = {
        "Analisador Espectro 2.4 GHz",
        "RX Raw (Canal Ajustavel)",
        "TX Raw (Replay / Teste)",
        "Diagnostico Hardware nRF24"
    };
    int sel = 0;
    DisplayUI::drawListScreen("NRF24L01 PLUS", items, sel);

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && sel + 1 < (int)items.size()) {
            sel++;
            DisplayUI::drawListScreen("NRF24L01 PLUS", items, sel);
        } else if (ev == InputEvent::Up && sel > 0) {
            sel--;
            DisplayUI::drawListScreen("NRF24L01 PLUS", items, sel);
        } else if (ev == InputEvent::Select) {
            if (sel == 0) runSpectrum24GHz();
            else if (sel == 1) runRawReceiver();
            else if (sel == 2) runRawTransmitter();
            else runHardwareTest();
            DisplayUI::drawListScreen("NRF24L01 PLUS", items, sel);
        }
        delay(15);
    }
}
