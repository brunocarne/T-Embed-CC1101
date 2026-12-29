#include "modules/subghz/subghz_br.h"
#include "config/board_pins.h"
#include "config/theme.h"
#include "hal/spi_bus.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/storage_sd.h"
#include "hal/logger.h"
#include "ui/display_ui.h"
#include <RadioLib.h>
#include <vector>
#include <functional>

namespace {
CC1101* cc1101 = nullptr;
bool ccReady = false;

constexpr uint8_t kCcRegIocfg2   = 0x00;
constexpr uint8_t kCcRegIocfg0   = 0x02;
constexpr uint8_t kCcRegPktCtrl0 = 0x08;
constexpr uint8_t kCcRegMdmCfg2  = 0x12;
constexpr uint8_t kCcCmdSidle    = 0x36;
constexpr uint8_t kCcCmdSfrx     = 0x3A;
constexpr uint8_t kCcCmdSrx      = 0x34;
constexpr uint8_t kCcCmdStx      = 0x35;

std::vector<uint16_t> gLastCapture;
float gLastCaptureFreq = 433.92f;

// KeeLoq: ultimo frame de rolling code decodificado (fixed part em claro,
// hop code ainda cifrado - decrypt exige a chave do fabricante).
bool gLastKeeloqValid = false;
uint32_t gLastKeeloqEncrypted = 0;
uint32_t gLastKeeloqSerial = 0;
uint8_t gLastKeeloqButton = 0;
bool gLastKeeloqVlow = false;
bool gLastKeeloqRepeat = false;

volatile uint32_t lastEdgeUs = 0;
constexpr int kMaxPulses = 200;
volatile uint16_t pulseBuf[kMaxPulses];
volatile int pulseCount = 0;

void IRAM_ATTR onGdo2Edge() {
    uint32_t now = micros();
    uint32_t dur = now - lastEdgeUs;
    lastEdgeUs = now;
    if (dur < 100 || dur > 25000) return;
    if (pulseCount < kMaxPulses) {
        pulseBuf[pulseCount++] = static_cast<uint16_t>(dur);
    }
}

void setCc1101BandSwitch(float freqMhz) {
    pinMode(BS_PIN_CC1101_SW1, OUTPUT);
    pinMode(BS_PIN_CC1101_SW0, OUTPUT);
    if (freqMhz < 350.0f) {
        // 315 MHz
        digitalWrite(BS_PIN_CC1101_SW1, HIGH);
        digitalWrite(BS_PIN_CC1101_SW0, LOW);
    } else if (freqMhz < 600.0f) {
        // 433.92 MHz
        digitalWrite(BS_PIN_CC1101_SW1, HIGH);
        digitalWrite(BS_PIN_CC1101_SW0, HIGH);
    } else {
        // 868 / 915 MHz
        digitalWrite(BS_PIN_CC1101_SW1, LOW);
        digitalWrite(BS_PIN_CC1101_SW0, HIGH);
    }
}

bool initCC1101(float freqMhz) {
    detachInterrupt(digitalPinToInterrupt(BS_PIN_CC1101_GDO0));
    detachInterrupt(digitalPinToInterrupt(BS_PIN_CC1101_GDO2));
    setCc1101BandSwitch(freqMhz);

    if (!SpiBus::lock(400)) {
        Logger::error("CC1101", "Timeout mutex SPI");
        return false;
    }
    SpiBus::deselectAll();
    delay(15);

    if (!cc1101) {
        cc1101 = new CC1101(new Module(BS_PIN_CC1101_CS, BS_PIN_CC1101_GDO0, RADIOLIB_NC, BS_PIN_CC1101_GDO2, SpiBus::instance()));
    }

    int state = cc1101->begin(freqMhz);
    if (state != RADIOLIB_ERR_NONE) {
        SpiBus::deselectAll();
        SpiBus::unlock();
        ccReady = false;
        Logger::error("CC1101", "begin(" + String(freqMhz, 2) + ") falhou, code=" + String(state));
        DisplayUI::drawToast(("Erro CC1101 code: " + String(state)).c_str(), true, 1300);
        return false;
    }

    cc1101->setFrequency(freqMhz);
    cc1101->setOOK(true);
    cc1101->setBitRate(50.0f);
    cc1101->setRxBandwidth(270.0f);

    // Modo OOK Async Serial identico ao factory page_cc1101.h
    cc1101->SPIsetRegValue(kCcRegMdmCfg2, 0x00, 2, 0);
    cc1101->SPIsetRegValue(kCcRegIocfg0, 0x0D);
    cc1101->SPIsetRegValue(kCcRegIocfg2, 0x0D);
    cc1101->SPIsetRegValue(kCcRegPktCtrl0, 0x32);
    cc1101->SPIsendCommand(kCcCmdSidle);
    cc1101->SPIsendCommand(kCcCmdSfrx);
    cc1101->SPIsendCommand(kCcCmdSrx);

    SpiBus::deselectAll();
    SpiBus::unlock();

    ccReady = true;
    Logger::info("CC1101", "CC1101 pronto em " + String(freqMhz, 2) + " MHz (OOK Async)");
    return true;
}

void stopCC1101() {
    detachInterrupt(digitalPinToInterrupt(BS_PIN_CC1101_GDO2));
    if (cc1101 && SpiBus::lock(250)) {
        SpiBus::deselectAll();
        cc1101->SPIsendCommand(kCcCmdSidle);
        cc1101->SPIsendCommand(kCcCmdSfrx);
        cc1101->standby();
        SpiBus::deselectAll();
        SpiBus::unlock();
    }
}

void runRssiAnalyzer(float freqMhz) {
    if (!initCC1101(freqMhz)) return;

    int16_t history[60];
    for (int i = 0; i < 60; i++) history[i] = -105;
    int head = 0;

    DisplayUI::clear();
    DisplayUI::drawHeader("SUB-GHZ RSSI");
    DisplayUI::drawFooter("Girar: 433 / 315 / 868", "Back: Sair");

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Up || ev == InputEvent::Down) {
            if (freqMhz < 350.0f) freqMhz = 433.92f;
            else if (freqMhz < 600.0f) freqMhz = 868.0f;
            else freqMhz = 315.0f;
            initCC1101(freqMhz);
            DisplayUI::drawHeader("SUB-GHZ RSSI");
            DisplayUI::drawFooter("Girar: 433 / 315 / 868", "Back: Sair");
        }

