#include "ui/display_ui.h"
#include "config/board_pins.h"
#include "config/theme.h"
#include "hal/spi_bus.h"
#include "hal/power_pmu.h"
#include "hal/storage_sd.h"
#include "hal/logger.h"

namespace {
TFT_eSPI screen;
}

TFT_eSPI& DisplayUI::tft() {
    return screen;
}

void DisplayUI::begin() {
    if (!SpiBus::lock(300)) return;
    SpiBus::deselectAll();
    pinMode(BS_PIN_TFT_BL, OUTPUT);
    digitalWrite(BS_PIN_TFT_BL, HIGH);
    screen.init();
    screen.setRotation(3);
    // Compartilha a instancia HSPI do TFT_eSPI com SD, CC1101 e nRF24
    SpiBus::bindSharedSpi(&screen.getSPIinstance());
    screen.fillScreen(bs_theme::kBgBlack);
    SpiBus::deselectAll();
    SpiBus::unlock();
    Logger::info("TFT", "ST7789 HSPI inicializado e vinculado ao SpiBus");
}

void DisplayUI::clear() {
    if (!SpiBus::lock(200)) return;
    screen.fillScreen(bs_theme::kBgBlack);
    SpiBus::deselectAll();
    SpiBus::unlock();
}

void DisplayUI::drawSplash() {
    if (!SpiBus::lock(300)) return;
    screen.fillScreen(bs_theme::kBgBlack);
    screen.drawRect(8, 8, BS_TFT_WIDTH - 16, BS_TFT_HEIGHT - 16, bs_theme::kRedAccent);
    screen.fillRect(14, 14, 6, BS_TFT_HEIGHT - 28, bs_theme::kRedAccent);

    screen.setTextColor(bs_theme::kTextPrimary, bs_theme::kBgBlack);
    screen.setTextSize(3);
    screen.setCursor(34, 42);
    screen.print("BLACK SH33P");

    screen.setTextColor(bs_theme::kRedAccent, bs_theme::kBgBlack);
    screen.setTextSize(1);
    screen.setCursor(36, 78);
    screen.print("T-EMBED CC1101 PLUS  //  BR SECURITY SUITE");

    screen.setTextColor(bs_theme::kTextMuted, bs_theme::kBgBlack);
    screen.setCursor(36, 108);
    screen.printf("FW %s  |  Sub-GHz / nRF24 / IR / BLE / Chameleon", BS_FW_VERSION);

    screen.fillRect(36, 132, 240, 4, bs_theme::kSurfaceDark);
    screen.fillRect(36, 132, 180, 4, bs_theme::kRedAccent);
    SpiBus::deselectAll();
    SpiBus::unlock();
}

void DisplayUI::drawHeader(const char* subtitle, bool bleActive) {
    if (!SpiBus::lock(200)) return;
    BatteryStatus bat = PowerPmu::readBattery();

    screen.fillRect(0, 0, BS_TFT_WIDTH, bs_theme::kHeaderH, bs_theme::kSurfaceDark);
    screen.drawFastHLine(0, bs_theme::kHeaderH - 1, BS_TFT_WIDTH, bs_theme::kRedAccent);

    screen.fillRoundRect(6, 4, 78, 18, 3, bs_theme::kRedAccent);
    screen.setTextColor(bs_theme::kTextPrimary, bs_theme::kRedAccent);
    screen.setTextSize(1);
    screen.setCursor(11, 9);
    screen.print("BLACK SH33P");

    screen.setTextColor(bs_theme::kTextMuted, bs_theme::kSurfaceDark);
    screen.setCursor(90, 9);
    String sub(subtitle);
    if (sub.length() > 22) sub = sub.substring(0, 22);
    screen.print(sub);

    int rightX = BS_TFT_WIDTH - 46;
    screen.setTextColor(bat.percent > 20 ? bs_theme::kTextPrimary : bs_theme::kRedBright, bs_theme::kSurfaceDark);
    screen.setCursor(rightX, 9);
    if (bat.percent >= 0) {
        screen.printf("%3d%%", bat.percent);
    } else {
        screen.print("--%");
    }

    if (StorageSD::isMounted()) {
        screen.setTextColor(bs_theme::kStatusOk, bs_theme::kSurfaceDark);
        screen.setCursor(rightX - 24, 9);
        screen.print("SD");
    } else {
        screen.setTextColor(bs_theme::kRedBright, bs_theme::kSurfaceDark);
        screen.setCursor(rightX - 24, 9);
        screen.print("!SD");
    }
    if (bleActive) {
        screen.setTextColor(bs_theme::kRedBright, bs_theme::kSurfaceDark);
        screen.setCursor(rightX - 50, 9);
        screen.print("BLE");
    }
    SpiBus::deselectAll();
    SpiBus::unlock();
}

