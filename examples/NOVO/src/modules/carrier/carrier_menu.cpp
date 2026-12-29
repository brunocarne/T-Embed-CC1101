#include "carrier_menu.h"
#include <Arduino.h>
#include <Preferences.h>
#include <RadioLib.h>
#include <modules/CC1101/CC1101.h>
#include <modules/nRF24/nRF24.h>
#include <NimBLEDevice.h>
#include <vector>
#include "carrier_pins.h"
#include "hal/spi_bus.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/logger.h"
#include "ui/display_ui.h"

namespace
{

    constexpr float kSubPresets[] = {300.0f, 315.0f, 390.0f, 433.42f, 433.92f, 434.42f, 868.0f, 868.3f, 915.0f};
    constexpr size_t kSubCount = sizeof(kSubPresets) / sizeof(kSubPresets[0]);
    constexpr uint8_t kCanais2g[] = {2, 26, 80}; // 2402 / 2426 / 2480 MHz
    constexpr size_t kCanais2gCount = 3;
    constexpr uint16_t kDwellPadrao = 40;
    constexpr uint16_t kDwell2g = 10;

    enum Backend2g : uint8_t
    {
        BACKEND_NRF = 0,
        BACKEND_INTERNO = 1
    };

    struct Estado
    {
        uint8_t presetIdx = 4;
        uint8_t canal2g = 0;
        uint8_t backend = BACKEND_NRF;
        uint16_t dwellMs = kDwellPadrao;
        bool autoSub = true;
        bool subAtivo = false;
        bool doisGAtivo = false;
    } g;

    Module modSub(BS_CC1101_CS, BS_CC1101_GDO0, RADIOLIB_NC, RADIOLIB_NC, SpiBus::instance());
    Module mod2g(BS_NRF24_CSN, RADIOLIB_NC, BS_NRF24_CE, RADIOLIB_NC, SpiBus::instance());
    CC1101 radioSub(&modSub);
    nRF24 radio2g(&mod2g);
    Preferences prefs;

    void carregarConfig()
    {
        prefs.begin("carrier", true);
        g.presetIdx = prefs.getUChar("preset", 4) % kSubCount;
        g.backend = prefs.getUChar("backend", BACKEND_NRF) % 2;
        g.dwellMs = prefs.getUShort("dwell", kDwellPadrao);
        g.autoSub = prefs.getBool("auto", true);
        prefs.end();
        if (g.dwellMs < 20 || g.dwellMs > 500)
            g.dwellMs = kDwellPadrao;
    }

    void salvarConfig()
    {
        prefs.begin("carrier", false);
        prefs.putUChar("preset", g.presetIdx);
        prefs.putUChar("backend", g.backend);
        prefs.putUShort("dwell", g.dwellMs);
        prefs.putBool("auto", g.autoSub);
        prefs.end();
    }

    // ---- Sub-GHz ----

    bool subInit()
    {
        if (BS_CC1101_CS < 0)
            return false;
        if (!SpiBus::lock())
            return false;
        SpiBus::deselectAll();
        int16_t st = radioSub.begin();
        if (st == RADIOLIB_ERR_NONE)
        {
            radioSub.setOutputPower(10);
            st = radioSub.setFrequency(kSubPresets[g.presetIdx]);
        }
        SpiBus::unlock();
        return st == RADIOLIB_ERR_NONE;
    }

    void subPortadora()
    {
        if (!SpiBus::lock())
            return;
        int16_t st = radioSub.transmitDirect();
        SpiBus::unlock();
        if (st != RADIOLIB_ERR_NONE)
        {
            Logger::info("RF", "Portadora CC1101 falhou");
            g.subAtivo = false;
        }
    }

    void subIrPara(uint8_t idx)
    {
        g.presetIdx = idx % kSubCount;
        if (!SpiBus::lock())
            return;
        radioSub.standby();
        radioSub.setFrequency(kSubPresets[g.presetIdx]);
        SpiBus::unlock();
        if (g.subAtivo)
            subPortadora();
    }

