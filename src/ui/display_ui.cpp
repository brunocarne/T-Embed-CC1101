#include "ui/display_ui.h"
#include "config/board_pins.h"
#include "config/theme.h"
#include "hal/spi_bus.h"
#include "hal/power_pmu.h"
#include "hal/storage_sd.h"
#include "hal/logger.h"
#include <SD.h>

namespace {
TFT_eSPI screen;

bool extractJsonHex16(const String& json, const char* key, uint16_t& outVal) {
    String needle = String("\"") + key + "\"";
    int kPos = json.indexOf(needle);
    if (kPos < 0) return false;
    int colon = json.indexOf(':', kPos + needle.length());
    if (colon < 0) return false;
    int q1 = json.indexOf('"', colon + 1);
    if (q1 < 0) return false;
    int q2 = json.indexOf('"', q1 + 1);
    if (q2 < 0 || q2 == q1 + 1) return false;
    String hexStr = json.substring(q1 + 1, q2);
    hexStr.trim();
    if (hexStr.startsWith("0x") || hexStr.startsWith("0X")) {
        hexStr = hexStr.substring(2);
    }
    if (hexStr.isEmpty()) return false;
    char* endPtr = nullptr;
    unsigned long parsed = strtoul(hexStr.c_str(), &endPtr, 16);
    if (endPtr == hexStr.c_str()) return false;
    outVal = static_cast<uint16_t>(parsed & 0xFFFFU);
    return true;
}

bool extractJsonInt(const String& json, const char* key, int& outVal) {
    String needle = String("\"") + key + "\"";
    int kPos = json.indexOf(needle);
    if (kPos < 0) return false;
    int colon = json.indexOf(':', kPos + needle.length());
    if (colon < 0) return false;
    int idx = colon + 1;
    while (idx < (int)json.length() && (json[idx] == ' ' || json[idx] == '\t' || json[idx] == '"')) {
        idx++;
    }
    if (idx >= (int)json.length()) return false;
    char* endPtr = nullptr;
    long parsed = strtol(json.c_str() + idx, &endPtr, 10);
    if (endPtr == json.c_str() + idx) return false;
    outVal = static_cast<int>(parsed);
    return true;
}

void drawStealthCrest(int16_t cx, int16_t cy) {
    // Escudo / emblema vetorial leve Black Sh33p (zero alocacao de RAM/stack)
    screen.fillRoundRect(cx - 22, cy - 22, 44, 44, 8, bs_theme::kSurfaceDark);
    screen.drawRoundRect(cx - 22, cy - 22, 44, 44, 8, bs_theme::kRedAccent);
    screen.drawRoundRect(cx - 19, cy - 19, 38, 38, 6, bs_theme::kBorderGray);

    // Chifres estilizados + silhueta geometrica em vermelho/branco
    screen.fillTriangle(cx - 15, cy - 6, cx - 7, cy - 14, cx - 5, cy - 4, bs_theme::kRedAccent);
    screen.fillTriangle(cx + 15, cy - 6, cx + 7, cy - 14, cx + 5, cy - 4, bs_theme::kRedAccent);
    screen.fillRoundRect(cx - 8, cy - 7, 16, 18, 4, bs_theme::kBgBlack);
    screen.drawRoundRect(cx - 8, cy - 7, 16, 18, 4, bs_theme::kTextPrimary);

    // Olhos vermelhos brilhantes
    screen.fillRect(cx - 5, cy - 1, 3, 2, bs_theme::kRedBright);
    screen.fillRect(cx + 3, cy - 1, 3, 2, bs_theme::kRedBright);

    // Ondas RF laterais
    screen.drawFastVLine(cx - 14, cy + 4, 7, bs_theme::kRedAccent);
    screen.drawFastVLine(cx + 14, cy + 4, 7, bs_theme::kRedAccent);
}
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

void DisplayUI::loadThemeFromSd() {
    if (!StorageSD::isMounted()) return;
    if (!SpiBus::lock(250)) return;
    SpiBus::deselectAll();

    const char* candidates[] = {
        "/blacksh33p/theme.json",
        "/themes/theme.json",
        "/theme/theme.json",
        "/theme.json"
    };

    String foundPath;
    String content;
    for (const char* path : candidates) {
        if (SD.exists(path)) {
            File f = SD.open(path, FILE_READ);
            if (f && f.size() > 8 && f.size() <= 4096) {
                content = f.readString();
                foundPath = path;
            }
            if (f) f.close();
            if (!foundPath.isEmpty()) break;
        }
    }
    SpiBus::deselectAll();
    SpiBus::unlock();

    if (foundPath.isEmpty()) return;

    uint16_t pri = 0, sec = 0, bg = 0;
    int border = 1;
    if (extractJsonHex16(content, "priColor", pri)) {
        bs_theme::kRedAccent = pri;
    }
    if (extractJsonHex16(content, "secColor", sec)) {
        bs_theme::kTextMuted = sec;
    }
    if (extractJsonHex16(content, "bgColor", bg)) {
        bs_theme::kBgBlack = bg;
    }
    if (extractJsonInt(content, "border", border)) {
        bs_theme::kShowBorder = (border != 0);
    }

    Logger::info("UI", "Tema aplicado do SD: " + foundPath);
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

    // Moldura Stealth estilo tema tatico (zero GIF / zero risco de stack overflow)
    screen.drawRoundRect(6, 6, BS_TFT_WIDTH - 12, BS_TFT_HEIGHT - 12, 6, bs_theme::kBorderGray);
    screen.fillRect(6, 16, 4, BS_TFT_HEIGHT - 32, bs_theme::kRedAccent);
    screen.fillRect(BS_TFT_WIDTH - 10, 16, 4, BS_TFT_HEIGHT - 32, bs_theme::kRedAccent);

    // Barra superior de status de boot
    screen.fillRoundRect(16, 14, BS_TFT_WIDTH - 32, 20, 4, bs_theme::kSurfaceDark);
    screen.setTextSize(1);
    screen.setTextColor(bs_theme::kRedAccent, bs_theme::kSurfaceDark);
    screen.setCursor(24, 20);
    screen.print("BR HARDWARE SECURITY SUITE");

    BatteryStatus bat = PowerPmu::readBattery();
    screen.setTextColor(bs_theme::kTextMuted, bs_theme::kSurfaceDark);
    screen.setCursor(BS_TFT_WIDTH - 86, 20);
    if (bat.percent >= 0) {
        screen.printf("BAT %3d%%", bat.percent);
    } else {
        screen.print("BAT  OK ");
    }

    // Emblema vetorial + Titulo principal
    drawStealthCrest(44, 76);

    screen.setTextColor(bs_theme::kTextPrimary, bs_theme::kBgBlack);
    screen.setTextSize(3);
    screen.setCursor(76, 54);
    screen.print("BLACK SH33P");

    screen.setTextSize(1);
    screen.setTextColor(bs_theme::kRedAccent, bs_theme::kBgBlack);
    screen.setCursor(78, 84);
    screen.printf("LILYGO T-EMBED CC1101 PLUS  //  v%s", BS_FW_VERSION);

    // Badges de modulos ativos (inspirado no page_startup + theme pack)
    const char* badges[] = {"SUB-GHZ", "NRF24", "IR-BR", "WIFI", "BLE", StorageSD::isMounted() ? "SD:OK" : "SD:--"};
    int16_t bx = 18;
    for (int i = 0; i < 6; i++) {
        bool okBadge = (i < 5) || StorageSD::isMounted();
        uint16_t bBorder = okBadge ? bs_theme::kBorderGray : bs_theme::kRedBright;
        screen.fillRoundRect(bx, 110, 46, 16, 3, bs_theme::kSurfaceDark);
        screen.drawRoundRect(bx, 110, 46, 16, 3, bBorder);
        screen.setTextColor(i == 0 ? bs_theme::kRedAccent : bs_theme::kTextPrimary, bs_theme::kSurfaceDark);
        screen.setCursor(bx + 4, 114);
        screen.print(badges[i]);
        bx += 48;
    }

    // Barra de progresso suave (curta, alimentando Watchdog)
    const int16_t barX = 18;
    const int16_t barY = 138;
    const int16_t barW = BS_TFT_WIDTH - 36;
    screen.fillRoundRect(barX, barY, barW, 8, 3, bs_theme::kSurfaceDark);
    screen.drawRoundRect(barX, barY, barW, 8, 3, bs_theme::kBorderGray);

    SpiBus::deselectAll();
    SpiBus::unlock();

    for (int step = 1; step <= 8; step++) {
        PowerPmu::feedWatchdog();
        if (SpiBus::lock(100)) {
            int16_t fillW = ((barW - 4) * step) / 8;
            screen.fillRoundRect(barX + 2, barY + 2, fillW, 4, 2, bs_theme::kRedAccent);
            SpiBus::deselectAll();
            SpiBus::unlock();
        }
        delay(55);
    }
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
        if (bs_theme::kShowBorder || sel) {
            screen.drawRoundRect(8, y, BS_TFT_WIDTH - 16, cardH, 4, border);
        }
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
