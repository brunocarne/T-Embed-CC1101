#include "modules/ble/ble_iphone.h"
#include "config/board_pins.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/storage_sd.h"
#include "ui/display_ui.h"
#include <NimBLEDevice.h>

namespace {
constexpr const char* kNusServiceUuid = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr const char* kNusRxUuid      = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr const char* kNusTxUuid      = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";

NimBLECharacteristic* gTxChar = nullptr;
bool gClientConnected = false;
String gPendingCmd;
bool gHasCmd = false;
String gPutTargetPath;
size_t gPutRemaining = 0;
String gLastEvent = "Aguardando iPhone...";

void sendBleLine(const String& line) {
    if (!gTxChar || !gClientConnected) return;
    String msg = line + "\n";
    size_t off = 0;
    while (off < msg.length()) {
        size_t chunk = min((size_t)20, msg.length() - off);
        gTxChar->setValue((const uint8_t*)(msg.c_str() + off), chunk);
        gTxChar->notify();
        off += chunk;
        delay(8);
    }
}

class ServerCallbacks : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo) override {
        gClientConnected = true;
        gLastEvent = "iPhone/Cliente conectado!";
    }
    void onDisconnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo, int reason) override {
        gClientConnected = false;
        gPutRemaining = 0;
        gLastEvent = "Desconectado. Anunciando...";
        NimBLEDevice::startAdvertising();
    }
};

class RxCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
        std::string val = pCharacteristic->getValue();
        if (val.empty()) return;

        if (gPutRemaining > 0) {
            size_t toWrite = min(gPutRemaining, val.size());
            StorageSD::writeFileBytes(gPutTargetPath.c_str(), (const uint8_t*)val.data(), toWrite, true);
            gPutRemaining -= toWrite;
            if (gPutRemaining == 0) {
                gLastEvent = "Recebido: " + gPutTargetPath;
                sendBleLine("OK PUT " + gPutTargetPath);
            }
            return;
        }

        gPendingCmd += String(val.c_str());
        if (gPendingCmd.indexOf('\n') >= 0 || gPendingCmd.length() > 160) {
            gHasCmd = true;
        }
    }
};

void handleBleCommand(String cmd) {
    cmd.trim();
    if (cmd.length() == 0) return;

    if (cmd == "PING") {
        sendBleLine("PONG BLACK_SH33P " BS_FW_VERSION);
        gLastEvent = "PING recebido";
    } else if (cmd.startsWith("LS")) {
        String dir = (cmd.length() > 3) ? cmd.substring(3) : "/";
        dir.trim();
        if (dir.length() == 0) dir = "/";
        auto items = StorageSD::listDir(dir.c_str());
        sendBleLine("BEGIN LS " + dir);
        for (auto& e : items) {
            sendBleLine((e.isDir ? "D " : "F ") + e.name + " " + String(e.size));
        }
        sendBleLine("END LS");
        gLastEvent = "LS " + dir;
    } else if (cmd.startsWith("GET ")) {
        String path = cmd.substring(4);
        path.trim();
        String content;
        if (StorageSD::readTextFile(path.c_str(), content, 16384)) {
            sendBleLine("BEGIN FILE " + path + " " + String(content.length()));
            size_t off = 0;
            while (off < content.length()) {
                size_t chunk = min((size_t)20, content.length() - off);
                gTxChar->setValue((const uint8_t*)(content.c_str() + off), chunk);
                gTxChar->notify();
                off += chunk;
                delay(10);
            }
            sendBleLine("\nEND FILE");
            gLastEvent = "Enviado: " + path;
        } else {
            sendBleLine("ERR NOT_FOUND");
        }
    } else if (cmd.startsWith("PUT ")) {
        int sp = cmd.lastIndexOf(' ');
        if (sp > 4) {
            gPutTargetPath = cmd.substring(4, sp);
            gPutTargetPath.trim();
            gPutRemaining = cmd.substring(sp + 1).toInt();
            StorageSD::removeFile(gPutTargetPath.c_str());
            sendBleLine("READY PUT");
            gLastEvent = "Recebendo " + gPutTargetPath;
        } else {
            sendBleLine("ERR USAGE PUT <path> <bytes>");
        }
    } else if (cmd.startsWith("RM ")) {
        String path = cmd.substring(3);
        path.trim();
        sendBleLine(StorageSD::removeFile(path.c_str()) ? "OK RM" : "ERR RM");
    } else {
        sendBleLine("CMDS: PING | LS <dir> | GET <path> | PUT <path> <bytes> | RM <path>");
    }
}