    void subLigar()
    {
        if (!subInit())
        {
            Logger::info("RF", "Init CC1101 falhou");
            return;
        }
        subPortadora();
        Logger::info("RF", "Sub-GHz ON " + String(kSubPresets[g.presetIdx], 2) + " MHz");
    }

    void subDesligar()
    {
        if (SpiBus::lock())
        {
            radioSub.standby();
            SpiBus::unlock();
        }
        g.subAtivo = false;
    }

    // ---- 2.4 GHz ----

    bool g2Init()
    {
        if (BS_NRF24_CSN < 0)
            return false;
        if (!SpiBus::lock())
            return false;
        SpiBus::deselectAll();
        int16_t st = radio2g.begin();
        SpiBus::unlock();
        return st == RADIOLIB_ERR_NONE;
    }

    void g2IrParaCanal()
    {
        if (!SpiBus::lock())
            return;
        radio2g.standby();
        radio2g.setFrequency(2400.0f + kCanais2g[g.canal2g]);
        radio2g.transmitDirect();
        SpiBus::unlock();
    }

    // O controller percorre 37/38/39 dentro de cada evento de advertising;
    // reiniciar a cada 10 ms re-enfileira o evento e revarre os tres canais.
    bool bleInicializado = false;
    bool bleDono = false;
    NimBLEAdvertising *bleAdv = nullptr;
    uint8_t blePayload[31];

    void bleGerarPayload()
    {
        blePayload[0] = 0x02;
        blePayload[1] = 0x01;
        blePayload[2] = 0x06;
        blePayload[3] = 0x03;
        blePayload[4] = 0x03;
        blePayload[5] = (uint8_t)random(256);
        blePayload[6] = (uint8_t)random(256);
        blePayload[7] = 0x17;
        blePayload[8] = 0xFF;
        for (int i = 9; i < 31; i++)
            blePayload[i] = (uint8_t)random(256);
    }

    void bleReiniciar()
    {
        if (!bleAdv)
            return;
        bleAdv->stop();
        bleGerarPayload();
        NimBLEAdvertisementData d;
        d.addData(blePayload, sizeof(blePayload));
        bleAdv->setAdvertisementData(d);
        bleAdv->start();
    }

    bool bleIniciar()
    {
        if (!bleInicializado)
        {
            NimBLEDevice::init("TEmbed");
            bleInicializado = true;
            bleDono = true;
        }
        if (NimBLEDevice::setPower(ESP_PWR_LVL_P9) != ESP_OK)
            return false;
        bleAdv = NimBLEDevice::getAdvertising();
        if (!bleAdv)
            return false;
        bleAdv->setMinInterval(0x20);
        bleAdv->setMaxInterval(0x20);
        bleAdv->setConnectableMode(BLE_GAP_CONN_MODE_UND);
        bleAdv->setDiscoverableMode(BLE_GAP_DISC_MODE_GEN);
        bleReiniciar();
        return true;
    }

    void bleParar()
    {
        if (bleAdv)
        {
            bleAdv->stop();
            bleAdv = nullptr;
        }
        if (bleDono && bleInicializado)
        {
            NimBLEDevice::deinit(true);
            bleInicializado = false;
            bleDono = false;
        }
    }

    void g2Ligar()
    {
        if (g.backend == BACKEND_INTERNO)
        {
            if (SpiBus::lock())
            {
                radio2g.standby();
                SpiBus::unlock();
            }
            if (!bleIniciar())
            {
                Logger::info("RF", "Init NimBLE falhou");
                return;
            }
            Logger::info("RF", "2.4 GHz ON (BLE interno)");
            return;
        }
        if (!g2Init())
        {
            Logger::info("RF", "Init nRF24 falhou");
            return;
        }
        g.canal2g = 0;
        g2IrParaCanal();
        Logger::info("RF", "2.4 GHz ON (nRF24)");
    }