        float rssi = -110.0f;
        if (SpiBus::lock(120)) {
            SpiBus::deselectAll();
            rssi = cc1101->getRSSI();
            SpiBus::deselectAll();
            SpiBus::unlock();
        }
        history[head] = static_cast<int16_t>(rssi);
        head = (head + 1) % 60;

        if (SpiBus::lock(200)) {
            auto& tft = DisplayUI::tft();
            tft.fillRect(10, bs_theme::kContentY + 2, 300, 112, bs_theme::kBgBlack);
            tft.setTextSize(1);
            tft.setTextColor(bs_theme::kTextPrimary, bs_theme::kBgBlack);
            tft.setCursor(14, bs_theme::kContentY + 4);
            tft.printf("Freq: %.2f MHz   RSSI: %.1f dBm", freqMhz, rssi);

            for (int i = 0; i < 60; i++) {
                int idx = (head + i) % 60;
                int h = map(constrain((int)history[idx], -110, -25), -110, -25, 2, 85);
                uint16_t col = (history[idx] > -65) ? bs_theme::kRedBright : bs_theme::kTextMuted;
                tft.fillRect(14 + i * 5, bs_theme::kContentY + 110 - h, 3, h, col);
            }
            SpiBus::deselectAll();
            SpiBus::unlock();
        }
        delay(45);
    }
    stopCC1101();
}

// Extrai os campos do frame KeeLoq (66 bits, MSB primeiro): 32-bit hop code
// cifrado + 28-bit serial + 4-bit botao + 1 vlow + 1 repeat. O hop code so
// vira contador/discriminador/funcao em claro com a chave do fabricante
// (ver tryDecryptLastKeeloq) - sem ela o campo fica como esta, cifrado.
bool extractKeeloqFields(int start, int pulseTotal) {
    constexpr int kFrameBits = 66;
    if (pulseTotal - start < kFrameBits * 2) return false;

    uint64_t acc = 0;
    for (int b = 0; b < 64; b++) {
        uint16_t a = pulseBuf[start + b * 2];
        uint16_t c = pulseBuf[start + b * 2 + 1];
        acc = (acc << 1) | ((a > c) ? 1ULL : 0ULL);
    }
    uint8_t tail[2];
    for (int b = 0; b < 2; b++) {
        uint16_t a = pulseBuf[start + (64 + b) * 2];
        uint16_t c = pulseBuf[start + (64 + b) * 2 + 1];
        tail[b] = (a > c) ? 1 : 0;
    }

    gLastKeeloqEncrypted = (uint32_t)(acc >> 32);
    uint32_t rest32 = (uint32_t)(acc & 0xFFFFFFFFUL);
    gLastKeeloqSerial = rest32 >> 4;
    gLastKeeloqButton = rest32 & 0x0F;
    gLastKeeloqVlow   = tail[0] != 0;
    gLastKeeloqRepeat = tail[1] != 0;
    gLastKeeloqValid  = true;
    return true;
}