void DisplayUI::drawFooter(const char* leftHint, const char* rightHint) {
    if (!SpiBus::lock(200)) return;
    int y = BS_TFT_HEIGHT - bs_theme::kFooterH;
    screen.fillRect(0, y, BS_TFT_WIDTH, bs_theme::kFooterH, bs_theme::kSurfaceDark);
    screen.drawFastHLine(0, y, BS_TFT_WIDTH, bs_theme::kBorderGray);

    screen.setTextSize(1);
    screen.setTextColor(bs_theme::kTextMuted, bs_theme::kSurfaceDark);
    screen.setCursor(8, y + 6);
    screen.print(leftHint);

    int rw = strlen(rightHint) * 6;
    screen.setCursor(BS_TFT_WIDTH - rw - 8, y + 6);
    screen.print(rightHint);
    SpiBus::deselectAll();
    SpiBus::unlock();
}

void DisplayUI::drawMainMenu(const std::vector<MenuCard>& cards, int selectedIdx) {
    if (!SpiBus::lock(200)) return;
    drawHeader("MENU");

    const int visibleRows = 3;
    const int cardH = 36;
    const int gap = 4;
    int startIdx = 0;
    if (selectedIdx >= visibleRows) {
        startIdx = selectedIdx - visibleRows + 1;
    }

    screen.fillRect(0, bs_theme::kContentY, BS_TFT_WIDTH, bs_theme::kContentH, bs_theme::kBgBlack);

    for (int r = 0; r < visibleRows; r++) {
        int idx = startIdx + r;
        if (idx >= (int)cards.size()) break;
        int y = bs_theme::kContentY + r * (cardH + gap);
        bool sel = (idx == selectedIdx);

        uint16_t bg = sel ? bs_theme::kCardGray : bs_theme::kSurfaceDark;
        uint16_t border = sel ? bs_theme::kRedAccent : bs_theme::kBorderGray;
        screen.fillRoundRect(8, y, BS_TFT_WIDTH - 16, cardH, 4, bg);
        screen.drawRoundRect(8, y, BS_TFT_WIDTH - 16, cardH, 4, border);
        if (sel) {
            screen.fillRect(8, y + 4, 4, cardH - 8, bs_theme::kRedAccent);
        }

        screen.fillRoundRect(18, y + 7, 42, 22, 3, sel ? bs_theme::kRedAccent : bs_theme::kBgBlack);
        screen.setTextColor(bs_theme::kTextPrimary, sel ? bs_theme::kRedAccent : bs_theme::kBgBlack);
        screen.setTextSize(1);
        screen.setCursor(23, y + 14);
        screen.print(cards[idx].tag);

        screen.setTextColor(bs_theme::kTextPrimary, bg);
        screen.setCursor(68, y + 7);
        screen.print(cards[idx].title);

        screen.setTextColor(bs_theme::kTextMuted, bg);
        screen.setCursor(68, y + 20);
        screen.print(cards[idx].subtitle);
    }

    drawFooter("Girar: Navegar  |  OK: Abrir", "Enc+Back 3s: Launcher");
    SpiBus::deselectAll();
    SpiBus::unlock();
}

