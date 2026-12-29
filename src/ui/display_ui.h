#pragma once
#include <Arduino.h>
#include <TFT_eSPI.h>
#include <vector>

struct MenuCard {
    const char* tag;
    const char* title;
    const char* subtitle;
};

class DisplayUI {
public:
    static void begin();
    static void loadThemeFromSd();
    static void clear();
    static void drawHeader(const char* subtitle, bool bleActive = false);
    static void drawFooter(const char* leftHint, const char* rightHint);
    static void drawSplash();
    static void drawMainMenu(const std::vector<MenuCard>& cards, int selectedIdx);
    static void drawListScreen(const char* title, const std::vector<String>& items, int selectedIdx, const char* footerRight = "Back: Sair");
    static void drawInfoBox(const char* title, const std::vector<String>& lines, const char* footer = "Back: Voltar");
    static void drawToast(const char* msg, bool isError = false, uint16_t durationMs = 900);
    static TFT_eSPI& tft();
};