constexpr uint32_t kKeeloqNlf = 0x3A5C742EUL;

inline uint32_t keeloqBit(uint32_t x, uint8_t n) { return (x >> n) & 1U; }
inline uint32_t keeloqG5(uint32_t x, uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint8_t e) {
    return keeloqBit(x, a) | (keeloqBit(x, b) << 1) | (keeloqBit(x, c) << 2) |
           (keeloqBit(x, d) << 3) | (keeloqBit(x, e) << 4);
}

// Decrypt KeeLoq padrao (528 rounds, NLF 0x3A5C742E). Algoritmo publico
// (Microchip AN642); a seguranca real esta na chave de 64 bits do
// fabricante, nunca no algoritmo.
uint32_t keeloqDecrypt(uint32_t cipher, uint64_t key) {
    uint32_t x = cipher;
    for (int r = 0; r < 528; r++) {
        uint32_t nlfOut = keeloqBit(kKeeloqNlf, (uint8_t)keeloqG5(x, 31, 26, 20, 9, 1));
        uint32_t keyBit = (uint32_t)((key >> ((15 - r) & 63)) & 1ULL);
        uint32_t newBit = keeloqBit(x, 0) ^ keeloqBit(x, 16) ^ keyBit ^ nlfOut;
        x = (x >> 1) | (newBit << 31);
    }
    return x;
}

// Le a chave do fabricante (16 hex chars = 64 bits) de /blacksh33p/keeloq_key.txt.
// O firmware NUNCA embute chaves: quem sabe a chave do seu proprio receptor
// (pesquisa de seguranca, dump de EEPROM, documentacao do fabricante) grava
// o arquivo manualmente no SD.
bool loadKeeloqKeyFromSd(uint64_t& outKey) {
    String content;
    if (!StorageSD::readTextFile("/blacksh33p/keeloq_key.txt", content, 64)) return false;
    content.trim();
    if (content.length() < 16) return false;
    uint64_t key = 0;
    for (int i = 0; i < 16; i++) {
        char ch = content[i];
        uint8_t nib;
        if (ch >= '0' && ch <= '9') nib = ch - '0';
        else if (ch >= 'a' && ch <= 'f') nib = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') nib = ch - 'A' + 10;
        else return false;
        key = (key << 4) | nib;
    }
    outKey = key;
    return true;
}

void decodePulses(int count, String& protoOut, String& codeOut, String& secOut) {
    protoOut = "RAW OOK";
    codeOut = String(count) + " pulsos";
    secOut = "Sinal Sub-GHz detectado";

    int start = -1;
    for (int i = 0; i < count - 20; i++) {
        if (pulseBuf[i] > 4000 && pulseBuf[i] < 18000) {
            start = i + 1;
            break;
        }
    }
    if (start < 0) return;

    int rem = count - start;
    if (rem >= 56) {
        uint32_t bits = 0;
        for (int b = 0; b < 28; b++) {
            uint16_t a = pulseBuf[start + b * 2];
            uint16_t c = pulseBuf[start + b * 2 + 1];
            bits = (bits << 1) | ((a > c) ? 1U : 0U);
        }
        if ((bits & 0x0F) == 0x05) {
            protoOut = "HT6P20B (BR Portao)";
            char buf[20];
            snprintf(buf, sizeof(buf), "0x%07lX", (unsigned long)(bits & 0xFFFFFFF));
            codeOut = String(buf);
            secOut = "[!] CODIGO FIXO (Vulneravel)";
            return;
        }
    }
    if (rem >= 48) {
        uint32_t bits = 0;
        for (int b = 0; b < 24; b++) {
            uint16_t a = pulseBuf[start + b * 2];
            uint16_t c = pulseBuf[start + b * 2 + 1];
            bits = (bits << 1) | ((a > c) ? 1U : 0U);
        }
        protoOut = "EV1527 / PT2262";
        char buf[20];
        snprintf(buf, sizeof(buf), "0x%06lX", (unsigned long)(bits & 0xFFFFFF));
        codeOut = String(buf);
        secOut = "[!] CODIGO FIXO (Clonavel)";
        return;
    }
    if (rem >= 132 && extractKeeloqFields(start, count)) {
        protoOut = "KeeLoq / Rolling";
        char buf[16];
        snprintf(buf, sizeof(buf), "0x%08lX", (unsigned long)gLastKeeloqEncrypted);
        codeOut = String(buf);
        secOut = "[OK] ROLLING (ver Detalhes KeeLoq)";
        return;
    }
    if (rem >= 128) {
        gLastKeeloqValid = false;
        protoOut = "KeeLoq / Rolling";
        codeOut = "66 bits (fraco p/ extrair campos)";
        secOut = "[OK] ROLLING CODE";
    }
}

