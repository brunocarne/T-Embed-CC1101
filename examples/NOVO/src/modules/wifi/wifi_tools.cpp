#include "modules/wifi/wifi_tools.h"
#include "config/theme.h"
#include "hal/spi_bus.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/storage_sd.h"
#include "hal/logger.h"
#include "ui/display_ui.h"
#include <WiFi.h>
#include <esp_wifi.h>
#include <vector>

namespace {
constexpr int kSniffSlots = 8;
constexpr uint16_t kSniffSlotSize = 300;

struct SniffSlot {
    uint8_t data[kSniffSlotSize];
    uint16_t len;
    volatile bool used;
};

SniffSlot gSniffBuf[kSniffSlots];
volatile int gSniffHead = 0;
volatile uint32_t gSniffCaptured = 0;
volatile uint32_t gSniffDropped = 0;

void IRAM_ATTR wifiSnifferCb(void* buf, wifi_promiscuous_pkt_type_t type) {
    if (type == WIFI_PKT_MISC) return;
    wifi_promiscuous_pkt_t* pkt = (wifi_promiscuous_pkt_t*)buf;
    uint16_t len = pkt->rx_ctrl.sig_len;
    if (len > kSniffSlotSize) len = kSniffSlotSize;
    int slot = gSniffHead;
    if (gSniffBuf[slot].used) {
        gSniffDropped++;
        return;
    }
    memcpy(gSniffBuf[slot].data, pkt->payload, len);
    gSniffBuf[slot].len = len;
    gSniffBuf[slot].used = true;
    gSniffHead = (slot + 1) % kSniffSlots;
    gSniffCaptured++;
}

// Heuristica simples de EAPOL (handshake WPA/WPA2): frame 802.11 tipo Data +
// LLC/SNAP (AA AA 03 00 00 00) + EtherType 0x888E. Nao decifra nada, so
// identifica candidatos no .pcap gravado para abrir depois no Wireshark/hashcat.
bool looksLikeEapol(const uint8_t* d, uint16_t len) {
    if (len < 36) return false;
    bool isData = (d[0] & 0x0C) == 0x08;
    if (!isData) return false;
    bool qos = (d[0] & 0x80) != 0;
    int hdrLen = qos ? 26 : 24;
    if (len < hdrLen + 8) return false;
    const uint8_t* llc = d + hdrLen;
    return (llc[0] == 0xAA && llc[1] == 0xAA && llc[2] == 0x03 && llc[6] == 0x88 && llc[7] == 0x8E);
}

void writePcapGlobalHeader(const String& path) {
    uint8_t hdr[24];
    uint32_t magic = 0xa1b2c3d4;
    uint16_t verMaj = 2, verMin = 4;
    int32_t thiszone = 0;
    uint32_t sigfigs = 0, snaplen = 65535, network = 105; // LINKTYPE_IEEE802_11
    memcpy(hdr + 0, &magic, 4);
    memcpy(hdr + 4, &verMaj, 2);
    memcpy(hdr + 6, &verMin, 2);
    memcpy(hdr + 8, &thiszone, 4);
    memcpy(hdr + 12, &sigfigs, 4);
    memcpy(hdr + 16, &snaplen, 4);
    memcpy(hdr + 20, &network, 4);
    StorageSD::writeFileBytes(path.c_str(), hdr, sizeof(hdr), false);
}

void appendPcapPacket(const String& path, const uint8_t* data, uint16_t len) {
    uint8_t out[16 + kSniffSlotSize];
    uint32_t tsSec = millis() / 1000;
    uint32_t tsUsec = (millis() % 1000) * 1000;
    uint32_t incl = len, orig = len;
    memcpy(out + 0, &tsSec, 4);
    memcpy(out + 4, &tsUsec, 4);
    memcpy(out + 8, &incl, 4);
    memcpy(out + 12, &orig, 4);
    memcpy(out + 16, data, len);
    StorageSD::writeFileBytes(path.c_str(), out, 16 + len, true);
}

bool loadWifiCreds(String& ssid, String& pass) {
    String content;
    if (!StorageSD::readTextFile("/blacksh33p/wifi.txt", content, 256)) return false;
    ssid = ""; pass = "";
    int pos = 0;
    while (pos < (int)content.length()) {
        int nl = content.indexOf('\n', pos);
        if (nl < 0) nl = content.length();
        String line = content.substring(pos, nl);
        line.trim();
        if (line.startsWith("SSID:")) ssid = line.substring(5);
        else if (line.startsWith("PASS:")) pass = line.substring(5);
        pos = nl + 1;
    }
    ssid.trim();
    pass.trim();
    return ssid.length() > 0;
}

void runConnectWifiSta() {
    String ssid, pass;
    if (!loadWifiCreds(ssid, pass)) {
        DisplayUI::drawToast("Crie /blacksh33p/wifi.txt (SSID:/PASS:)", true, 1600);
        return;
    }
    DisplayUI::drawToast(("Conectando: " + ssid).c_str(), false, 100);
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), pass.c_str());

    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - start) < 15000) {
        PowerPmu::feedWatchdog();
        if (InputEncoder::poll() == InputEvent::Back) {
            WiFi.disconnect(true);
            return;
        }
        delay(200);
    }

    if (WiFi.status() == WL_CONNECTED) {
        Logger::info("WIFI", "Conectado a " + ssid + " IP=" + WiFi.localIP().toString());
        DisplayUI::drawToast(("Conectado! IP " + WiFi.localIP().toString()).c_str(), false, 1500);
    } else {
        Logger::error("WIFI", "Falha ao conectar em " + ssid);
        DisplayUI::drawToast("Falha ao conectar (timeout 15s)", true, 1200);
    }
}

