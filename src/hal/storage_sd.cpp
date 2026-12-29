#include "hal/storage_sd.h"
#include "hal/spi_bus.h"
#include "hal/logger.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "ui/display_ui.h"
#include "config/board_pins.h"
#include <SD.h>
#include <USB.h>
#include <USBMSC.h>
#include <algorithm>

namespace {
bool sdMounted = false;
bool usbMscActive = false;
bool usbStackStarted = false;
uint32_t sdFreqHz = 0;
constexpr uint32_t kMountFreqs[] = { 10000000UL, 4000000UL, 1000000UL };

USBMSC gUsbMsc;
volatile uint32_t gMscReadSectors = 0;
volatile uint32_t gMscWriteSectors = 0;
volatile bool gMscEjectedByHost = false;

int32_t onMscRead(uint32_t lba, uint32_t offset, void* buffer, uint32_t bufsize) {
    (void)offset;
    if (!sdMounted || !SpiBus::lock(500)) return -1;
    SpiBus::deselectAll();
    uint32_t sectors = bufsize / 512;
    uint8_t* dst = static_cast<uint8_t*>(buffer);
    for (uint32_t i = 0; i < sectors; i++) {
        if (!SD.readRAW(dst + (i * 512), lba + i)) {
            SpiBus::deselectAll();
            SpiBus::unlock();
            return -1;
        }
    }
    SpiBus::deselectAll();
    SpiBus::unlock();
    gMscReadSectors += sectors;
    return static_cast<int32_t>(bufsize);
}

int32_t onMscWrite(uint32_t lba, uint32_t offset, uint8_t* buffer, uint32_t bufsize) {
    (void)offset;
    if (!sdMounted || !SpiBus::lock(500)) return -1;
    SpiBus::deselectAll();
    uint32_t sectors = bufsize / 512;
    for (uint32_t i = 0; i < sectors; i++) {
        if (!SD.writeRAW(buffer + (i * 512), lba + i)) {
            SpiBus::deselectAll();
            SpiBus::unlock();
            return -1;
        }
    }
    SpiBus::deselectAll();
    SpiBus::unlock();
    gMscWriteSectors += sectors;
    return static_cast<int32_t>(bufsize);
}

bool onMscStartStop(uint8_t power_condition, bool start, bool load_eject) {
    (void)power_condition;
    if (load_eject && !start) {
        gMscEjectedByHost = true;
    }
    return true;
}

String parentDirOf(const String& dir) {
    if (dir == "/" || dir.length() <= 1) return "/";
    String clean = dir;
    if (clean.endsWith("/")) clean.remove(clean.length() - 1);
    int idx = clean.lastIndexOf('/');
    if (idx <= 0) return "/";
    return clean.substring(0, idx);
}

bool matchesExt(const String& name, const char* extFilter) {
    if (!extFilter || extFilter[0] == '\0') return true;
    String low = name;
    low.toLowerCase();
    String ext(extFilter);
    ext.toLowerCase();
    return low.endsWith(ext);
}
} // namespace

bool StorageSD::mount() {
    if (sdMounted) return true;
    if (!SpiBus::lock(400)) {
        Logger::error("SD", "Timeout aguardando mutex SPI");
        return false;
    }

    pinMode(BS_PIN_SD_CS, OUTPUT);
    digitalWrite(BS_PIN_SD_CS, HIGH);
    delay(80);

    bool ok = false;
    for (uint32_t freq : kMountFreqs) {
        SD.end();
        SpiBus::deselectAll();
        delay(20);
        if (SD.begin(BS_PIN_SD_CS, SpiBus::instance(), freq)) {
            ok = true;
            sdFreqHz = freq;
            break;
        }
        Logger::warn("SD", "Tentativa mount falhou @ " + String(freq / 1000000UL) + " MHz");
    }

    SpiBus::deselectAll();
    SpiBus::unlock();

    sdMounted = ok;
    if (ok) {
        ensureStandardDirs();
        Logger::info("SD", "SD montado @ " + String(sdFreqHz / 1000000UL) + " MHz (" +
                           String((unsigned long)totalMB()) + " MB)");
        Logger::flushToSd();
    } else {
        sdFreqHz = 0;
        Logger::error("SD", "Falha ao montar SD em 10/4/1 MHz");
    }
    return ok;
}