void runDecoderBR() {
    if (!initCC1101(433.92f)) return;

    pinMode(BS_PIN_CC1101_GDO2, INPUT);
    pulseCount = 0;
    lastEdgeUs = micros();
    attachInterrupt(digitalPinToInterrupt(BS_PIN_CC1101_GDO2), onGdo2Edge, CHANGE);

    DisplayUI::drawInfoBox("DECODER BR 433.92", {
        "CC1101 Ativo em 433.92 MHz (OOK)",
        "Suporte: HT6P20B (PPA/Garen/Rossi)",
        "         EV1527 / PT2262 / KeeLoq",
        "",
        "Aperte o controle proximo a antena."
    }, "OK: Limpar | Back: Sair");

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Select) {
            pulseCount = 0;
            DisplayUI::drawInfoBox("DECODER BR 433.92", { "Buffer limpo. Aguardando..." }, "OK: Limpar | Back: Sair");
        }

        if (pulseCount >= 48) {
            float curRssi = -110.0f;
            if (SpiBus::lock(100)) {
                SpiBus::deselectAll();
                curRssi = cc1101->getRSSI();
                SpiBus::deselectAll();
                SpiBus::unlock();
            }
            if (curRssi < -78.0f) {
                // Ignora ruido termico de fundo quando nao ha portadora real
                pulseCount = 0;
                delay(20);
                continue;
            }

            delay(35);
            detachInterrupt(digitalPinToInterrupt(BS_PIN_CC1101_GDO2));
            String proto, code, sec;
            decodePulses(pulseCount, proto, code, sec);
            if (proto != "RAW OOK" || curRssi > -62.0f) {
                gLastCapture.assign((const uint16_t*)pulseBuf, (const uint16_t*)pulseBuf + pulseCount);
                gLastCaptureFreq = 433.92f;
                Logger::info("SUBGHZ", "Capturado " + proto + " code=" + code +
                                       " rssi=" + String(curRssi, 1) + "dBm pulsos=" + String(pulseCount));
                DisplayUI::drawInfoBox("SINAL CAPTURADO", {
                    "Protocolo: " + proto,
                    "Codigo:    " + code,
                    "Auditoria: " + sec,
                    "RSSI:      " + String(curRssi, 1) + " dBm (" + String(pulseCount) + "p)"
                }, "OK: Limpar | Back: Sair");
            }
            pulseCount = 0;
            attachInterrupt(digitalPinToInterrupt(BS_PIN_CC1101_GDO2), onGdo2Edge, CHANGE);
        }
        delay(20);
    }
    stopCC1101();
}

void viewAndEmulateSubFile(const String& path); // definida apos transmitRawPulses

void browseSubFiles() {
    while (true) {
        String selectedPath;
        if (!StorageSD::browseInteractive("/subghz", ".sub", selectedPath)) {
            break;
        }
        viewAndEmulateSubFile(selectedPath);
    }
}

