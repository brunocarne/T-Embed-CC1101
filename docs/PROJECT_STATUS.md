# Black Sh33p Firmware — Relatório de Progresso e Validação em Hardware

- **Projeto:** `c:\Git\playba\black-sh33p`
- **Hardware:** LilyGO T-Embed CC1101 **Plus** (`ESP32-S3`, 16 MB Flash, 8 MB OPI PSRAM, `CC1101`, `nRF24L01`, `PN532`, `IR`, `ST7789`, `BQ25896 + BQ27220`)
- **Bootloader Alvo:** `loznoc/dualboot` (imagem App-only `0xE9`)
- **Versão Atual:** `v0.1.2-beta` (27/12/2026)

---

## 1. O Que Foi Construído

### Estrutura Modular (`src/`)
- **Configuração (`src/config/`):**
  - `board_pins.h`: mapa completo e verificado de pinos da versão **T-Embed CC1101 Plus** (incluindo `nRF24` integrado em `CS=44, CE=43`).
  - `theme.h`: paleta visual **Dark Stealth** em RGB565 (Preto `#08080A`, Cinza `#181C18` / `#282C28`, Vermelho `#DC1420` / `#FF0000`).
- **Camada de Hardware / HAL (`src/hal/`):**
  - `spi_bus.h/.cpp`: mutex recursivo FreeRTOS (`SpiBus::lock/unlock`) compartilhando a instância **`HSPI`** do display (`TFT_eSPI::getSPIinstance()`) entre `ST7789`, `SD Card`, `CC1101` e `nRF24L01`, com `deselectAll()` (`CS` em `HIGH` e `NRF24_CE` em `LOW`) a cada transação.
  - `power_pmu.h/.cpp`: inicialização do `BQ25896` + `BQ27220` (% e mV da bateria), Watchdog de `12s`, **Power Off seguro** (deep sleep com wake no botão **Back `GPIO 6`**, sem `BATFET_DIS`, religando na bateria sem precisar de cabo USB) e retorno ao **Dualboot Launcher** via `DEEPSLEEP_RESET` (`15 ms`).
  - `input_encoder.h/.cpp`: leitura por interrupção do encoder rotativo (`GPIO 4/5`), botão `OK` (`GPIO 0`), `Back` (`GPIO 6`) e atalho de emergência `Encoder + Back` por `3s`.
  - `storage_sd.h/.cpp`: mount automático com fallback `10 -> 4 -> 1 MHz`, criação de diretórios padrão (`/subghz`, `/infrared`, `/rfid`, `/BruceRFID`, `/blacksh33p/logs`), navegador recursivo de pastas/subpastas e **Modo USB Pendrive (`USBMSC` / TinyUSB)** para expor o SD diretamente no Windows.
  - `logger.h/.cpp`: buffer circular em RAM (consultável na própria tela) + gravação automática em `/blacksh33p/logs/blacksh33p.log`.
- **Interface Gráfica (`src/ui/`):**
  - `display_ui.h/.cpp`: splash screen, barra superior com status em tempo real (`SD`, `BLE`, `% bateria`), cards de menu roláveis, listas e leitor de arquivos texto na tela `320x170`.
- **Módulos Funcionais (`src/modules/`):**
  - `subghz/subghz_br.*`: controle da chave de antena de 3 bandas (`SW1=47, SW0=48`), analisador gráfico de RSSI (`315 / 433.92 / 868 MHz`), decodificador `433.92 MHz` para protocolos comuns no Brasil (**HT6P20B**, **EV1527/PT2262** e identificação **KeeLoq**) com filtro de squelch RSSI (`> -78 dBm`) e leitor de arquivos `.sub`.
  - `nrf24/nrf24_tools.*`: inicialização com override de protocolo SPI do RadioLib 7.8 (`Module::BITS_0`), scanner gráfico de espectro `2.4 GHz` (`126` canais, `2400–2525 MHz`) e diagnóstico de hardware.
  - `ir/ir_br.*`: receptor/decodificador IR estático (`GPIO 1`), transmissor de presets rápidos para TVs e ar-condicionado populares no Brasil (`GPIO 2`) e leitor de arquivos `.ir`.
  - `ble/ble_iphone.*`: servidor BLE GATT (`BlackSh33p-BLE`, serviço Nordic UART `6E400001-...`) para listar, enviar e baixar arquivos do SD pelo **iPhone** (Bluefy / WebBLE / nRF Connect), mais scanner BLE passivo.
  - `chameleon/chameleon_ultra.*`: cliente BLE GATT com protocolo binário oficial (`SOF 0x11` + `LRC`) preparado para o **Chameleon Ultra v3** (leitura `125 kHz EM410x` salvando `.rfid` no SD e gravação em `T5577`).

