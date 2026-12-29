#include "jammer_menu.h"
#include <Arduino.h>
#include <Preferences.h>
#include <CC1101.h>
#include <nRF24.h>
#include "jammer_pins.h"
#include "hal/spi_bus.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/logger.h"
#include "ui/display_ui.h"

namespace {

constexpr float  kSubPresets[] = { 300.0f, 315.0f, 390.0f, 433.42f, 433.92f, 434.42f, 868.0f, 868.3f, 915.0f };
constexpr size_t kSubCount = sizeof(kSubPresets) / sizeof(kSubPresets[0]);
constexpr uint8_t kCanais2g[] = { 2, 26, 80 };   // 2402 / 2426 / 2480 MHz
constexpr size_t kCanais2gCount = 3;
constexpr uint16_t kDwellPadrao = 40;
constexpr uint16_t kDwell2g = 10;

enum Backend2g : uint8_t { BACKEND_NRF = 0, BACKEND_INTERNO = 1 };

struct Estado {
    uint8_t  presetIdx = 4;
    uint8_t  canal2g   = 0;
    uint8_t  backend   = BACKEND_NRF;
    uint16_t dwellMs   = kDwellPadrao;
    bool     autoSub   = true;
    bool     subAtivo  = false;
    bool     doisGAtivo = false;
} g;

CC1101 radioSub(SpiBus::bus(), BS_CC1101_CS, BS_CC1101_GDO0, RADIOLIB_NC);
nRF24  radio2g (SpiBus::bus(), BS_NRF24_CSN, BS_NRF24_CE);
Preferences prefs;

void carregarConfig() {
    prefs.begin("jammer", true);
    g.presetIdx = prefs.getUChar("preset", 4) % kSubCount;
    g.backend   = prefs.getUChar("backend", BACKEND_NRF) % 2;
    g.dwellMs   = prefs.getUShort("dwell", kDwellPadrao);
    g.autoSub   = prefs.getBool("auto", true);
    prefs.end();
    if (g.dwellMs < 20 || g.dwellMs > 500) g.dwellMs = kDwellPadrao;
}

void salvarConfig() {
    prefs.begin("jammer", false);
    prefs.putUChar("preset", g.presetIdx);
    prefs.putUChar("backend", g.backend);
    prefs.putUShort("dwell", g.dwellMs);
    prefs.putBool("auto", g.autoSub);
    prefs.end();
}

// ---- Sub-GHz ----

bool subInit() {
    if (radioSub.begin() != RADIOLIB_ERR_NONE) return false;
    radioSub.setOutputPower(10);
    return radioSub.setFrequency(kSubPresets[g.presetIdx]) == RADIOLIB_ERR_NONE;
}

void subCarrier() {
    if (radioSub.transmitDirect() != RADIOLIB_ERR_NONE) {
        Logger::info("JAM", "Portadora CC1101 falhou");
        g.subAtivo = false;
    }
}

void subIrPara(uint8_t idx) {
    g.presetIdx = idx % kSubCount;
    radioSub.standby();
    radioSub.setFrequency(kSubPresets[g.presetIdx]);
    if (g.subAtivo) subCarrier();
}

void subLigar() {
    if (!subInit()) { Logger::info("JAM", "Init CC1101 falhou"); return; }
    subCarrier();
    Logger::info("JAM", "Sub-GHz ON " + String(kSubPresets[g.presetIdx], 2) + " MHz");
}

void subDesligar() {
    radioSub.standby();
    g.subAtivo = false;
}

// ---- 2.4 GHz ----

bool g2Init() {
    return radio2g.begin() == RADIOLIB_ERR_NONE;
}

void g2IrParaCanal() {
    radio2g.standby();
    radio2g.setFrequency(2400.0f + kCanais2g[g.canal2g]);
    radio2g.transmitDirect();
}

void g2Ligar() {
    if (!g2Init()) { Logger::info("JAM", "Init nRF24 falhou"); return; }
    g.canal2g = 0;
    g2IrParaCanal();
    Logger::info("JAM", "2.4 GHz ON");
}

void g2Desligar() {
    radio2g.standby();
    g.doisGAtivo = false;
}

void pararTudo() {
    if (g.subAtivo) subDesligar();
    if (g.doisGAtivo) g2Desligar();
}

String rotuloSub() { return String(kSubPresets[g.presetIdx], 2) + " MHz"; }

std::vector<String> montarItens() {
    return {
        String("Sub-GHz: ") + (g.subAtivo ? "ATIVO" : "parado") + " @ " + rotuloSub(),
        String("2.4 GHz: ") + (g.doisGAtivo ? "ATIVO" : "parado") + " / " + (g.backend == BACKEND_NRF ? "nRF24" : "interno"),
        "Alternar Sub-GHz",
        "Alternar 2.4 GHz",
        String("Modo Sub-GHz: ") + (g.autoSub ? "AUTO" : "MANUAL"),
        String("Frequencia manual: ") + rotuloSub(),
        String("Backend 2.4: ") + (g.backend == BACKEND_NRF ? "nRF24" : "BLE interno"),
        "Dwell: " + String(g.dwellMs) + " ms",
        "Parar tudo"
    };
}

} // namespace

void JammerMenu::runMenu() {
    carregarConfig();
    int sel = 0;
    uint32_t tSub = millis(), t2g = millis();
    DisplayUI::drawListScreen("JAMMER", montarItens(), sel, "Back: Parar e sair");

    while (true) {
        PowerPmu::feedWatchdog();

        uint32_t agora = millis();
        if (g.subAtivo && g.autoSub && agora - tSub >= g.dwellMs) {
            tSub = agora;
            subIrPara((g.presetIdx + 1) % kSubCount);
        }
        if (g.doisGAtivo && agora - t2g >= kDwell2g) {
            t2g = agora;
            g.canal2g = (g.canal2g + 1) % kCanais2gCount;
            g2IrParaCanal();
        }

        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) { pararTudo(); PowerPmu::returnToLauncher(); }
        if (ev == InputEvent::Down && sel + 1 < (int)montarItens().size()) sel++;
        else if (ev == InputEvent::Up && sel > 0) sel--;
        else if (ev == InputEvent::Select) {
            switch (sel) {
                case 0: g.subAtivo ? subDesligar() : (g.subAtivo = true, subLigar()); break;
                case 1: g.doisGAtivo ? g2Desligar() : (g.doisGAtivo = true, g2Ligar()); break;
                case 2: g.subAtivo ? subDesligar() : (g.subAtivo = true, subLigar()); break;
                case 3: g.doisGAtivo ? g2Desligar() : (g.doisGAtivo = true, g2Ligar()); break;
                case 4: g.autoSub = !g.autoSub; salvarConfig(); break;
                case 5: subIrPara((g.presetIdx + 1) % kSubCount); salvarConfig(); break;
                case 6: g.backend = (g.backend + 1) % 2; salvarConfig(); break;
                case 7:
                    g.dwellMs = (g.dwellMs >= 500) ? 20 : g.dwellMs + 20;
                    salvarConfig();
                    break;
                case 8: pararTudo(); break;
            }
        }
        DisplayUI::drawListScreen("JAMMER", montarItens(), sel, "Back: Parar e sair");
        delay(5);
    }

    pararTudo();
    salvarConfig();
    Logger::info("JAM", "Menu encerrado, radios em standby");
}