// Transmite um trem de pulsos cru (alternando nivel a cada duracao, comecando em HIGH)
// usando CC1101 em modo async serial OOK com GDO0 como entrada de dados de TX
// (IOCFG0=0x2E, Tabela 25 do datasheet). Restaura RX (IOCFG0=0x0D) ao final.
void transmitRawPulses(const std::vector<uint16_t>& durationsUs, float freqMhz, int repeats) {
    if (durationsUs.empty()) return;
    if (!initCC1101(freqMhz)) return;

    if (!SpiBus::lock(300)) return;
    SpiBus::deselectAll();
    cc1101->SPIsendCommand(kCcCmdSidle);
    cc1101->SPIsetRegValue(kCcRegIocfg0, 0x2E); // GDO0 = entrada de dados TX (async)
    pinMode(BS_PIN_CC1101_GDO0, OUTPUT);
    digitalWrite(BS_PIN_CC1101_GDO0, LOW);
    cc1101->SPIsendCommand(kCcCmdStx);
    SpiBus::deselectAll();
    SpiBus::unlock();

    for (int r = 0; r < repeats; r++) {
        PowerPmu::feedWatchdog();
        bool level = true;
        for (uint16_t d : durationsUs) {
            digitalWrite(BS_PIN_CC1101_GDO0, level ? HIGH : LOW);
            delayMicroseconds(d);
            level = !level;
        }
        digitalWrite(BS_PIN_CC1101_GDO0, LOW);
        delay(25);
    }

    if (SpiBus::lock(300)) {
        SpiBus::deselectAll();
        cc1101->SPIsendCommand(kCcCmdSidle);
        cc1101->SPIsetRegValue(kCcRegIocfg0, 0x0D); // volta para RX
        cc1101->SPIsendCommand(kCcCmdSfrx);
        cc1101->SPIsendCommand(kCcCmdSrx);
        SpiBus::deselectAll();
        SpiBus::unlock();
    }
}

// Le um .sub (formato Flipper/RCSwitch "Custom SubGhz") e extrai Frequency: e
// RAW_Data: para emulacao rapida sem precisar capturar o sinal antes.
bool parseSubRawFile(const String& path, std::vector<uint16_t>& pulsesOut, float& freqMhzOut) {
    String content;
    if (!StorageSD::readTextFile(path.c_str(), content, 16384)) return false;

    freqMhzOut = 433.92f;
    pulsesOut.clear();

    int pos = 0;
    while (pos < (int)content.length()) {
        int nl = content.indexOf('\n', pos);
        if (nl < 0) nl = content.length();
        String line = content.substring(pos, nl);
        line.trim();

        if (line.startsWith("Frequency:")) {
            long hz = line.substring(10).toInt();
            if (hz > 0) freqMhzOut = hz / 1000000.0f;
        } else if (line.startsWith("RAW_Data:")) {
            String data = line.substring(9);
            data.trim();
            int p = 0;
            while (p < (int)data.length()) {
                int sp = data.indexOf(' ', p);
                if (sp < 0) sp = data.length();
                String tok = data.substring(p, sp);
                tok.trim();
                if (tok.length() > 0) {
                    long v = tok.toInt();
                    if (v != 0) pulsesOut.push_back((uint16_t)abs(v));
                }
                p = sp + 1;
            }
        }
        pos = nl + 1;
    }
    return !pulsesOut.empty();
}

void viewAndEmulateSubFile(const String& path) {
    std::vector<uint16_t> pulses;
    float freqMhz = 433.92f;
    bool isRaw = parseSubRawFile(path, pulses, freqMhz);

    if (!isRaw) {
        // Nao e RAW_Data (ou arquivo generico) - cai no visualizador de texto normal.
        StorageSD::viewTextFileScreen(path);
        return;
    }

    int slash = path.lastIndexOf('/');
    String title = (slash >= 0) ? path.substring(slash + 1) : path;

    auto renderScreen = [&]() {
        DisplayUI::drawInfoBox(title.c_str(), {
            "Arquivo .sub RAW/RCSwitch detectado",
            "Pulsos: " + String((int)pulses.size()),
            "Frequencia: " + String(freqMhz, 2) + " MHz",
            "",
            "OK: Emular agora (transmite via CC1101)"
        }, "OK: Emular | Back: Voltar");
    };
    renderScreen();

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Select) {
            DisplayUI::drawToast("Emulando sinal do arquivo...", false, 100);
            transmitRawPulses(pulses, freqMhz, 6);
            stopCC1101();
            gLastCapture = pulses;
            gLastCaptureFreq = freqMhz;
            DisplayUI::drawToast("Emulacao concluida (6x)", false, 900);
            renderScreen();
        }
        delay(15);
    }
}