void runStartAp() {
    const String ssid = "BlackSh33p-AP";
    const String pass = "blacksh33p1"; // minimo 8 chars p/ WPA2

    WiFi.mode(WIFI_AP);
    bool ok = WiFi.softAP(ssid.c_str(), pass.c_str(), 1, 0, 4);
    if (!ok) {
        DisplayUI::drawToast("Falha ao iniciar AP", true, 1200);
        return;
    }
    Logger::info("WIFI", "AP iniciado: " + ssid + " IP=" + WiFi.softAPIP().toString());

    auto renderStatus = [&]() {
        DisplayUI::drawInfoBox("AP ATIVO", {
            "SSID:   " + ssid,
            "Senha:  " + pass,
            "IP:     " + WiFi.softAPIP().toString(),
            "Clientes: " + String(WiFi.softAPgetStationNum()) + "/4"
        }, "Back: Parar AP");
    };
    renderStatus();

    uint32_t lastUi = millis();
    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) {
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_OFF);
            PowerPmu::returnToLauncher();
        }
        if ((millis() - lastUi) > 1000) {
            lastUi = millis();
            renderStatus();
        }
        delay(50);
    }
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
}

void runApInfo() {
    std::vector<String> lines;
    wifi_mode_t mode = WiFi.getMode();
    if (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA) {
        lines = {
            "Modo: Access Point",
            "SSID: " + WiFi.softAPSSID(),
            "IP:   " + WiFi.softAPIP().toString(),
            "Clientes: " + String(WiFi.softAPgetStationNum()),
            "MAC:  " + WiFi.softAPmacAddress()
        };
    } else if (WiFi.status() == WL_CONNECTED) {
        lines = {
            "Modo: Station (conectado)",
            "SSID:  " + WiFi.SSID(),
            "BSSID: " + WiFi.BSSIDstr(),
            "IP: " + WiFi.localIP().toString() + " GW: " + WiFi.gatewayIP().toString(),
            "RSSI: " + String(WiFi.RSSI()) + " dBm  Canal: " + String(WiFi.channel())
        };
    } else {
        lines = { "WiFi desligado.", "Conecte (STA) ou inicie o AP primeiro." };
    }
    DisplayUI::drawInfoBox("WIFI INFO", lines);
    while (InputEncoder::poll() != InputEvent::Back) {
        PowerPmu::feedWatchdog();
        delay(15);
    }
}