void StorageSD::unmount() {
    if (!sdMounted) return;
    Logger::info("SD", "Desmontando cartao SD");
    Logger::flushToSd();
    if (SpiBus::lock(300)) {
        SD.end();
        SpiBus::deselectAll();
        SpiBus::unlock();
    }
    sdMounted = false;
    sdFreqHz = 0;
}

bool StorageSD::isMounted() {
    return sdMounted;
}

bool StorageSD::isUsbMscActive() {
    return usbMscActive;
}

uint32_t StorageSD::mountedFreqHz() {
    return sdFreqHz;
}

uint64_t StorageSD::totalMB() {
    if (!sdMounted || !SpiBus::lock(200)) return 0;
    SpiBus::deselectAll();
    uint64_t mb = SD.totalBytes() / (1024ULL * 1024ULL);
    if (mb == 0) mb = SD.cardSize() / (1024ULL * 1024ULL);
    SpiBus::deselectAll();
    SpiBus::unlock();
    return mb;
}

uint64_t StorageSD::usedMB() {
    if (!sdMounted || !SpiBus::lock(200)) return 0;
    SpiBus::deselectAll();
    uint64_t mb = SD.usedBytes() / (1024ULL * 1024ULL);
    SpiBus::deselectAll();
    SpiBus::unlock();
    return mb;
}

void StorageSD::ensureStandardDirs() {
    if (!sdMounted || !SpiBus::lock(300)) return;
    SpiBus::deselectAll();
    const char* dirs[] = {
        "/subghz",
        "/infrared",
        "/rfid",
        "/BruceRFID",
        "/blacksh33p",
        "/blacksh33p/captures",
        "/blacksh33p/logs"
    };
    for (const char* d : dirs) {
        if (!SD.exists(d)) SD.mkdir(d);
    }
    SpiBus::deselectAll();
    SpiBus::unlock();
}

std::vector<SdFileEntry> StorageSD::listDir(const char* path) {
    std::vector<SdFileEntry> items;
    if (!sdMounted && !mount()) return items;
    if (!SpiBus::lock(400)) return items;

    SpiBus::deselectAll();
    File root = SD.open(path);
    if (!root || !root.isDirectory()) {
        if (root) root.close();
        SpiBus::deselectAll();
        SpiBus::unlock();
        Logger::warn("SD", String("Pasta nao encontrada: ") + path);
        return items;
    }

    File entry = root.openNextFile();
    while (entry && items.size() < 200) {
        PowerPmu::feedWatchdog();
        SdFileEntry e;
        String rawName = String(entry.name());
        int slash = rawName.lastIndexOf('/');
        e.name = (slash >= 0) ? rawName.substring(slash + 1) : rawName;
        e.isDir = entry.isDirectory();
        e.size = e.isDir ? 0 : entry.size();
        e.fullPath = String(path);
        if (!e.fullPath.endsWith("/")) e.fullPath += "/";
        e.fullPath += e.name;

        if (e.name.length() > 0 && !e.name.startsWith(".") && e.name != "System Volume Information") {
            items.push_back(e);
        }
        entry.close();
        entry = root.openNextFile();
    }
    root.close();
    SpiBus::deselectAll();
    SpiBus::unlock();

    std::sort(items.begin(), items.end(), [](const SdFileEntry& a, const SdFileEntry& b) {
        if (a.isDir != b.isDir) return a.isDir > b.isDir;
        return a.name.compareTo(b.name) < 0;
    });
    return items;
}

bool StorageSD::readTextFile(const char* path, String& out, size_t maxBytes) {
    out = "";
    if (!sdMounted && !mount()) return false;
    if (!SpiBus::lock(300)) return false;

    SpiBus::deselectAll();
    File f = SD.open(path, FILE_READ);
    if (!f) {
        SpiBus::deselectAll();
        SpiBus::unlock();
        Logger::error("SD", String("Falha leitura: ") + path);
        return false;
    }
    size_t toRead = min((size_t)f.size(), maxBytes);
    out.reserve(toRead + 1);
    while (f.available() && out.length() < toRead) {
        out += static_cast<char>(f.read());
    }
    f.close();
    SpiBus::deselectAll();
    SpiBus::unlock();
    return true;
}