void DisplayUI::drawListScreen(const char* title, const std::vector<String>& items, int selectedIdx, const char* footerRight) {
    if (!SpiBus::lock(200)) return;
    drawHeader(title);
    screen.fillRect(0, bs_theme::kContentY, BS_TFT_WIDTH, bs_theme::kContentH, bs_theme::kBgBlack);

    const int visible = 5;
    const int rowH = 22;
    int start = (selectedIdx >= visible) ? (selectedIdx - visible + 1) : 0;

    if (items.empty()) {
        screen.setTextColor(bs_theme::kTextMuted, bs_theme::kBgBlack);
        screen.setTextSize(1);
        screen.setCursor(20, 75);
        screen.print("Nenhum item encontrado.");
    } else {
        for (int r = 0; r < visible; r++) {
            int idx = start + r;
            if (idx >= (int)items.size()) break;
            int y = bs_theme::kContentY + 2 + r * (rowH + 1);
            bool sel = (idx == selectedIdx);
            uint16_t bg = sel ? bs_theme::kCardGray : bs_theme::kBgBlack;
            screen.fillRect(8, y, BS_TFT_WIDTH - 16, rowH, bg);
            if (sel) {
                screen.fillRect(8, y, 3, rowH, bs_theme::kRedAccent);
            }
            screen.setTextSize(1);
            screen.setTextColor(sel ? bs_theme::kTextPrimary : bs_theme::kTextMuted, bg);
            screen.setCursor(18, y + 7);
            String line = items[idx];
            if (line.length() > 46) line = line.substring(0, 43) + "...";
            screen.print(line);
        }
    }

    drawFooter("OK: Abrir", footerRight);
    SpiBus::deselectAll();
    SpiBus::unlock();
}

void DisplayUI::drawInfoBox(const char* title, const std::vector<String>& lines, const char* footer) {
    if (!SpiBus::lock(200)) return;
    drawHeader(title);
    screen.fillRect(0, bs_theme::kContentY, BS_TFT_WIDTH, bs_theme::kContentH, bs_theme::kBgBlack);
    screen.drawRoundRect(8, bs_theme::kContentY, BS_TFT_WIDTH - 16, bs_theme::kContentH - 2, 4, bs_theme::kBorderGray);

    screen.setTextSize(1);
    int y = bs_theme::kContentY + 8;
    for (size_t i = 0; i < lines.size() && i < 8; i++) {
        screen.setTextColor(i == 0 ? bs_theme::kRedAccent : bs_theme::kTextPrimary, bs_theme::kBgBlack);
        screen.setCursor(16, y);
        String line = lines[i];
        if (line.length() > 47) line = line.substring(0, 44) + "...";
        screen.print(line);
        y += 14;
    }

    drawFooter("Black Sh33p", footer);
    SpiBus::deselectAll();
    SpiBus::unlock();
}

void DisplayUI::drawToast(const char* msg, bool isError, uint16_t durationMs) {
    if (!SpiBus::lock(200)) return;
    int w = 276;
    int h = 44;
    int x = (BS_TFT_WIDTH - w) / 2;
    int y = (BS_TFT_HEIGHT - h) / 2;
    screen.fillRoundRect(x, y, w, h, 6, bs_theme::kSurfaceDark);
    screen.drawRoundRect(x, y, w, h, 6, isError ? bs_theme::kRedBright : bs_theme::kRedAccent);
    screen.setTextSize(1);
    screen.setTextColor(bs_theme::kTextPrimary, bs_theme::kSurfaceDark);
    screen.setCursor(x + 12, y + 18);
    String line(msg);
    if (line.length() > 42) line = line.substring(0, 39) + "...";
    screen.print(line);
    SpiBus::deselectAll();
    SpiBus::unlock();
    if (durationMs > 0) delay(durationMs);
}