void runIphoneTransferServer() {
    if (!StorageSD::isMounted()) StorageSD::mount();

    NimBLEDevice::init("BlackSh33p-BLE");
    NimBLEServer* server = NimBLEDevice::createServer();
    server->setCallbacks(new ServerCallbacks());

    NimBLEService* svc = server->createService(kNusServiceUuid);
    gTxChar = svc->createCharacteristic(kNusTxUuid, NIMBLE_PROPERTY::NOTIFY);
    NimBLECharacteristic* rxChar = svc->createCharacteristic(kNusRxUuid, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
    rxChar->setCallbacks(new RxCallbacks());

    svc->start();
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(kNusServiceUuid);
    adv->enableScanResponse(true);
    adv->start();

    gClientConnected = false;
    gHasCmd = false;
    gPendingCmd = "";
    gLastEvent = "Anunciando BlackSh33p-BLE...";

    auto renderScreen = []() {
        DisplayUI::drawInfoBox("BLE FILE TRANSFER (iOS)", {
            "Nome BLE: BlackSh33p-BLE",
            "App iPhone: Bluefy / WebBLE / nRF",
            "Servico:  NUS (6E400001-...)",
            "Status:   " + gLastEvent,
            "Comandos: LS / GET / PUT / RM"
        }, "Back: Desligar BLE");
    };
    renderScreen();

    uint32_t lastRefresh = millis();
    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();

        if (gHasCmd) {
            String cmd = gPendingCmd;
            gPendingCmd = "";
            gHasCmd = false;
            handleBleCommand(cmd);
            renderScreen();
        }
        if (millis() - lastRefresh > 1200) {
            lastRefresh = millis();
            renderScreen();
        }
        delay(20);
    }

    NimBLEDevice::deinit(true);
    gTxChar = nullptr;
}

void runPassiveBleScanner() {
    NimBLEDevice::init("BlackSh33p-Scan");
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setActiveScan(true);

    DisplayUI::drawToast("Escaneando BLE (4s)...", false, 100);
    const NimBLEScanResults& results = scan->getResults(4000, false);

    std::vector<String> list;
    for (int i = 0; i < results.getCount(); i++) {
        const NimBLEAdvertisedDevice* dev = results.getDevice(i);
        String name = dev->haveName() ? String(dev->getName().c_str()) : "<sem nome>";
        String row = name + " | " + String(dev->getRSSI()) + "dBm";
        list.push_back(row);
    }
    scan->clearResults();
    NimBLEDevice::deinit(true);

    int sel = 0;
    DisplayUI::drawListScreen("SCANNER BLE PASSIVO", list, sel);
    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && sel + 1 < (int)list.size()) {
            sel++;
            DisplayUI::drawListScreen("SCANNER BLE PASSIVO", list, sel);
        } else if (ev == InputEvent::Up && sel > 0) {
            sel--;
            DisplayUI::drawListScreen("SCANNER BLE PASSIVO", list, sel);
        }
        delay(15);
    }
}
} // namespace

void BleIphone::runMenu() {
    const std::vector<String> items = {
        "Transferir Arquivos (iPhone BLE)",
        "Scanner BLE Passivo (Beacons)"
    };
    int sel = 0;
    DisplayUI::drawListScreen("BLUETOOTH & IPHONE", items, sel);

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && sel + 1 < (int)items.size()) {
            sel++;
            DisplayUI::drawListScreen("BLUETOOTH & IPHONE", items, sel);
        } else if (ev == InputEvent::Up && sel > 0) {
            sel--;
            DisplayUI::drawListScreen("BLUETOOTH & IPHONE", items, sel);
        } else if (ev == InputEvent::Select) {
            if (sel == 0) runIphoneTransferServer();
            else runPassiveBleScanner();
            DisplayUI::drawListScreen("BLUETOOTH & IPHONE", items, sel);
        }
        delay(15);
    }
}
