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

    // Lazy init para garantir uso da instancia HSPI vinculada em DisplayUI::begin()
    Module *modSub = nullptr;
    CC1101 *radioSub = nullptr;
    Module *mod2g = nullptr;
    nRF24 *radio2g = nullptr;
    Preferences prefs;

    void restoreNrfCeIfActive()
    {
        if (g.doisGAtivo && g.backend == BACKEND_NRF && BS_NRF24_CE >= 0)
        {
            digitalWrite(BS_NRF24_CE, HIGH);
        }
    }

    void setCc1101BandSwitch(float freqMhz)
    {
        if (BS_CC1101_SW1 < 0 || BS_CC1101_SW0 < 0)
            return;
        pinMode(BS_CC1101_SW1, OUTPUT);
        pinMode(BS_CC1101_SW0, OUTPUT);
        if (freqMhz < 350.0f)
        {
            // 300 / 315 MHz
            digitalWrite(BS_CC1101_SW1, HIGH);
            digitalWrite(BS_CC1101_SW0, LOW);
        }
        else if (freqMhz < 600.0f)
        {
            // 390 / 433 MHz
            digitalWrite(BS_CC1101_SW1, HIGH);
            digitalWrite(BS_CC1101_SW0, HIGH);
        }
        else
        {
            // 868 / 915 MHz
            digitalWrite(BS_CC1101_SW1, LOW);
            digitalWrite(BS_CC1101_SW0, HIGH);
        }
    }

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

    bool subInit(int16_t &outCode)
    {
        outCode = -999;
        if (BS_CC1101_CS < 0)
            return false;

        setCc1101BandSwitch(kSubPresets[g.presetIdx]);

        if (!SpiBus::lock(400))
        {
            Logger::error("RF", "Timeout mutex SPI (CC1101)");
            return false;
        }
        SpiBus::deselectAll();
        delay(15);

        if (!radioSub || !modSub)
        {
            modSub = new Module(BS_CC1101_CS, BS_CC1101_GDO0, RADIOLIB_NC, BS_CC1101_GDO2, SpiBus::instance());
            radioSub = new CC1101(modSub);
        }

        int16_t st = radioSub->begin(kSubPresets[g.presetIdx]);
        if (st == RADIOLIB_ERR_NONE)
        {
            radioSub->setOutputPower(10);
            st = radioSub->setFrequency(kSubPresets[g.presetIdx]);
        }
        outCode = st;
        SpiBus::deselectAll();
        SpiBus::unlock();
        restoreNrfCeIfActive();
        return st == RADIOLIB_ERR_NONE;
    }

    void subPortadora()
    {
        if (!radioSub)
            return;
        if (!SpiBus::lock(200))
            return;
        SpiBus::deselectAll();
        int16_t st = radioSub->transmitDirect();
        SpiBus::deselectAll();
        SpiBus::unlock();
        restoreNrfCeIfActive();
        if (st != RADIOLIB_ERR_NONE)
        {
            Logger::error("RF", "Portadora CC1101 falhou, code=" + String(st));
            g.subAtivo = false;
            DisplayUI::drawToast(("Erro TX CC1101: " + String(st)).c_str(), true, 1000);
            restoreNrfCeIfActive();
        }
    }

    void subIrPara(uint8_t idx)
    {
        g.presetIdx = idx % kSubCount;
        float freq = kSubPresets[g.presetIdx];
        setCc1101BandSwitch(freq);
        if (!radioSub)
            return;
        if (!SpiBus::lock(200))
            return;
        SpiBus::deselectAll();
        radioSub->standby();
        radioSub->setFrequency(freq);
        SpiBus::deselectAll();
        SpiBus::unlock();
        restoreNrfCeIfActive();
        if (g.subAtivo)
            subPortadora();
    }

    void subLigar()
    {
        int16_t errCode = 0;
        if (!subInit(errCode))
        {
            g.subAtivo = false;
            Logger::error("RF", "Init CC1101 falhou, code=" + String(errCode));
            DisplayUI::drawToast(("Erro CC1101 code: " + String(errCode)).c_str(), true, 1000);
            restoreNrfCeIfActive();
            return;
        }
        g.subAtivo = true;
        subPortadora();
        if (g.subAtivo)
        {
            Logger::info("RF", "Sub-GHz ON " + String(kSubPresets[g.presetIdx], 2) + " MHz");
        }
    }

    void subDesligar()
    {
        if (radioSub && SpiBus::lock(200))
        {
            SpiBus::deselectAll();
            radioSub->standby();
            SpiBus::deselectAll();
            SpiBus::unlock();
        }
        g.subAtivo = false;
        restoreNrfCeIfActive();
    }

    // ---- 2.4 GHz ----

    bool g2Init(int16_t &outCode)
    {
        outCode = -999;
        if (BS_NRF24_CSN < 0 || BS_NRF24_CE < 0)
            return false;
        if (!SpiBus::lock(400))
        {
            Logger::error("RF", "Timeout mutex SPI (nRF24)");
            return false;
        }
        SpiBus::deselectAll();
        delay(15);

        if (!radio2g || !mod2g)
        {
            mod2g = new Module(BS_NRF24_CSN, RADIOLIB_NC, BS_NRF24_CE, RADIOLIB_NC, SpiBus::instance());
            radio2g = new nRF24(mod2g);
        }

        // Override obrigatorio RadioLib 7.8 para nRF24 no T-Embed Plus
        mod2g->spiConfig.widths[RADIOLIB_MODULE_SPI_WIDTH_STATUS] = Module::BITS_0;
        mod2g->spiConfig.statusPos = 0;

        int16_t st = radio2g->begin(2400 + kCanais2g[g.canal2g], 1000, 0, 5);
        if (st == RADIOLIB_ERR_NONE)
        {
            radio2g->setOutputPower(0);
        }
        outCode = st;
        SpiBus::deselectAll();
        SpiBus::unlock();
        return st == RADIOLIB_ERR_NONE;
    }

    void g2IrParaCanal()
    {
        if (!radio2g)
            return;
        if (!SpiBus::lock(200))
            return;
        SpiBus::deselectAll();
        radio2g->standby();
        radio2g->setFrequency(2400.0f + kCanais2g[g.canal2g]);
        int16_t st = radio2g->transmitDirect();
        SpiBus::deselectAll();
        SpiBus::unlock();
        if (st == RADIOLIB_ERR_NONE)
        {
            restoreNrfCeIfActive();
        }
        else
        {
            Logger::error("RF", "Portadora nRF24 falhou, code=" + String(st));
            g.doisGAtivo = false;
            DisplayUI::drawToast(("Erro TX nRF24: " + String(st)).c_str(), true, 1000);
        }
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
        if (NimBLEDevice::setPower(20) != ESP_OK)  // 20 dBm = maximo para ESP32-S3 BLE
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
            if (radio2g && SpiBus::lock(200))
            {
                SpiBus::deselectAll();
                radio2g->standby();
                if (BS_NRF24_CE >= 0)
                    digitalWrite(BS_NRF24_CE, LOW);
                SpiBus::deselectAll();
                SpiBus::unlock();
            }
            if (!bleIniciar())
            {
                g.doisGAtivo = false;
                Logger::error("RF", "Init NimBLE falhou");
                DisplayUI::drawToast("Erro BLE interno!", true, 1000);
                return;
            }
            g.doisGAtivo = true;
            Logger::info("RF", "2.4 GHz ON (BLE interno)");
            return;
        }

        int16_t errCode = 0;
        if (!g2Init(errCode))
        {
            g.doisGAtivo = false;
            Logger::error("RF", "Init nRF24 falhou, code=" + String(errCode));
            DisplayUI::drawToast(("Erro nRF24 code: " + String(errCode)).c_str(), true, 1000);
            return;
        }
        g.canal2g = 0;
        g.doisGAtivo = true;
        g2IrParaCanal();
        if (g.doisGAtivo)
        {
            Logger::info("RF", "2.4 GHz ON (nRF24)");
        }
    }

    void g2Desligar()
    {
        if (g.backend == BACKEND_INTERNO)
        {
            bleParar();
        }
        else if (radio2g && SpiBus::lock(200))
        {
            SpiBus::deselectAll();
            radio2g->standby();
            if (BS_NRF24_CE >= 0)
                digitalWrite(BS_NRF24_CE, LOW);
            SpiBus::deselectAll();
            SpiBus::unlock();
        }
        else if (BS_NRF24_CE >= 0)
        {
            digitalWrite(BS_NRF24_CE, LOW);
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
    bool dirty = true;
    const int kMenuCount = 9;

    while (true)
    {
        PowerPmu::feedWatchdog();

        bool prevSub = g.subAtivo;
        bool prev2g = g.doisGAtivo;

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

        if (g.subAtivo != prevSub || g.doisGAtivo != prev2g)
            dirty = true;

        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back)
            break;
        if (ev == InputEvent::ComboLauncher)
        {
            pararTudo();
            PowerPmu::returnToLauncher();
        }
        if (ev == InputEvent::Down && sel + 1 < kMenuCount)
        {
            sel++;
            dirty = true;
        }
        else if (ev == InputEvent::Up && sel > 0)
        {
            sel--;
            dirty = true;
        }
        else if (ev == InputEvent::Select)
        {
            switch (sel)
            {
            case 0:
            case 2:
                if (g.subAtivo)
                    subDesligar();
                else
                    subLigar();
                break;
            case 1:
            case 3:
                if (g.doisGAtivo)
                    g2Desligar();
                else
                    g2Ligar();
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
            {
                bool estavaAtivo = g.doisGAtivo;
                if (estavaAtivo)
                    g2Desligar();
                g.backend = (g.backend + 1) % 2;
                salvarConfig();
                if (estavaAtivo)
                    g2Ligar();
                break;
            }
            case 7:
                g.dwellMs = (g.dwellMs >= 500) ? 20 : g.dwellMs + 20;
                salvarConfig();
                break;
            case 8:
                pararTudo();
                break;
            }
            dirty = true;
        }

        if (dirty)
        {
            DisplayUI::drawListScreen("CARRIER RF", montarItens(), sel, "Back: Parar e sair");
            restoreNrfCeIfActive();
            dirty = false;
        }
        delay(5);
    }

    pararTudo();
    salvarConfig();
    Logger::info("RF", "Menu encerrado, radios em standby");
}
