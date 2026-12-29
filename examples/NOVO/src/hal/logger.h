#pragma once
#include <Arduino.h>
#include <vector>

class Logger {
public:
    static void begin();
    static void info(const char* tag, const String& msg);
    static void warn(const char* tag, const String& msg);
    static void error(const char* tag, const String& msg);
    static void flushToSd();
    static const std::vector<String>& recentLines();
    static void clearRam();
};