void showKeeloqDetails() {
    if (!gLastKeeloqValid) {
        DisplayUI::drawToast("Nenhum frame KeeLoq decodificado ainda", true, 1300);
        return;
    }

    char hexEnc[16], hexSer[16];
    snprintf(hexEnc, sizeof(hexEnc), "0x%08lX", (unsigned long)gLastKeeloqEncrypted);
    snprintf(hexSer, sizeof(hexSer), "0x%07lX", (unsigned long)gLastKeeloqSerial);

    uint64_t key = 0;
    bool haveKey = loadKeeloqKeyFromSd(key);

    std::vector<String> lines = {
        "Serial (28b): " + String(hexSer),
        "Botao (4b):   " + String(gLastKeeloqButton, HEX),
        "VLOW/Repeat:  " + String(gLastKeeloqVlow ? "1" : "0") + "/" + String(gLastKeeloqRepeat ? "1" : "0"),
        "Hop cifrado:  " + String(hexEnc)
    };

    if (haveKey) {
        uint32_t plain = keeloqDecrypt(gLastKeeloqEncrypted, key);
        uint16_t counter = plain & 0xFFFF;
        uint16_t discr = (plain >> 16) & 0x3FF;
        uint8_t func = (plain >> 26) & 0x0F;
        char hexPlain[16];
        snprintf(hexPlain, sizeof(hexPlain), "0x%08lX", (unsigned long)plain);
        lines.push_back("Hop decifrado: " + String(hexPlain));
        lines.push_back("Contador: " + String(counter) + " Discrim: " + String(discr) + " Func: " + String(func));
        Logger::info("KEELOQ", "Decrypt OK counter=" + String(counter) + " discr=" + String(discr));
    } else {
        lines.push_back("Chave nao encontrada em");
        lines.push_back("/blacksh33p/keeloq_key.txt (16 hex)");
        lines.push_back("Sem ela: so decode, sem decrypt.");
    }

    DisplayUI::drawInfoBox("DETALHES KEELOQ", lines, "Back: Voltar");
    while (InputEncoder::poll() != InputEvent::Back) {
        PowerPmu::feedWatchdog();
        delay(15);
    }
}

void runReplayLastCapture() {
    if (gLastCapture.empty()) {
        DisplayUI::drawToast("Nenhuma captura em memoria ainda", true, 1200);
        return;
    }
    DisplayUI::drawToast("Retransmitindo ultima captura...", false, 100);
    transmitRawPulses(gLastCapture, gLastCaptureFreq, 8);
    stopCC1101();
    DisplayUI::drawToast(("Replay OK (" + String((int)gLastCapture.size()) + " pulsos x8)").c_str(), false, 1000);
}

void runSaveLastCapture() {
    if (gLastCapture.empty()) {
        DisplayUI::drawToast("Nenhuma captura em memoria ainda", true, 1200);
        return;
    }
    String path = "/subghz/capture_" + String(millis()) + ".sub";
    String body = "Filetype: Flipper SubGhz RAW File\nVersion: 1\n";
    body += "Frequency: " + String((uint32_t)(gLastCaptureFreq * 1000000.0f)) + "\n";
    body += "Preset: FuriHalSubGhzPresetOok650Async\nProtocol: RAW\nRAW_Data: ";
    bool high = true;
    for (uint16_t d : gLastCapture) {
        body += String(high ? (int32_t)d : -(int32_t)d) + " ";
        high = !high;
    }
    body += "\n";
    bool ok = StorageSD::writeFileBytes(path.c_str(), (const uint8_t*)body.c_str(), body.length(), false);
    DisplayUI::drawToast(ok ? ("Salvo: " + path).c_str() : "Falha ao salvar .sub", !ok, 1200);
}

