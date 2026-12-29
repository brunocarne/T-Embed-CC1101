#pragma once
#include <Arduino.h>
#include <vector>

struct SdFileEntry {
    String name;
    String fullPath;
    bool isDir;
    size_t size;
};

class StorageSD {
public:
    static bool mount();
    static void unmount();
    static bool isMounted();
    static bool isUsbMscActive();
    static uint32_t mountedFreqHz();
    static uint64_t totalMB();
    static uint64_t usedMB();

    static void ensureStandardDirs();
    static std::vector<SdFileEntry> listDir(const char* path);
    static bool readTextFile(const char* path, String& out, size_t maxBytes = 8192);
    static bool writeFileBytes(const char* path, const uint8_t* data, size_t len, bool append = false);
    static bool removeFile(const char* path);

    static bool browseInteractive(const char* startDir, const char* extFilter, String& outSelectedPath);
    static void viewTextFileScreen(const String& fullPath);

    // Monta o cartao SD como unidade USB (Pendrive D:\) no Windows via USBMSC
    static void runUsbMassStorageScreen();
};