    void g2Desligar()
    {
        if (g.backend == BACKEND_INTERNO)
            bleParar();
        else if (SpiBus::lock())
        {
            radio2g.standby();
            SpiBus::unlock();
        }
        g.doisGAtivo = false;
    }

    void pararTudo()
    {
        if (g.subAtivo)
            subDesligar();
        if (g.doisGAtivo)
            g2Desligar();
    }

    String rotuloSub() { return String(kSubPresets[g.presetIdx], 2) + " MHz"; }

    std::vector<String> montarItens()
    {
        return {
            String("Sub-GHz: ") + (g.subAtivo ? "ATIVO" : "parado") + " @ " + rotuloSub(),
            String("2.4 GHz: ") + (g.doisGAtivo ? "ATIVO" : "parado") + " / " + (g.backend == BACKEND_NRF ? "nRF24" : "interno"),
            "Alternar Sub-GHz",
            "Alternar 2.4 GHz",
            String("Modo Sub-GHz: ") + (g.autoSub ? "AUTO" : "MANUAL"),
            String("Frequencia manual: ") + rotuloSub(),
            String("Backend 2.4: ") + (g.backend == BACKEND_NRF ? "nRF24" : "BLE interno"),
            "Dwell: " + String(g.dwellMs) + " ms",
            "Parar tudo"};
    }

} // namespace

void CarrierMenu::runMenu()
{
    carregarConfig();
    int sel = 0;
    uint32_t tSub = millis(), t2g = millis();
    DisplayUI::drawListScreen("PORTADORA RF", montarItens(), sel, "Back: Parar e sair");

    while (true)
    {
        PowerPmu::feedWatchdog();

        uint32_t agora = millis();
        if (g.subAtivo && g.autoSub && agora - tSub >= g.dwellMs)
        {
            tSub = agora;
            subIrPara((g.presetIdx + 1) % kSubCount);
        }
        if (g.doisGAtivo && agora - t2g >= kDwell2g)
        {
            t2g = agora;
            if (g.backend == BACKEND_INTERNO)
            {
                bleReiniciar();
            }
            else
            {
                g.canal2g = (g.canal2g + 1) % kCanais2gCount;
                g2IrParaCanal();
            }
        }

        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back)
            break;
        if (ev == InputEvent::ComboLauncher)
        {
            pararTudo();
            PowerPmu::returnToLauncher();
        }
        if (ev == InputEvent::Down && sel + 1 < (int)montarItens().size())
            sel++;
        else if (ev == InputEvent::Up && sel > 0)
            sel--;
        else if (ev == InputEvent::Select)
        {
            switch (sel)
            {
            case 0:
                g.subAtivo ? subDesligar() : (g.subAtivo = true, subLigar());
                break;
            case 1:
                g.doisGAtivo ? g2Desligar() : (g.doisGAtivo = true, g2Ligar());
                break;
            case 2:
                g.subAtivo ? subDesligar() : (g.subAtivo = true, subLigar());
                break;
            case 3:
                g.doisGAtivo ? g2Desligar() : (g.doisGAtivo = true, g2Ligar());
                break;
            case 4:
                g.autoSub = !g.autoSub;
                salvarConfig();
                break;
            case 5:
                subIrPara((g.presetIdx + 1) % kSubCount);
                salvarConfig();
                break;
            case 6:
                if (g.doisGAtivo)
                    g2Desligar();
                g.backend = (g.backend + 1) % 2;
                salvarConfig();
                if (g.doisGAtivo)
                    g2Ligar();
                break;
            case 7:
                g.dwellMs = (g.dwellMs >= 500) ? 20 : g.dwellMs + 20;
                salvarConfig();
                break;
            case 8:
                pararTudo();
                break;
            }
        }
        DisplayUI::drawListScreen("PORTADORA RF", montarItens(), sel, "Back: Parar e sair");
        delay(5);
    }

    pararTudo();
    salvarConfig();
    Logger::info("RF", "Menu encerrado, radios em standby");
}