// Sequencia de De Bruijn B(2,k): cobre todas as 2^k janelas binarias de k bits
// em 2^k + k - 1 bits. Usada para "brute force" de controles de codigo fixo
// (HT6P20B / EV1527 de poucos bits, tipico em portoes BR mais antigos) sem
// precisar ter capturado o codigo valido antes.
void buildDeBruijn(int k, std::vector<uint8_t>& outBits) {
    // BUG CORRIGIDO: array e profundidade de recursao devem ser k+1, nao k*2.
    // Com k*2 (ex.: k=12 -> n=24) o algoritmo gerava B(2,24) = 2^24 (~16.7M)
    // bits em vez de B(2,12) = 2^12 (4096), estourando RAM/stack e reiniciando
    // o firmware por watchdog/alocacao.
    std::vector<uint8_t> a(k + 1, 0);
    std::vector<uint8_t> seq;
    std::function<void(int, int)> db = [&](int t, int p) {
        if (t > k) {
            if (k % p == 0) {
                for (int j = 1; j <= p; j++) seq.push_back(a[j]);
            }
            return;
        }
        a[t] = a[t - p];
        db(t + 1, p);
        for (int j = a[t - p] + 1; j < 2; j++) {
            a[t] = j;
            db(t + 1, t);
        }
    };
    db(1, 1);
    // Replica os primeiros k-1 bits no final (wraparound) para garantir que
    // toda janela de k bits apareca mesmo em transmissao linear (nao circular).
    size_t baseLen = seq.size();
    for (size_t i = 0; i < (size_t)(k - 1) && i < baseLen; i++) seq.push_back(seq[i]);
    outBits = seq;
}

void runBruteForceFixedCode() {
    constexpr int kBits = 12; // cobre a maioria dos controles fixos BR (8-12 dip switches)
    std::vector<uint8_t> bits;
    buildDeBruijn(kBits, bits);

    DisplayUI::drawInfoBox("BRUTE FORCE CODIGO FIXO", {
        "Sequencia De Bruijn 12-bit (" + String((int)bits.size()) + " simbolos)",
        "Cobre 4096 codigos possiveis em ~3 passagens",
        "Protocolo: EV1527/HT6P20B (OOK 433.92 MHz)",
        "Iniciando transmissao..."
    }, "Aguarde / Back cancela apos passagem");

    // Codifica cada bit como simbolo OOK de 2 pulsos (padrao EV1527 ~350us base)
    std::vector<uint16_t> pulses;
    pulses.reserve(bits.size() * 2);
    for (uint8_t b : bits) {
        if (b) { pulses.push_back(1050); pulses.push_back(350); }
        else   { pulses.push_back(350);  pulses.push_back(1050); }
    }

    if (!initCC1101(433.92f)) return;
    for (int pass = 0; pass < 3; pass++) {
        PowerPmu::feedWatchdog();
        if (InputEncoder::poll() == InputEvent::Back) break;
        transmitRawPulses(pulses, 433.92f, 1);
        Logger::info("SUBGHZ", "Brute force De Bruijn 12-bit passagem " + String(pass + 1) + "/3");
    }
    stopCC1101();
    DisplayUI::drawToast("Brute force concluido (3 passagens)", false, 1200);
}
} // namespace

void SubGhzBR::runMenu() {
    const std::vector<String> items = {
        "Decoder BR (HT6P20B / EV1527)",
        "Analisador RSSI (433 / 315 / 868)",
        "Retransmitir Ultima Captura (Raw TX)",
        "Salvar Ultima Captura (.sub)",
        "Brute Force Codigo Fixo 12-bit",
        "Detalhes KeeLoq (Decode/Decrypt)",
        "Arquivos .SUB (Pastas do SD)"
    };
    int sel = 0;
    DisplayUI::drawListScreen("SUB-GHZ BR", items, sel);

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && sel + 1 < (int)items.size()) {
            sel++;
            DisplayUI::drawListScreen("SUB-GHZ BR", items, sel);
        } else if (ev == InputEvent::Up && sel > 0) {
            sel--;
            DisplayUI::drawListScreen("SUB-GHZ BR", items, sel);
        } else if (ev == InputEvent::Select) {
            if (sel == 0) runDecoderBR();
            else if (sel == 1) runRssiAnalyzer(433.92f);
            else if (sel == 2) runReplayLastCapture();
            else if (sel == 3) runSaveLastCapture();
            else if (sel == 4) runBruteForceFixedCode();
            else if (sel == 5) showKeeloqDetails();
            else if (sel == 6) browseSubFiles();
            DisplayUI::drawListScreen("SUB-GHZ BR", items, sel);
        }
        delay(15);
    }
}