void runRawSniffer() {
    if (!StorageSD::isMounted()) StorageSD::mount();
    String path = "/blacksh33p/captures/wifi_" + String(millis()) + ".pcap";
    writePcapGlobalHeader(path);

    gSniffCaptured = 0;
    gSniffDropped = 0;
    uint32_t eapolHits = 0;
    for (int i = 0; i < kSniffSlots; i++) gSniffBuf[i].used = false;

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_promiscuous(true);
    esp_wifi_set_promiscuous_rx_cb(&wifiSnifferCb);
    uint8_t channel = 1;
    esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);

    auto renderStatus = [&]() {
        DisplayUI::drawInfoBox("WIFI RAW SNIFFER", {
            "Canal: " + String(channel) + " (Girar: muda)",
            "Capturados: " + String(gSniffCaptured),
            "EAPOL candidatos: " + String(eapolHits),
            "Descartados: " + String(gSniffDropped),
            "Arquivo: " + path
        }, "Back: Parar");
    };
    renderStatus();

    uint32_t lastUi = millis();
    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) {
            esp_wifi_set_promiscuous(false);
            esp_wifi_stop();
            PowerPmu::returnToLauncher();
        }
        if (ev == InputEvent::Up && channel < 13) {
            channel++;
            esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
            renderStatus();
        } else if (ev == InputEvent::Down && channel > 1) {
            channel--;
            esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
            renderStatus();
        }

        for (int i = 0; i < kSniffSlots; i++) {
            if (!gSniffBuf[i].used) continue;
            uint16_t len = gSniffBuf[i].len;
            uint8_t local[kSniffSlotSize];
            memcpy(local, gSniffBuf[i].data, len);
            gSniffBuf[i].used = false;

            if (looksLikeEapol(local, len)) eapolHits++;
            if (SpiBus::lock(200)) {
                SpiBus::deselectAll();
                appendPcapPacket(path, local, len);
                SpiBus::deselectAll();
                SpiBus::unlock();
            }
        }
        if ((millis() - lastUi) > 700) {
            lastUi = millis();
            renderStatus();
        }
        delay(10);
    }
    esp_wifi_set_promiscuous(false);
    esp_wifi_stop();
    Logger::info("WIFI", "Sniffer encerrado: " + String(gSniffCaptured) + " pacotes, " +
                        String(eapolHits) + " EAPOL, salvo em " + path);
}

void runChannelAnalyzer() {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_promiscuous(true);
    esp_wifi_set_promiscuous_rx_cb(&wifiSnifferCb);

    constexpr int kChannels = 13;
    uint32_t counts[kChannels] = {0};

    DisplayUI::clear();
    DisplayUI::drawHeader("WIFI CHANNEL ANALYZER");
    DisplayUI::drawFooter("Canais 1-13 (2.4 GHz)", "Back: Sair");

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) {
            esp_wifi_set_promiscuous(false);
            esp_wifi_stop();
            PowerPmu::returnToLauncher();
        }

        for (int ch = 1; ch <= kChannels; ch++) {
            PowerPmu::feedWatchdog();
            esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
            gSniffCaptured = 0;
            for (int i = 0; i < kSniffSlots; i++) gSniffBuf[i].used = false;
            delay(110);
            uint32_t hits = gSniffCaptured;
            counts[ch - 1] = (counts[ch - 1] * 2 + hits) / 3;
        }

        if (SpiBus::lock(200)) {
            auto& tft = DisplayUI::tft();
            tft.fillRect(10, bs_theme::kContentY + 2, 300, 112, bs_theme::kBgBlack);
            tft.setTextSize(1);
            tft.setTextColor(bs_theme::kTextMuted, bs_theme::kBgBlack);
            tft.setCursor(14, bs_theme::kContentY + 4);
            tft.print("Ch1 .. Ch13 (ocupacao relativa)");
            for (int ch = 1; ch <= kChannels; ch++) {
                int h = map((int)min((uint32_t)200, counts[ch - 1]), 0, 200, 2, 90);
                uint16_t col = (counts[ch - 1] > 80) ? bs_theme::kRedBright :
                               (counts[ch - 1] > 20) ? bs_theme::kRedAccent : bs_theme::kCardGray;
                tft.fillRect(20 + (ch - 1) * 22, bs_theme::kContentY + 108 - h, 16, h, col);
            }
            SpiBus::deselectAll();
            SpiBus::unlock();
        }
    }
    esp_wifi_set_promiscuous(false);
    esp_wifi_stop();
}
} // namespace

void WifiTools::runMenu() {
    const std::vector<String> items = {
        "Conectar WiFi (STA)",
        "Iniciar AP (Start AP)",
        "AP / Conexao Info",
        "RAW Sniffer (.pcap + EAPOL)",
        "Channel Analyzer (1-13)"
    };
    int sel = 0;
    DisplayUI::drawListScreen("WIFI TOOLS", items, sel);

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && sel + 1 < (int)items.size()) {
            sel++;
            DisplayUI::drawListScreen("WIFI TOOLS", items, sel);
        } else if (ev == InputEvent::Up && sel > 0) {
            sel--;
            DisplayUI::drawListScreen("WIFI TOOLS", items, sel);
        } else if (ev == InputEvent::Select) {
            if (sel == 0) runConnectWifiSta();
            else if (sel == 1) runStartAp();
            else if (sel == 2) runApInfo();
            else if (sel == 3) runRawSniffer();
            else if (sel == 4) runChannelAnalyzer();
            DisplayUI::drawListScreen("WIFI TOOLS", items, sel);
        }
        delay(15);
    }
}