bool StorageSD::writeFileBytes(const char* path, const uint8_t* data, size_t len, bool append) {
    if (!sdMounted && !mount()) return false;
    if (!SpiBus::lock(300)) return false;

    SpiBus::deselectAll();
    File f = SD.open(path, append ? FILE_APPEND : FILE_WRITE);
    if (!f) {
        SpiBus::deselectAll();
        SpiBus::unlock();
        Logger::error("SD", String("Falha escrita: ") + path);
        return false;
    }
    size_t written = f.write(data, len);
    f.flush();
    f.close();
    SpiBus::deselectAll();
    SpiBus::unlock();
    return written == len;
}

bool StorageSD::removeFile(const char* path) {
    if (!sdMounted && !mount()) return false;
    if (!SpiBus::lock(300)) return false;
    SpiBus::deselectAll();
    bool ok = SD.remove(path);
    SpiBus::deselectAll();
    SpiBus::unlock();
    return ok;
}

void StorageSD::viewTextFileScreen(const String& fullPath) {
    String content;
    if (!readTextFile(fullPath.c_str(), content, 4096)) {
        DisplayUI::drawToast("Erro ao ler arquivo", true, 1000);
        return;
    }

    std::vector<String> allLines;
    int pos = 0;
    while (pos < (int)content.length() && allLines.size() < 120) {
        int nl = content.indexOf('\n', pos);
        if (nl < 0) nl = content.length();
        String l = content.substring(pos, nl);
        l.trim();
        if (l.length() > 0) allLines.push_back(l);
        pos = nl + 1;
    }
    if (allLines.empty()) allLines.push_back("(arquivo vazio)");

    int scroll = 0;
    int slash = fullPath.lastIndexOf('/');
    String title = (slash >= 0) ? fullPath.substring(slash + 1) : fullPath;

    auto renderPage = [&]() {
        std::vector<String> page;
        for (int i = 0; i < 7 && (scroll + i) < (int)allLines.size(); i++) {
            page.push_back(allLines[scroll + i]);
        }
        DisplayUI::drawInfoBox(title.c_str(), page, "Girar: Rolar | Back: Voltar");
    };
    renderPage();

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && scroll + 1 < (int)allLines.size()) {
            scroll++;
            renderPage();
        } else if (ev == InputEvent::Up && scroll > 0) {
            scroll--;
            renderPage();
        }
        delay(15);
    }
}

bool StorageSD::browseInteractive(const char* startDir, const char* extFilter, String& outSelectedPath) {
    if (!sdMounted && !mount()) {
        DisplayUI::drawToast("Cartao SD nao detectado!", true, 1200);
        return false;
    }

    String curDir = (startDir && startDir[0]) ? String(startDir) : String("/");
    if (curDir != "/") {
        bool exists = false;
        if (SpiBus::lock(200)) {
            SpiBus::deselectAll();
            exists = SD.exists(curDir);
            SpiBus::deselectAll();
            SpiBus::unlock();
        }
        if (!exists) curDir = "/";
    }

    int sel = 0;
    std::vector<SdFileEntry> filtered;
    std::vector<String> labels;
    bool needReload = true;

    while (true) {
        if (needReload) {
            filtered.clear();
            labels.clear();
            if (curDir != "/") {
                SdFileEntry up;
                up.name = "..";
                up.fullPath = parentDirOf(curDir);
                up.isDir = true;
                up.size = 0;
                filtered.push_back(up);
                labels.push_back("[..] Voltar para " + up.fullPath);
            }
            auto raw = listDir(curDir.c_str());
            for (const auto& e : raw) {
                if (e.isDir) {
                    filtered.push_back(e);
                    labels.push_back("[DIR] " + e.name);
                } else if (matchesExt(e.name, extFilter)) {
                    filtered.push_back(e);
                    labels.push_back(e.name + " (" + String((unsigned long)e.size) + "B)");
                }
            }
            sel = 0;
            needReload = false;
            DisplayUI::drawListScreen(curDir.c_str(), labels, sel, "Back: Sair");
        }

        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Back) {
            if (curDir != "/" && (!startDir || String(startDir) == "/")) {
                curDir = parentDirOf(curDir);
                needReload = true;
            } else {
                return false;
            }
        } else if (ev == InputEvent::Down && sel + 1 < (int)labels.size()) {
            sel++;
            DisplayUI::drawListScreen(curDir.c_str(), labels, sel, "Back: Sair");
        } else if (ev == InputEvent::Up && sel > 0) {
            sel--;
            DisplayUI::drawListScreen(curDir.c_str(), labels, sel, "Back: Sair");
        } else if (ev == InputEvent::Select && !filtered.empty()) {
            const auto& chosen = filtered[sel];
            if (chosen.isDir) {
                curDir = chosen.fullPath;
                needReload = true;
            } else {
                outSelectedPath = chosen.fullPath;
                return true;
            }
        }
        delay(15);
    }
}