---

## 2. O Que Já Funcionou (Comprovado em Hardware Real via Log)

Evidências registradas pelo próprio aparelho em `D:\blacksh33p\logs\blacksh33p.log` durante o teste da `v0.1.1-beta`:

| Subsistema | Status Real | Evidência Verificada no Log / Teste |
| :--- | :--- | :--- |
| **Boot & Watchdog** | Funcionando | Boot completo em `~1.1s` sem travamentos |
| **Display `ST7789` + Encoder** | Funcionando | `[TFT] ST7789 HSPI inicializado e vinculado ao SpiBus` (`0.94s`), menus e navegação estáveis |
| **Cartão SD Interno (`HSPI`)** | Funcionando | `[SD] SD montado @ 10 MHz (32756 MB)` + leitura/escrita real de logs no cartão |
| **Rádio `CC1101` Sub-GHz** | Funcionando | `[CC1101] CC1101 pronto em 433.92 MHz / 868.00 MHz / 315.00 MHz (OOK Async)` |
| **Rádio `nRF24L01` (Plus)** | Funcionando | `[NRF24] nRF24L01 Plus inicializado com sucesso (HSPI)` |
| **Infravermelho (`IR`)** | Funcionando | `[IR] TX Preset: Samsung TV Power` e retorno ao menu sem reboot |
| **Power Off (`BQ25896`)** | Funcionando | `[PWR] Entrando em Power Off (deep sleep EXT0 GPIO 6)` |
| **Sistema de Logs (`SD + Tela`)** | Funcionando | Arquivo `blacksh33p.log` gravado e preservado entre múltiplos ciclos de boot |

---

## 3. Problemas Corrigidos ao Longo das Versões

1. **Conflito `FSPI` vs `HSPI` (`v0.1.0` -> `v0.1.1`):**
   - *Problema:* `SD`, `CC1101` e `nRF24` falhavam enquanto a tela funcionava, pois o `TFT_eSPI` (`Setup214`) movia os pinos `11/10/9` para o controlador `HSPI`, desconectando o `SPI` padrão (`FSPI`).
   - *Solução:* vinculada a instância `HSPI` do `TFT_eSPI` ao `SpiBus` com `-DSUPPORT_TRANSACTIONS=1` — validado com sucesso no log real.
2. **Override SPI do `nRF24` no RadioLib 7.8 (`v0.1.1`):**
   - *Solução:* configurado `spiConfig.widths[RADIOLIB_MODULE_SPI_WIDTH_STATUS] = Module::BITS_0` antes de `nrf->begin()` — validado com sucesso no log real.
3. **Crash ao sair do Scanner IR (`v0.1.0` -> `v0.1.1`):**
   - *Solução:* `IRrecv` movido de variável local na pilha para instância estática, evitando falha no destrutor `~IRrecv()` no ESP32-S3 — validado sem reboots.
4. **Retorno ao Dualboot Launcher (`v0.1.1` -> `v0.1.2`):**
   - *Problema:* `ESP.restart()` (`SW_CPU_RESET`) apenas reiniciava o Black Sh33p, pois o bootloader `loznoc/dualboot` só redireciona para a partição `TEST` do Launcher em `DEEPSLEEP_RESET`.
   - *Solução implementada na `v0.1.2-beta`:* deep-sleep com timer de `15 ms` (`esp_sleep_enable_timer_wakeup(15000ULL)`).
5. **Montar SD no Windows via Cabo USB (`v0.1.1` -> `v0.1.2`):**
   - *Problema:* a opção anterior montava o sistema FAT apenas dentro do ESP32, sem expor o disco ao PC.
   - *Solução implementada na `v0.1.2-beta`:* adicionada tela **Modo USB Pendrive (Montar no PC)** usando `USBMSC` (`TinyUSB` + `SD.readRAW` / `SD.writeRAW`).
6. **Ruído térmico no Decoder OOK (`v0.1.1` -> `v0.1.2`):**
   - *Problema:* em modo OOK assíncrono sem portadora, o `CC1101` gerava pulsos de ruído térmico a cada `~130 ms`.
   - *Solução implementada na `v0.1.2-beta`:* adicionado filtro de squelch RSSI (`> -78.0 dBm`) antes de registrar captura.
