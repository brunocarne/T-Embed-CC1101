#include "modules/chameleon/chameleon_ultra.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/storage_sd.h"
#include "ui/display_ui.h"
#include <NimBLEDevice.h>

namespace {
constexpr const char* kChameleonService = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr const char* kChameleonWrite   = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr const char* kChameleonNotify  = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";

constexpr uint16_t kCmdSetDeviceMode = 1020;
constexpr uint16_t kCmdEm410xScan    = 3000;
constexpr uint16_t kCmdEm410xWrite   = 3001;

NimBLEClient* gClient = nullptr;
NimBLERemoteCharacteristic* gWriteChar = nullptr;
NimBLERemoteCharacteristic* gNotifyChar = nullptr;

uint8_t gLastEm410x[5] = {0};
bool gHasLastEm410x = false;
uint8_t gRxBuf[128];
size_t gRxLen = 0;
volatile bool gRxDone = false;

uint8_t calcLrc(const uint8_t* data, size_t len) {
    uint8_t sum = 0;
    for (size_t i = 0; i < len; i++) sum += data[i];
    return static_cast<uint8_t>(0x100 - (sum & 0xFF));
}

void onChameleonNotify(NimBLERemoteCharacteristic* pChar, uint8_t* pData, size_t length, bool isNotify) {
    size_t copyLen = min(length, sizeof(gRxBuf) - gRxLen);
    memcpy(gRxBuf + gRxLen, pData, copyLen);
    gRxLen += copyLen;
    if (gRxLen >= 10) {
        uint16_t dataLen = ((uint16_t)gRxBuf[6] << 8) | gRxBuf[7];
        if (gRxLen >= (size_t)(9 + dataLen)) {
            gRxDone = true;
        }
    }
}

bool sendChameleonCmd(uint16_t cmd, const uint8_t* payload, uint16_t len, uint16_t& outStatus, uint8_t* outData, uint16_t& outLen) {
    if (!gClient || !gClient->isConnected() || !gWriteChar) return false;

    uint8_t frame[96];
    if (len + 9 > sizeof(frame)) return false;

    frame[0] = 0x11; // SOF
    frame[1] = calcLrc(frame, 1);
    frame[2] = (cmd >> 8) & 0xFF;
    frame[3] = cmd & 0xFF;
    frame[4] = 0x00;
    frame[5] = 0x00;
    frame[6] = (len >> 8) & 0xFF;
    frame[7] = len & 0xFF;
    if (len > 0 && payload) memcpy(frame + 8, payload, len);
    frame[8 + len] = calcLrc(frame + 2, 6 + len);

    gRxLen = 0;
    gRxDone = false;
    gWriteChar->writeValue(frame, 9 + len, false);

    uint32_t start = millis();
    while (!gRxDone && (millis() - start) < 2500) {
        PowerPmu::feedWatchdog();
        delay(15);
    }
    if (!gRxDone || gRxLen < 9 || gRxBuf[0] != 0x11) return false;

    outStatus = ((uint16_t)gRxBuf[4] << 8) | gRxBuf[5];
    outLen = ((uint16_t)gRxBuf[6] << 8) | gRxBuf[7];
    if (outData && outLen > 0) {
        memcpy(outData, gRxBuf + 8, min((size_t)outLen, (size_t)64));
    }
    return true;
}

void connectChameleon() {
    NimBLEDevice::init("BlackSh33p-CU");
    DisplayUI::drawToast("Buscando Chameleon Ultra...", false, 100);
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setActiveScan(true);
    const NimBLEScanResults& results = scan->getResults(4000, false);

    NimBLEAddress targetAddr;
    bool found = false;
    for (int i = 0; i < results.getCount(); i++) {
        const NimBLEAdvertisedDevice* dev = results.getDevice(i);
        String name = dev->haveName() ? String(dev->getName().c_str()) : "";
        if (name.indexOf("Chameleon") >= 0 || dev->isAdvertisingService(NimBLEUUID(kChameleonService))) {
            targetAddr = dev->getAddress();
            found = true;
            break;
        }
    }
    scan->clearResults();

    if (!found) {
        DisplayUI::drawToast("Chameleon nao encontrado", true, 1200);
        return;
    }

    if (gClient) {
        NimBLEDevice::deleteClient(gClient);
        gClient = nullptr;
    }
    gClient = NimBLEDevice::createClient();
    if (!gClient->connect(targetAddr)) {
        DisplayUI::drawToast("Falha na conexao BLE", true, 1200);
        return;
    }

    NimBLERemoteService* svc = gClient->getService(kChameleonService);
    if (svc) {
        gWriteChar = svc->getCharacteristic(kChameleonWrite);
        gNotifyChar = svc->getCharacteristic(kChameleonNotify);
        if (gNotifyChar && gNotifyChar->canNotify()) {
            gNotifyChar->subscribe(true, onChameleonNotify);
        }
    }
    DisplayUI::drawToast("Chameleon Ultra Conectado!", false, 900);
}

void scanEm410x() {
    if (!gClient || !gClient->isConnected()) {
        DisplayUI::drawToast("Conecte ao Chameleon primeiro", true, 1000);
        return;
    }
    uint8_t mode = 1; // Reader
    uint16_t status = 0, outLen = 0;
    uint8_t outData[64];
    sendChameleonCmd(kCmdSetDeviceMode, &mode, 1, status, outData, outLen);

    DisplayUI::drawToast("Lendo 125kHz EM410x...", false, 100);
    if (sendChameleonCmd(kCmdEm410xScan, nullptr, 0, status, outData, outLen) && outLen >= 5) {
        memcpy(gLastEm410x, outData, 5);
        gHasLastEm410x = true;

        char uidHex[16];
        snprintf(uidHex, sizeof(uidHex), "%02X%02X%02X%02X%02X",
                 gLastEm410x[0], gLastEm410x[1], gLastEm410x[2], gLastEm410x[3], gLastEm410x[4]);

        // Salva no SD em formato compatível Flipper/Bruce
        if (StorageSD::isMounted()) {
            String path = "/rfid/em410x_" + String(uidHex) + ".rfid";
            String txt = "Filetype: Flipper RFID key\nVersion: 1\nKey type: EM4100\nData: " + String(uidHex) + "\n";
            StorageSD::writeFileBytes(path.c_str(), (const uint8_t*)txt.c_str(), txt.length(), false);
        }

        DisplayUI::drawInfoBox("CARTAO 125KHZ LIDO", {
            "Tipo:   EM4100 / EM4102 (125 kHz)",
            "ID Hex: " + String(uidHex),
            "Salvo em /rfid/em410x_" + String(uidHex) + ".rfid",
            "Pronto para gravar em T5577!"
        });
        while (InputEncoder::poll() != InputEvent::Back) {
            PowerPmu::feedWatchdog();
            delay(15);
        }
    } else {
        DisplayUI::drawToast("Nenhuma tag 125kHz detectada", true, 1200);
    }
}

void writeT5577() {
    if (!gClient || !gClient->isConnected()) {
        DisplayUI::drawToast("Conecte ao Chameleon primeiro", true, 1000);
        return;
    }
    if (!gHasLastEm410x) {
        DisplayUI::drawToast("Leia uma tag EM410x primeiro", true, 1100);
        return;
    }

    // Payload CMD 3001: 5 bytes UID + 4 bytes new key (0x20206666) + 4 bytes old key (0x00000000)
    uint8_t payload[13] = {
        gLastEm410x[0], gLastEm410x[1], gLastEm410x[2], gLastEm410x[3], gLastEm410x[4],
        0x20, 0x20, 0x66, 0x66,
        0x00, 0x00, 0x00, 0x00
    };
    uint16_t status = 0, outLen = 0;
    uint8_t outData[64];
    DisplayUI::drawToast("Gravando T5577 125kHz...", false, 100);
    if (sendChameleonCmd(kCmdEm410xWrite, payload, sizeof(payload), status, outData, outLen) && status == 0x0068) {
        DisplayUI::drawToast("T5577 gravada com sucesso!", false, 1200);
    } else {
        DisplayUI::drawToast("Falha/Aproxime T5577 do Chameleon", true, 1200);
    }
}
} // namespace

void ChameleonUltra::runMenu() {
    const std::vector<String> items = {
        "Conectar Chameleon Ultra (BLE)",
        "Ler Cartao 125kHz (EM410x)",
        "Gravar Cartao T5577 (Ultimo ID)"
    };
    int sel = 0;
    DisplayUI::drawListScreen("CHAMELEON ULTRA V3", items, sel);

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && sel + 1 < (int)items.size()) {
            sel++;
            DisplayUI::drawListScreen("CHAMELEON ULTRA V3", items, sel);
        } else if (ev == InputEvent::Up && sel > 0) {
            sel--;
            DisplayUI::drawListScreen("CHAMELEON ULTRA V3", items, sel);
        } else if (ev == InputEvent::Select) {
            if (sel == 0) connectChameleon();
            else if (sel == 1) scanEm410x();
            else if (sel == 2) writeT5577();
            DisplayUI::drawListScreen("CHAMELEON ULTRA V3", items, sel);
        }
        delay(15);
    }
}