void StorageSD::runUsbMassStorageScreen() {
    if (!sdMounted && !mount()) {
        DisplayUI::drawToast("Cartao SD nao detectado!", true, 1200);
        return;
    }

    uint32_t sectors = 0;
    uint16_t secSize = 512;
    if (SpiBus::lock(300)) {
        SpiBus::deselectAll();
        sectors = SD.numSectors();
        secSize = SD.sectorSize() ? SD.sectorSize() : 512;
        SpiBus::deselectAll();
        SpiBus::unlock();
    }
    if (sectors == 0) {
        Logger::error("USBMSC", "numSectors retornou 0");
        DisplayUI::drawToast("Erro: SD sem setores RAW", true, 1200);
        return;
    }

    Logger::info("USBMSC", "Iniciando modo USB Mass Storage no Windows (" + String(sectors) + " setores)");
    Logger::flushToSd();

    // Pausa escrita FAT do ESP32 enquanto o Windows gerencia o disco
    usbMscActive = true;
    gMscReadSectors = 0;
    gMscWriteSectors = 0;
    gMscEjectedByHost = false;

    if (!usbStackStarted) {
        gUsbMsc.vendorID("BlkSh33p");
        gUsbMsc.productID("T-Embed SD");
        gUsbMsc.productRevision("1.0");
        gUsbMsc.onStartStop(onMscStartStop);
        gUsbMsc.onRead(onMscRead);
        gUsbMsc.onWrite(onMscWrite);
        gUsbMsc.mediaPresent(true);
        gUsbMsc.begin(sectors, secSize);
        USB.begin();
        usbStackStarted = true;
    } else {
        gUsbMsc.mediaPresent(true);
    }

    auto renderUsbStatus = [&]() {
        DisplayUI::drawInfoBox("USB PENDRIVE (WINDOWS)", {
            gMscEjectedByHost ? "Status: Ejetado pelo Windows" : "Status: MONTADO NO WINDOWS (USB)",
            "Capacidade: " + String((unsigned long)((uint64_t)sectors * secSize / (1024ULL * 1024ULL))) + " MB",
            "Leitura PC: " + String((unsigned long)(gMscReadSectors / 2)) + " KB",
            "Escrita PC: " + String((unsigned long)(gMscWriteSectors / 2)) + " KB",
            "",
            "Ejete no Windows antes de apertar Back!"
        }, "Back: Desconectar USB");
    };
    renderUsbStatus();

    uint32_t lastUiMs = millis();
    uint32_t prevR = 0, prevW = 0;
    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) {
            gUsbMsc.mediaPresent(false);
            delay(150);
            PowerPmu::returnToLauncher();
        }
        if (gMscEjectedByHost) break;

        if ((millis() - lastUiMs) > 600 && (gMscReadSectors != prevR || gMscWriteSectors != prevW)) {
            prevR = gMscReadSectors;
            prevW = gMscWriteSectors;
            lastUiMs = millis();
            renderUsbStatus();
        }
        delay(20);
    }

    gUsbMsc.mediaPresent(false);
    delay(200);
    usbMscActive = false;

    // Remonta FAT interno para enxergar arquivos alterados pelo Windows
    if (SpiBus::lock(300)) {
        SD.end();
        SpiBus::deselectAll();
        SpiBus::unlock();
    }
    sdMounted = false;
    mount();
    Logger::info("USBMSC", "Modo USB encerrado; SD remontado internamente");
    DisplayUI::drawToast("USB desconectado e SD atualizado", false, 900);
}
