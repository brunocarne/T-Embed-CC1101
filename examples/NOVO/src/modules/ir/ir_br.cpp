#include "modules/ir/ir_br.h"
#include "config/board_pins.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/storage_sd.h"
#include "hal/logger.h"
#include "ui/display_ui.h"
#include <IRremoteESP8266.h>
#include <IRrecv.h>
#include <IRsend.h>
#include <IRutils.h>

namespace {
// Instancias estaticas (igual page_ir.h) para evitar crash no destrutor ~IRrecv ao sair
constexpr uint16_t kIrCaptureBufSize = 1024;
constexpr uint8_t kIrTimeoutMs = 50;

IRsend gIrSend(BS_PIN_IR_TX);
IRrecv gIrRecv(BS_PIN_IR_RX, kIrCaptureBufSize, kIrTimeoutMs, true);
decode_results gIrResults;
bool gIrSendInitialized = false;

struct IrPreset {
    const char* name;
    decode_type_t proto;
    uint64_t code;
    uint16_t bits;
};

constexpr IrPreset kPresetsBR[] = {
    { "Samsung TV Power",  SAMSUNG,   0xE0E040BFULL, 32 },
    { "LG TV Power",       NEC,       0x20DF10EFULL, 32 },
    { "TCL/Philco Power",  NEC,       0x40BE629DULL, 32 },
    { "Sony TV Power",     SONY,      0xA90ULL,      12 },
    { "Midea/Springer AC", COOLIX,    0xB2BF40ULL,   24 },
};

void runIrReceiver() {
    gIrRecv.enableIRIn();
    Logger::info("IR", "Receptor IR iniciado no GPIO 1");

    DisplayUI::drawInfoBox("RECEPTOR IR BR", {
        "Aponte um controle remoto (GPIO 1)...",
        "Aguardando pulso infravermelho."
    }, "Back: Voltar");

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();

        if (gIrRecv.decode(&gIrResults)) {
            char hexBuf[24];
            snprintf(hexBuf, sizeof(hexBuf), "0x%llX", (unsigned long long)gIrResults.value);
            String proto = typeToString(gIrResults.decode_type);
            Logger::info("IR", "RX " + proto + " code=" + String(hexBuf) + " bits=" + String(gIrResults.bits));
            DisplayUI::drawInfoBox("SINAL IR DECODIFICADO", {
                "Protocolo: " + proto,
                "Codigo:    " + String(hexBuf),
                "Bits:      " + String(gIrResults.bits),
                "Registrado no log do SD."
            }, "Back: Voltar");
            gIrRecv.resume();
        }
        delay(20);
    }

    gIrRecv.disableIRIn();
    Logger::info("IR", "Receptor IR parado com seguranca");
}

void runIrPresets() {
    if (!gIrSendInitialized) {
        gIrSend.begin();
        gIrSendInitialized = true;
    }

    std::vector<String> names;
    for (auto& p : kPresetsBR) names.push_back(p.name);
    int sel = 0;
    DisplayUI::drawListScreen("PRESETS IR BRASIL", names, sel);

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && sel + 1 < (int)names.size()) {
            sel++;
            DisplayUI::drawListScreen("PRESETS IR BRASIL", names, sel);
        } else if (ev == InputEvent::Up && sel > 0) {
            sel--;
            DisplayUI::drawListScreen("PRESETS IR BRASIL", names, sel);
        } else if (ev == InputEvent::Select) {
            const auto& p = kPresetsBR[sel];
            gIrSend.send(p.proto, p.code, p.bits);
            Logger::info("IR", String("TX Preset: ") + p.name);
            DisplayUI::drawToast(("Enviado: " + String(p.name)).c_str(), false, 550);
            DisplayUI::drawListScreen("PRESETS IR BRASIL", names, sel);
        }
        delay(15);
    }
}

void browseIrFiles() {
    while (true) {
        String selectedPath;
        if (!StorageSD::browseInteractive("/infrared", ".ir", selectedPath)) {
            break;
        }
        StorageSD::viewTextFileScreen(selectedPath);
    }
}
} // namespace

void IrBR::runMenu() {
    const std::vector<String> items = {
        "Capturar / Decodificar IR",
        "Presets Rapidos (TV/AC Brasil)",
        "Arquivos .IR (Pastas do SD)"
    };
    int sel = 0;
    DisplayUI::drawListScreen("INFRARED BR", items, sel);

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && sel + 1 < (int)items.size()) {
            sel++;
            DisplayUI::drawListScreen("INFRARED BR", items, sel);
        } else if (ev == InputEvent::Up && sel > 0) {
            sel--;
            DisplayUI::drawListScreen("INFRARED BR", items, sel);
        } else if (ev == InputEvent::Select) {
            if (sel == 0) runIrReceiver();
            else if (sel == 1) runIrPresets();
            else if (sel == 2) browseIrFiles();
            DisplayUI::drawListScreen("INFRARED BR", items, sel);
        }
        delay(15);
    }
}
