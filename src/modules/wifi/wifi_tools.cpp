#include "modules/wifi/wifi_tools.h"
#include "config/board_pins.h"
#include "config/theme.h"
#include "hal/spi_bus.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/storage_sd.h"
#include "hal/logger.h"
#include "ui/display_ui.h"
#include <Preferences.h>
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

// Contadores leves por canal (1..13) para o Channel Analyzer sem bloquear nos 8 slots do PCAP
volatile uint32_t gChanPkts[14] = {0};
volatile int8_t   gChanPeakRssi[14] = {-100, -100, -100, -100, -100, -100, -100, -100, -100, -100, -100, -100, -100, -100};

void IRAM_ATTR wifiSnifferCb(void* buf, wifi_promiscuous_pkt_type_t type) {
    if (type == WIFI_PKT_MISC || !buf) return;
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

void IRAM_ATTR wifiChanAnalyzerCb(void* buf, wifi_promiscuous_pkt_type_t type) {
    if (!buf || type == WIFI_PKT_MISC) return;
    wifi_promiscuous_pkt_t* pkt = (wifi_promiscuous_pkt_t*)buf;
    uint8_t ch = pkt->rx_ctrl.channel;
    if (ch >= 1 && ch <= 13) {
        gChanPkts[ch]++;
        int8_t rssi = pkt->rx_ctrl.rssi;
        if (rssi > gChanPeakRssi[ch]) {
            gChanPeakRssi[ch] = rssi;
        }
    }
}

void ensureWifiStaStarted() {
    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(nullptr);
    WiFi.persistent(false);
    if (WiFi.getMode() == WIFI_MODE_AP || WiFi.getMode() == WIFI_MODE_APSTA) {
        WiFi.softAPdisconnect(true);
    }
    WiFi.mode(WIFI_STA);
    esp_wifi_start();
    esp_wifi_set_ps(WIFI_PS_NONE);
    WiFi.setTxPower(WIFI_POWER_19_5dBm);
    WiFi.disconnect(false, true);
    delay(50);
}

bool startCleanSoftAp(const String& ssid, const String& pass, int channel = 6, int maxConn = 4) {
    // Se algum modulo (Sniffer / Channel Analyzer) chamou esp_wifi_stop() ou ativou modo promiscuo,
    // um simples WiFi.mode(WIFI_AP) no Arduino-ESP32 nao religa o driver MAC/PHY e o AP nao emite beacons!
    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(nullptr);
    WiFi.persistent(false);
    WiFi.disconnect(true, true);
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    delay(80);

    WiFi.mode(WIFI_AP);
    esp_wifi_start();
    esp_wifi_set_ps(WIFI_PS_NONE);
    WiFi.setTxPower(WIFI_POWER_19_5dBm);
    delay(40);

    IPAddress localIp(192, 168, 4, 1);
    IPAddress gateway(192, 168, 4, 1);
    IPAddress subnet(255, 255, 255, 0);
    WiFi.softAPConfig(localIp, gateway, subnet);

    bool ok = false;
    if (pass.length() >= 8) {
        ok = WiFi.softAP(ssid.c_str(), pass.c_str(), channel, 0, maxConn);
    } else {
        ok = WiFi.softAP(ssid.c_str(), nullptr, channel, 0, maxConn);
    }
    delay(80);
    return ok;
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

bool loadSavedWifiPass(const String& targetSsid, String& outPass) {
    Preferences prefs;
    if (prefs.begin("wifi_sta", true)) {
        String lastSsid = prefs.getString("ssid", "");
        String lastPass = prefs.getString("pass", "");
        prefs.end();
        if (lastSsid == targetSsid && lastPass.length() > 0) {
            outPass = lastPass;
            return true;
        }
    }

    String content;
    if (StorageSD::isMounted() && StorageSD::readTextFile("/blacksh33p/wifi.txt", content, 512)) {
        String sdSsid, sdPass;
        int pos = 0;
        while (pos < (int)content.length()) {
            int nl = content.indexOf('\n', pos);
            if (nl < 0) nl = content.length();
            String line = content.substring(pos, nl);
            line.trim();
            if (line.startsWith("SSID:")) sdSsid = line.substring(5);
            else if (line.startsWith("PASS:")) sdPass = line.substring(5);
            pos = nl + 1;
        }
        sdSsid.trim();
        sdPass.trim();
        if (sdSsid == targetSsid && sdPass.length() > 0) {
            outPass = sdPass;
            return true;
        }
    }
    return false;
}

void saveWifiCreds(const String& ssid, const String& pass) {
    Preferences prefs;
    if (prefs.begin("wifi_sta", false)) {
        prefs.putString("ssid", ssid);
        prefs.putString("pass", pass);
        prefs.end();
    }
    if (StorageSD::isMounted()) {
        String txt = "SSID:" + ssid + "\nPASS:" + pass + "\n";
        StorageSD::writeFileBytes("/blacksh33p/wifi.txt", (const uint8_t*)txt.c_str(), txt.length(), false);
    }
}

// Teclado na tela operado pelo Encoder Rotativo (Girar: escolher tecla | OK: inserir | Back: apagar/cancelar)
bool promptPasswordRotary(const String& ssid, String& ioPassword) {
    static const char* kLower[] = {
        "a","b","c","d","e","f","g","h","i","j","k","l","m",
        "n","o","p","q","r","s","t","u","v","w","x","y","z",
        "0","1","2","3","4","5","6","7","8","9",
        "SPACE","Aa","#+=","DEL","OK"
    };
    static const char* kUpper[] = {
        "A","B","C","D","E","F","G","H","I","J","K","L","M",
        "N","O","P","Q","R","S","T","U","V","W","X","Y","Z",
        "0","1","2","3","4","5","6","7","8","9",
        "SPACE","Aa","#+=","DEL","OK"
    };
    static const char* kSym[] = {
        "!","@","#","$","%","^","&","*","(",")","-","_",
        "=","+","[","]","{","}",";",":","'","\"",",",".",
        "<",">","/","?","\\","|","~","`","0","1","2","3",
        "SPACE","Aa","abc","DEL","OK"
    };
    constexpr int kKeyCount = 41;
    constexpr int kCols = 11;

    int page = 0; // 0=lower, 1=upper, 2=sym
    int keyIdx = (ioPassword.length() > 0) ? (kKeyCount - 1) : 0; // se ja tem senha salva, foca em OK
    bool dirty = true;

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();

        if (ev == InputEvent::ComboLauncher) {
            PowerPmu::returnToLauncher();
        } else if (ev == InputEvent::Down) {
            keyIdx = (keyIdx + 1) % kKeyCount;
            dirty = true;
        } else if (ev == InputEvent::Up) {
            keyIdx = (keyIdx - 1 + kKeyCount) % kKeyCount;
            dirty = true;
        } else if (ev == InputEvent::Back) {
            if (ioPassword.length() > 0) {
                ioPassword.remove(ioPassword.length() - 1);
                dirty = true;
            } else {
                return false;
            }
        } else if (ev == InputEvent::Select) {
            const char** keys = (page == 0) ? kLower : ((page == 1) ? kUpper : kSym);
            String tok = keys[keyIdx];
            if (tok == "OK") {
                return true;
            } else if (tok == "DEL") {
                if (ioPassword.length() > 0) {
                    ioPassword.remove(ioPassword.length() - 1);
                }
            } else if (tok == "SPACE") {
                if (ioPassword.length() < 63) ioPassword += ' ';
            } else if (tok == "Aa") {
                page = (page == 1) ? 0 : 1;
            } else if (tok == "#+=") {
                page = 2;
            } else if (tok == "abc") {
                page = 0;
            } else {
                if (ioPassword.length() < 63) ioPassword += tok;
            }
            dirty = true;
        }

        if (dirty) {
            String title = "SENHA: " + ssid;
            DisplayUI::drawHeader(title.c_str());
            DisplayUI::drawFooter("Girar:Tecla OK:Add/OK", ioPassword.isEmpty() ? "Back: Cancelar" : "Back: Apagar");

            if (SpiBus::lock(200)) {
                auto& tft = DisplayUI::tft();
                tft.fillRect(0, bs_theme::kContentY, BS_TFT_WIDTH, bs_theme::kContentH, bs_theme::kBgBlack);

                // Caixa do texto digitado
                tft.fillRoundRect(8, bs_theme::kContentY + 1, BS_TFT_WIDTH - 16, 20, 3, bs_theme::kSurfaceDark);
                tft.drawRoundRect(8, bs_theme::kContentY + 1, BS_TFT_WIDTH - 16, 20, 3, bs_theme::kRedAccent);
                tft.setTextSize(1);
                tft.setTextColor(bs_theme::kTextPrimary, bs_theme::kSurfaceDark);
                tft.setCursor(14, bs_theme::kContentY + 7);
                String shown = ioPassword;
                if (shown.length() > 40) {
                    shown = "..." + shown.substring(shown.length() - 37);
                }
                tft.print(shown);
                int curX = 14 + shown.length() * 6;
                if (curX < BS_TFT_WIDTH - 16) {
                    tft.fillRect(curX, bs_theme::kContentY + 6, 5, 9, bs_theme::kRedBright);
                }

                // Grade de teclas (4 linhas)
                const char** keys = (page == 0) ? kLower : ((page == 1) ? kUpper : kSym);
                const int startY = bs_theme::kContentY + 25;
                for (int i = 0; i < kKeyCount; i++) {
                    bool sel = (i == keyIdx);
                    int row = 0, col = 0, kw = 26, kx = 0;
                    if (i < 36) {
                        row = i / kCols; // linhas 0..3 (33 nas 3 primeiras + 3 na quarta)
                        col = i % kCols;
                        kw = 26;
                        kx = 8 + col * 28;
                    } else {
                        // Linha 3: indices 33,34,35 ocupam cols 0..2 (x=8..92); especiais 36..40 ficam ao lado
                        row = 3;
                        int spIdx = i - 36; // 0..4: SPACE, Aa, #+=, DEL, OK
                        const int spX[] = {94, 140, 172, 210, 252};
                        const int spW[] = {42,  28,  34,  38,  58};
                        kx = spX[spIdx];
                        kw = spW[spIdx];
                    }
                    int ky = startY + row * 22;
                    uint16_t bg = sel ? bs_theme::kRedAccent : ((i == kKeyCount - 1) ? bs_theme::kCardGray : bs_theme::kSurfaceDark);
                    uint16_t border = sel ? bs_theme::kTextPrimary : ((i == kKeyCount - 1) ? bs_theme::kRedAccent : bs_theme::kBorderGray);

                    tft.fillRoundRect(kx, ky, kw, 19, 3, bg);
                    tft.drawRoundRect(kx, ky, kw, 19, 3, border);
                    tft.setTextColor(bs_theme::kTextPrimary, bg);
                    int tw = strlen(keys[i]) * 6;
                    int tx = kx + max(2, (kw - tw) / 2);
                    tft.setCursor(tx, ky + 6);
                    tft.print(keys[i]);
                }

                SpiBus::deselectAll();
                SpiBus::unlock();
            }
            dirty = false;
        }
        delay(12);
    }
}

void runConnectWifiSta() {
    ensureWifiStaStarted();

    while (true) {
        DisplayUI::drawToast("Buscando redes WiFi...", false, 150);
        int n = WiFi.scanNetworks(false, false);
        if (n <= 0) {
            WiFi.scanDelete();
            DisplayUI::drawToast("Nenhuma rede visivel!", true, 1300);
            return;
        }

        struct ApEntry {
            String ssid;
            int32_t rssi;
            int32_t ch;
            bool open;
        };
        std::vector<ApEntry> aps;
        for (int i = 0; i < n; i++) {
            String s = WiFi.SSID(i);
            if (s.isEmpty()) continue;
            // Evita duplicar mesmo SSID em multiplos BSSIDs (mantem o mais forte)
            bool exists = false;
            for (auto& e : aps) {
                if (e.ssid == s) {
                    if (WiFi.RSSI(i) > e.rssi) {
                        e.rssi = WiFi.RSSI(i);
                        e.ch = WiFi.channel(i);
                    }
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                aps.push_back({s, WiFi.RSSI(i), WiFi.channel(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
            }
        }
        WiFi.scanDelete();

        std::vector<String> listItems;
        for (const auto& ap : aps) {
            String lockTag = ap.open ? "[OPEN] " : "[WPA] ";
            listItems.push_back(lockTag + ap.ssid + " (" + String(ap.rssi) + "dBm ch" + String(ap.ch) + ")");
        }
        listItems.push_back("[Atualizar / Re-escanear]");

        int sel = 0;
        DisplayUI::drawListScreen("ESCOLHA O WIFI", listItems, sel, "Back: Sair");

        bool picked = false;
        while (!picked) {
            PowerPmu::feedWatchdog();
            InputEvent ev = InputEncoder::poll();
            if (ev == InputEvent::Back) return;
            if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
            if (ev == InputEvent::Down && sel + 1 < (int)listItems.size()) {
                sel++;
                DisplayUI::drawListScreen("ESCOLHA O WIFI", listItems, sel, "Back: Sair");
            } else if (ev == InputEvent::Up && sel > 0) {
                sel--;
                DisplayUI::drawListScreen("ESCOLHA O WIFI", listItems, sel, "Back: Sair");
            } else if (ev == InputEvent::Select) {
                picked = true;
            }
            delay(15);
        }

        if (sel == (int)aps.size()) {
            // Re-escanear
            continue;
        }

        const auto& chosen = aps[sel];
        String pass = "";
        if (!chosen.open) {
            loadSavedWifiPass(chosen.ssid, pass);
            if (!promptPasswordRotary(chosen.ssid, pass)) {
                // Cancelou teclado -> volta para lista de redes
                continue;
            }
        }

        DisplayUI::drawInfoBox("CONECTANDO WIFI...", {
            "SSID: " + chosen.ssid,
            chosen.open ? "Seguranca: Aberta" : ("Senha: " + String(pass.length()) + " caracteres"),
            "Aguardando DHCP (ate 15s)...",
            "Back: Cancelar tentativa"
        }, "Back: Cancelar");

        WiFi.disconnect(false, true);
        delay(50);
        if (chosen.open) {
            WiFi.begin(chosen.ssid.c_str());
        } else {
            WiFi.begin(chosen.ssid.c_str(), pass.c_str());
        }

        uint32_t start = millis();
        bool cancelled = false;
        while (WiFi.status() != WL_CONNECTED && (millis() - start) < 15000) {
            PowerPmu::feedWatchdog();
            InputEvent ev = InputEncoder::poll();
            if (ev == InputEvent::Back) {
                WiFi.disconnect(true);
                cancelled = true;
                break;
            }
            if (ev == InputEvent::ComboLauncher) {
                PowerPmu::returnToLauncher();
            }
            delay(150);
        }

        if (cancelled) {
            DisplayUI::drawToast("Conexao cancelada", false, 700);
            continue;
        }

        if (WiFi.status() == WL_CONNECTED) {
            if (!chosen.open) {
                saveWifiCreds(chosen.ssid, pass);
            }
            String ip = WiFi.localIP().toString();
            Logger::info("WIFI", "Conectado a " + chosen.ssid + " IP=" + ip);
            DisplayUI::drawInfoBox("WIFI CONECTADO!", {
                "SSID: " + chosen.ssid,
                "IP:   " + ip,
                "GW:   " + WiFi.gatewayIP().toString(),
                "RSSI: " + String(WiFi.RSSI()) + " dBm (Canal " + String(WiFi.channel()) + ")",
                "Credencial salva p/ reconexao"
            }, "Back: Concluir");
            while (true) {
                PowerPmu::feedWatchdog();
                InputEvent ev = InputEncoder::poll();
                if (ev == InputEvent::Back || ev == InputEvent::Select) break;
                if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
                delay(15);
            }
            return;
        } else {
            Logger::error("WIFI", "Falha ao conectar em " + chosen.ssid);
            DisplayUI::drawToast("Falha ao conectar! Verifique a senha", true, 1500);
        }
    }
}

void runStartAp() {
    const String ssid = "BlackSh33p-AP";
    const String pass = "blacksh33p1"; // minimo 8 chars p/ WPA2
    const int channel = 6;             // Canal 6: maxima compatibilidade iOS/Android

    DisplayUI::drawToast("Iniciando Access Point...", false, 150);
    if (!startCleanSoftAp(ssid, pass, channel, 4)) {
        Logger::error("WIFI", "Falha ao iniciar SoftAP");
        DisplayUI::drawToast("Falha ao iniciar AP", true, 1200);
        return;
    }
    Logger::info("WIFI", "AP iniciado: " + ssid + " ch=" + String(channel) + " IP=" + WiFi.softAPIP().toString());

    auto renderStatus = [&]() {
        DisplayUI::drawInfoBox("AP ATIVO", {
            "SSID:   " + ssid + " (Canal " + String(channel) + ")",
            "Senha:  " + pass,
            "IP:     " + WiFi.softAPIP().toString(),
            "MAC:    " + WiFi.softAPmacAddress(),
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

    ensureWifiStaStarted();
    wifi_promiscuous_filter_t filt = { .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA };
    esp_wifi_set_promiscuous_filter(&filt);
    esp_wifi_set_promiscuous_rx_cb(&wifiSnifferCb);
    esp_wifi_set_promiscuous(true);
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
            esp_wifi_set_promiscuous_rx_cb(nullptr);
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
    esp_wifi_set_promiscuous_rx_cb(nullptr);
    Logger::info("WIFI", "Sniffer encerrado: " + String(gSniffCaptured) + " pacotes, " +
                        String(eapolHits) + " EAPOL, salvo em " + path);
}

void runChannelAnalyzer() {
    constexpr int kChannels = 13;
    uint16_t apCount[kChannels] = {0};
    int8_t   apBestRssi[kChannels];
    uint32_t pktRate[kChannels] = {0};
    for (int i = 0; i < kChannels; i++) apBestRssi[i] = -100;

    DisplayUI::clear();
    DisplayUI::drawHeader("WIFI CHANNEL ANALYZER");
    DisplayUI::drawFooter("Girar: Canal | OK: Scan APs", "Back: Sair");

    auto refreshActiveScan = [&]() {
        esp_wifi_set_promiscuous(false);
        esp_wifi_set_promiscuous_rx_cb(nullptr);
        ensureWifiStaStarted();

        if (SpiBus::lock(150)) {
            auto& tft = DisplayUI::tft();
            tft.setTextSize(1);
            tft.setTextColor(bs_theme::kRedAccent, bs_theme::kBgBlack);
            tft.setCursor(14, bs_theme::kContentY + 4);
            tft.print("Escaneando APs nos canais 1-13...       ");
            SpiBus::deselectAll();
            SpiBus::unlock();
        }

        int n = WiFi.scanNetworks(false, true, false, 120);
        for (int i = 0; i < kChannels; i++) {
            apCount[i] = 0;
            apBestRssi[i] = -100;
        }
        if (n > 0) {
            for (int i = 0; i < n; i++) {
                int ch = WiFi.channel(i);
                int32_t rssi = WiFi.RSSI(i);
                if (ch >= 1 && ch <= kChannels) {
                    apCount[ch - 1]++;
                    if (rssi > apBestRssi[ch - 1]) {
                        apBestRssi[ch - 1] = (int8_t)rssi;
                    }
                }
            }
        }
        WiFi.scanDelete();

        // Liga captura promiscua dedicada (sem limite de 8 slots) para medir trafego real em tempo real
        wifi_promiscuous_filter_t filt = { .filter_mask = WIFI_PROMIS_FILTER_MASK_ALL };
        esp_wifi_set_promiscuous_filter(&filt);
        esp_wifi_set_promiscuous_rx_cb(&wifiChanAnalyzerCb);
        esp_wifi_set_promiscuous(true);
    };

    refreshActiveScan();

    int selCh = 1; // Canal selecionado no cursor (1..13)
    int sweepCh = 1;
    uint32_t lastHopMs = millis();
    gChanPkts[sweepCh] = 0;
    gChanPeakRssi[sweepCh] = -100;
    esp_wifi_set_channel(sweepCh, WIFI_SECOND_CHAN_NONE);
    bool dirty = true;
    uint32_t lastAutoScanMs = millis();

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) {
            esp_wifi_set_promiscuous(false);
            esp_wifi_set_promiscuous_rx_cb(nullptr);
            PowerPmu::returnToLauncher();
        }
        if (ev == InputEvent::Down && selCh < kChannels) {
            selCh++;
            dirty = true;
        } else if (ev == InputEvent::Up && selCh > 1) {
            selCh--;
            dirty = true;
        } else if (ev == InputEvent::Select) {
            refreshActiveScan();
            lastAutoScanMs = millis();
            lastHopMs = millis();
            gChanPkts[sweepCh] = 0;
            esp_wifi_set_channel(sweepCh, WIFI_SECOND_CHAN_NONE);
            dirty = true;
        }

        // Varredura nao-bloqueante (45 ms por canal -> ciclo completo de 13 canais em ~585 ms)
        uint32_t now = millis();
        if (now - lastHopMs >= 45) {
            uint32_t hits = gChanPkts[sweepCh];
            int8_t peak = gChanPeakRssi[sweepCh];
            pktRate[sweepCh - 1] = (pktRate[sweepCh - 1] + hits * 2) / 3;
            if (peak > apBestRssi[sweepCh - 1]) {
                apBestRssi[sweepCh - 1] = peak;
            }

            sweepCh = (sweepCh % kChannels) + 1;
            gChanPkts[sweepCh] = 0;
            gChanPeakRssi[sweepCh] = -100;
            esp_wifi_set_channel(sweepCh, WIFI_SECOND_CHAN_NONE);
            lastHopMs = now;
            if (sweepCh == 1 || (sweepCh & 3) == 0) {
                dirty = true;
            }
        }

        // Atualiza contagem de APs automaticamente a cada 12s sem travar navegacao
        if (now - lastAutoScanMs >= 12000) {
            refreshActiveScan();
            lastAutoScanMs = millis();
            lastHopMs = millis();
            dirty = true;
        }

        if (dirty && SpiBus::lock(150)) {
            auto& tft = DisplayUI::tft();
            tft.fillRect(6, bs_theme::kContentY, BS_TFT_WIDTH - 12, bs_theme::kContentH, bs_theme::kBgBlack);

            // Linha de resumo do canal selecionado
            tft.setTextSize(1);
            tft.setTextColor(bs_theme::kTextPrimary, bs_theme::kBgBlack);
            tft.setCursor(10, bs_theme::kContentY + 2);
            int idx = selCh - 1;
            if (apBestRssi[idx] > -100 || apCount[idx] > 0 || pktRate[idx] > 0) {
                tft.printf("CH %2d | APs:%2u | RSSI:%4ddBm | Pkts:%3lu",
                           selCh, apCount[idx], (int)apBestRssi[idx], (unsigned long)pktRate[idx]);
            } else {
                tft.printf("CH %2d | Livre (0 APs / sem trafego)", selCh);
            }

            // Barras de ocupacao (combina APs + RSSI + taxa de pacotes em tempo real)
            const int baseLineY = bs_theme::kContentY + 98;
            const int maxBarH = 76;
            for (int ch = 1; ch <= kChannels; ch++) {
                int cIdx = ch - 1;
                int x = 14 + cIdx * 23;

                int score = apCount[cIdx] * 18 + (int)min((uint32_t)120, pktRate[cIdx] * 4);
                if (apBestRssi[cIdx] > -100) {
                    int rssiBoost = constrain((int)apBestRssi[cIdx] + 95, 0, 55);
                    score += rssiBoost;
                }
                score = constrain(score, 0, 100);
                int h = (score == 0) ? 2 : map(score, 1, 100, 8, maxBarH);

                uint16_t col = bs_theme::kCardGray;
                if (score >= 65) col = bs_theme::kRedBright;
                else if (score >= 20) col = bs_theme::kRedAccent;
                else if (score > 0) col = bs_theme::kStatusWarn;

                tft.fillRect(x, baseLineY - h, 17, h, col);
                if (ch == selCh) {
                    tft.drawRect(x - 2, baseLineY - maxBarH - 2, 21, maxBarH + 4, bs_theme::kTextPrimary);
                }

                // Numero do canal abaixo da barra
                tft.setTextColor(ch == selCh ? bs_theme::kRedBright : bs_theme::kTextMuted, bs_theme::kBgBlack);
                tft.setCursor(ch < 10 ? (x + 5) : (x + 2), baseLineY + 4);
                tft.print(ch);
            }

            SpiBus::deselectAll();
            SpiBus::unlock();
            dirty = false;
        }
        delay(10);
    }

    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(nullptr);
}
} // namespace

void WifiTools::runMenu() {
    const std::vector<String> items = {
        "Conectar WiFi (Scan & Senha)",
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