7. **Correções anotadas para o próximo build (`v0.1.9-beta`, ainda não compiladas):**
   - **WiFi Channel Analyzer (`src/modules/wifi/wifi_tools.cpp`):** corrigido o bug das barras zeradas (faltava `esp_wifi_start()` antes do modo promíscuo e o buffer antigo de `8` slots travava a contagem). Agora combina `WiFi.scanNetworks()` ativo (APs + melhor RSSI por canal) com callback promíscuo dedicado (`wifiChanAnalyzerCb` sem limite de slots), varredura não-bloqueante (`45 ms`/canal), números `1..13` abaixo das barras e seletor por encoder mostrando `CH | APs | RSSI | Pkts`.
   - **Conectar WiFi STA interativo (`src/modules/wifi/wifi_tools.cpp`):** removida a exigência de criar `/blacksh33p/wifi.txt` manualmente. Agora escaneia e lista os WiFis visíveis (`[WPA]`/`[OPEN]`, RSSI e canal), abre teclado virtual na tela operado pelo encoder rotativo (`a-z`, `A-Z`, `0-9`, símbolos, `SPACE`, `DEL`, `OK`) e salva a credencial conectada em NVS (`Preferences`) + SD para reconexão rápida.
   - **SoftAP invisível no iPhone/PC (`src/modules/wifi/wifi_tools.cpp` e `src/modules/wifiatk/wifi_attacks.cpp`):** corrigido o bug em que `esp_wifi_stop()` chamado ao sair do Channel Analyzer / RAW Sniffer desligava o PHY/MAC interno sem atualizar o estado do wrapper `WiFi`, fazendo `WiFi.softAP()` retornar `192.168.4.1` sem transmitir beacons RF. Removidos `esp_wifi_stop()` diretos e criado `startCleanSoftAp()` com ciclo completo (`promiscuous off -> WIFI_OFF -> WIFI_AP -> esp_wifi_start() -> WIFI_PS_NONE -> 19.5 dBm -> Canal 6 -> SSID visível`).

---

## 4. Pendente de Validação Prática

- Testar na `v0.1.2-beta` o retorno imediato ao **Dualboot Launcher** e o **Modo USB Pendrive** no Windows.
- Testar transferência de arquivos via **BLE no iPhone** (app Bluefy ou nRF Connect conectando em `BlackSh33p-BLE`).
- Testar leitura `125 kHz EM410x` e gravação `T5577` assim que o **Chameleon Ultra v3** chegar.
- Evoluções futuras legítimas sugeridas: módulo `PN532` (13.56 MHz / diagnóstico MIFARE & perfil Bambu Lab) integrado nativamente na UI do Black Sh33p.

---

## 5. Histórico de Binários Gerados (`releases/`)

| Versão | Arquivo | Tamanho | SHA-256 |
| :--- | :--- | :--- | :--- |
| `v0.1.0-beta` | `releases/BlackSh33p-v0.1.0-beta.bin` | `795.760` B | `A0C9AC7CC17D293218CCBC5CDC2070EDAD9BB6FA0EAE571A580D70E71FA5DE00` |
| `v0.1.1-beta` | `releases/BlackSh33p-v0.1.1-beta.bin` | `807.888` B | `04A2C541D81599E532B3ADD903BADB0D14EEB55547985C46C586E72454912745` |
| `v0.1.2-beta` | `releases/BlackSh33p-v0.1.2-beta.bin` | `842.256` B | `1C6A6C05032F394F7BB02F7EF5F3A5733014D0E4328B9646C82E1509A2611F57` |
| `v0.1.7-beta` | `releases/BlackSh33p-v0.1.7-beta.bin` | `1.295.024` B | `CA4F0A74FBEFBA11C6167E2FA1C3B9476787E869C8D923FE41C21E199925FD94` |
| **`v0.1.8-beta`** | **`releases/BlackSh33p-v0.1.8-beta.bin`** | **`1.296.784` B** | **`3EB00949005EA0B39982843DDE04419F0952E1B2AA109D38E4AC4C87519C9000`** |

### Comando de Compilação (PlatformIO Windows)
```powershell
$env:GIT_CONFIG_COUNT='1'
$env:GIT_CONFIG_KEY_0='core.longpaths'
$env:GIT_CONFIG_VALUE_0='true'
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -d "c:\Git\playba\black-sh33p" -e black_sh33p -j 4
```
