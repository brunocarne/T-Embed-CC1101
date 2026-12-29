#include "hal/logger.h"
#include "hal/spi_bus.h"
#include "hal/storage_sd.h"
#include <SD.h>

namespace {
constexpr size_t kMaxRamLogs = 80;
constexpr const char* kLogDir  = "/blacksh33p/logs";
constexpr const char* kLogFile = "/blacksh33p/logs/blacksh33p.log";

std::vector<String> gRamLogs;
size_t gFlushedCount = 0;
bool gWritingSd = false;

void appendRaw(const char* level, const char* tag, const String& msg) {
    char prefix[36];
    uint32_t ms = millis();
    snprintf(prefix, sizeof(prefix), "[%5lu.%03lus] [%s] [%s] ",
             (unsigned long)(ms / 1000UL),
             (unsigned long)(ms % 1000UL),
             level, tag);
    String line = String(prefix) + msg;
    Serial.println(line);

    if (gRamLogs.size() >= kMaxRamLogs) {
        gRamLogs.erase(gRamLogs.begin());
        if (gFlushedCount > 0) gFlushedCount--;
    }
    gRamLogs.push_back(line);

    if (!gWritingSd && StorageSD::isMounted()) {
        Logger::flushToSd();
    }
}
} // namespace

void Logger::begin() {
    gRamLogs.reserve(kMaxRamLogs);
    info("BOOT", "Black Sh33p logger iniciado");
}

void Logger::info(const char* tag, const String& msg) {
    appendRaw("INF", tag, msg);
}

void Logger::warn(const char* tag, const String& msg) {
    appendRaw("WRN", tag, msg);
}

void Logger::error(const char* tag, const String& msg) {
    appendRaw("ERR", tag, msg);
}

void Logger::flushToSd() {
    if (gWritingSd || !StorageSD::isMounted() || StorageSD::isUsbMscActive()) return;
    if (gFlushedCount >= gRamLogs.size()) return;

    gWritingSd = true;
    if (SpiBus::lock(300)) {
        SpiBus::deselectAll();
        if (!SD.exists("/blacksh33p")) SD.mkdir("/blacksh33p");
        if (!SD.exists(kLogDir)) SD.mkdir(kLogDir);
        File f = SD.open(kLogFile, FILE_APPEND);
        if (!f) {
            f = SD.open(kLogFile, FILE_WRITE);
        }
        if (f) {
            while (gFlushedCount < gRamLogs.size()) {
                f.println(gRamLogs[gFlushedCount]);
                gFlushedCount++;
            }
            f.flush();
            f.close();
        }
        SpiBus::deselectAll();
        SpiBus::unlock();
    }
    gWritingSd = false;
}

const std::vector<String>& Logger::recentLines() {
    return gRamLogs;
}

void Logger::clearRam() {
    gRamLogs.clear();
    gFlushedCount = 0;
}
