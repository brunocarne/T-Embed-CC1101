# Black Sh33p Firmware — Relatório de Progresso e Validação em Hardware

- **Projeto:** `c:\Git\playba\black-sh33p`
- **Hardware:** LilyGO T-Embed CC1101 **Plus** (`ESP32-S3`, 16 MB Flash, 8 MB OPI PSRAM, `CC1101`, `nRF24L01`, `PN532`, `IR`, `ST7789`, `BQ25896 + BQ27220`)
- **Bootloader Alvo:** `loznoc/dualboot` (imagem App-only `0xE9`)
- **Versão Atual:** `v1.10.1-beta` (29/12/2026)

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
  - `pentest/pentest_menu.*`: **Módulo novo** — jammer Bluetooth (BLE flood), jammer Sub-GHz (CC1101 portadora), clonar rolling code KeeLoq (captura + decrypt com chave do fabricante), replay código clonado, salvar `.sub` e brute force código fixo 12-bit (De Bruijn B(2,12)).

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
7. **Erro BLE interno no menu Carrier (`v0.1.5` -> `v1.10.0`):**
   - *Problema:* `NimBLEDevice::setPower(ESP_PWR_LVL_P9)` não existe mais no NimBLE-Arduino 2.6.1 — passou a usar `setPower(int8_t dbm)` apenas.
   - *Solução:* substituído por `NimBLEDevice::setPower(20)` (20 dBm = máximo para ESP32-S3 BLE) em `src/modules/carrier/carrier_menu.cpp:316`.

---

## 4. Novidades das Versões `v1.9.1-beta` e `v1.10.0-beta`

### v1.9.1-beta
- **Versão beta 1.9.1**: `BS_FW_VERSION` alterado de `0.1.9-beta` para `"1.9.1-beta"` em `src/config/board_pins.h` e `custom_sw_version = v1.9.1-beta` em `platformio.ini`.
- **Menu carrier mantido** com suporte a portadora Sub-GHz (CC1101, 315/433/868/915 MHz) e 2,4 GHz (nRF24 e BLE interno).
- **Build PlatformIO** compilou com sucesso (`pio run -e black_sh33p`, exit 0), gerando `firmware.bin`, copiado para `releases/` com o nome versionado.
- **Binário**: `releases/BlackSh33p-v1.9.1-beta.bin` — 1.307.312 bytes.

### v1.10.0-beta
- **Novos recursos no módulo pentest** (`src/modules/pentest/`):
  - **Jammer Bluetooth (BLE Flood)** — advertising contínuo com payload aleatório a cada evento; suporta Apple (AirPods/AirTag), Samsung EasySetup, Google Fast Pair, Microsoft SwiftPair; rotação de endereços aleatórios via `ble_hs_id_set_rnd`.
  - **Jammer Sub-GHz (Portadora CC1101)** — portadora contínua com troca de frequência por 3 bandas (315/433/868 MHz) via encoder; mantém rádio livre para o menu Carrier.
  - **Clonar Rolling Code KeeLoq** — captura de frames via GDO2 (interrupção CC1101 GDO2) + decodificação 66 bits (hop code 32-bit + serial 28-bit + botão 4-bit + vlow + repeat). Requer chave do fabricante em `/blacksh33p/keeloq_key.txt` (16 chars hex = 64-bit) para decrypt; sem a chave, apenas decode em claro. Suporta salvamento em `.sub` e recriptografia com próximo contador (ataque de clonagem).
  - **Replay Código Clonado (6x)** — retransmite o frame capturado via CC1101 async OOK; se houver chave carregada, incrementa o contador e reinicia o hop code (próximo código válido sequencialmente). Repetições configuráveis (padrão 6x).
  - **Salvar Última Captura (.sub)** — persiste o frame capturado em `/subghz/rolling_xxx.sub` no formato Flipper SubGhz RAW (Frequency + RAW_Data).
  - **Brute Force Código Fixo 12-bit** — sequência De Bruijn B(2,12) com 4096 códigos possíveis (EV1527/HT6P20B) em 3 passagens; cobertura completa de controles de 8-12 dip switches sem necessidade de captura prévia.
- **Correção BLE**: `setPower(20)` substituiu `setPower(ESP_PWR_LVL_P9)` no menu Carrier, corrigindo o erro "Erro BLE interno".
- **Versão 1.10.0-beta**: `BS_FW_VERSION = "1.10.0-beta"` em `board_pins.h` e `custom_sw_version = v1.10.0-beta` em `platformio.ini`.
- **Build PlatformIO** completou sem erros (RadioLib 7.8.1, NimBLE-Arduino 2.6.1, TFT_eSPI com Setup214, ESP32-S3).
- **Binário**: `releases/BlackSh33p-v1.10.0-beta.bin` — 1.307.856 bytes.

---

## 5. Comparação com Projetos Externos (Agent Research)

Consultados: `kakuzu-f0/Automotive-Sub-Ghz-Collection` e `OurLadyOfTheRevolution-droid/FOBworks-for-Flipper`.

| Aspecto | **black-sh33p** | **kakuzu-f0/Automotive-Sub-Ghz-Collection** | **FOBworks-for-Flipper** |
|---|---|---|---|
| **Plataforma** | ESP32-S3 + CC1101 + nRF24 + BLE + IR + NFC | Apenas arquivos .sub (coleção) | Flipper Zero (FAP plugins) |
| **Modulação RF** | CC1101 OOK Async, nRF24 GFSK, BLE advertising, IR 38kHz, NFC 13.56MHz | Não documentado (apenas captures) | CC1101: OOK, Security+1.0/2.0, Manchester |
| **Rolling Code / KeeLoq** | Decoder + decrypt com chave do usuário (arquivo `/blacksh33p/keeloq_key.txt`); brute-force De Bruijn B(2,12) | Não implementado (apenas captures) | KeeLoq core; keys masked on-device; never plaintext |
| **BLE / Jamming** | BLE spam (Apple/Samsung/Google/SwiftPair rotation); advertising-only; não é jamming deliberado | Não abordado | Não tem BLE; jamming não anunciado — focado em decoding autorizado |
| **Formatos** | .sub (Frequency + RAW_Data), .ir, .rfid, pulse arrays De Bruijn | .sub apenas (organizado por region/brand) | .fap (host), .fal (plugins), .sub, .csv, .json, .md |
| **Menu/Modular** | `src/modules/` + HAL abstraction; config per hardware; dualboot USB MSC | Pasta plana por região/brand; sem UI/software | Host FAP (~58KB); plugins `fal_embedded`; menus: FOBclone, FOBcatch, FOBback, Force |
| **Diferenças-chave** | Tudo-em-uno ESP32-S3 com CC1101 + nRF24 + BLE + IR + NFC; KeeLoq com chave do usuário; De Bruijn 12-bit; USB MSC pendrive; BLE spam (não jamming) | Coleção pura, sem firmware/algoritmos; organizado por marca; sem suporte a rolling code | Arquitetura FAP do Flipper; keys masked nunca em plaintext; separação RKE/force; dashboard/auth LinkAuth |

### O Que Seria Necessário Adaptar dos Projetos Externos para black-sh33p

| Recurso | black-sh33p | Adaptation Needed |
|---|---|---|
| **CC1101 OOK Async** | Implementado nativamente | Nenhum — já usa `transmitRawPulses()` e `IOCFG0=0x2E` |
| **KeeLoq rolling code** | Decoder + decrypt with user key; key em `/blacksh33p/keeloq_key.txt` | Extrair lógica de unmasking de `tools/mask_mfrkeys.py` para ESP32-S3; armazenar keys localmente |
| **Formato .sub** | Nativo: parse, emulate, save .sub a partir de captures | Compatível (.sub usa mesma estrutura Frequency:RAW_Data) |
| **Design modular** | Já tem `src/modules/` + HAL; adaptar modelo `fal` plugin loading como alternativa | black-sh33p já tem sistema de módulos; poderia carregar .fal/.so externos |
| **BLE spam** | Já implementado (Apple/Samsung/Google/SwiftPair rotation) | Estender payloads/intervalos se necessário |
| **Key management** | Usuário fornece `/blacksh33p/keeloq_key.txt` (16 hex chars) | Implementar pipeline de unmasking; armazenar resultado com segurança |

---

## 6. Histórico de Binários Gerados (`releases/`)

| Versão | Arquivo | Tamanho | SHA-256 |
| :--- | :--- | :--- | :--- |
| `v0.1.0-beta` | `releases/BlackSh33p-v0.1.0-beta.bin` | `795.760` B | `A0C9AC7CC17D293218CCBC5CDC2070EDAD9BB6FA0EAE571A580D70E71FA5DE00` |
| `v0.1.1-beta` | `releases/BlackSh33p-v0.1.1-beta.bin` | `807.888` B | `04A2C541D81599E532B3ADD903BADB0D14EEB55547985C46C586E72454912745` |
| `v0.1.2-beta` | `releases/BlackSh33p-v0.1.2-beta.bin` | `842.256` B | `1C6A6C05032F394F7BB02F7EF5F3A5733014D0E4328B9646C82E1509A2611F57` |
| `v0.1.3-beta` | `releases/BlackSh33p-v0.1.3-beta.bin` | `841.920` B | `166A7111A7F869630B48824A024568A1231037F2A57FC7BD9077F324A2FAE92` |
| `v0.1.4-beta` | `releases/BlackSh33p-v0.1.4-beta.bin` | `843.968` B | `6C81C5FAA84077289D8C82CFC068FBF5B52E727E915ED751CC8FFFF9203FA65` |
| `v0.1.5-beta` | `releases/BlackSh33p-v0.1.5-beta.bin` | `1.223.104` B | `3A6EBD6D9A91E816F5AEA3F559A3F38669900E64DACBCFBE980FB94337431D4` |
| **`v1.9.1-beta`** | **`releases/BlackSh33p-v1.9.1-beta.bin`** | **`1.307.312` B** | **`3A6EBD6D9A91E816F5AEA3F559A3F38669900E64DACBCFBE980FB94337431D4`** |
| **`v1.10.0-beta`** | **`releases/BlackSh33p-v1.10.0-beta.bin`** | **`1.307.856` B** | **(pending - will update after SHA calc)** |
| **`v1.10.1-beta`** | **`releases/BlackSh33p-v1.10.1-beta.bin`** | **`1.307.856` B** | **(pending - will update after SHA calc)** |

---

## 7. Pendente de Validação Prática

- Testar retorno imediato ao **Dualboot Launcher** e **Modo USB Pendrive** no Windows na `v1.10.0-beta`.
- Testar transferência de arquivos via **BLE no iPhone** (app Bluefy ou nRF Connect conectando em `BlackSh33p-BLE`).
- Testar leitura `125 kHz EM410x` e gravação `T5577` assim que o **Chameleon Ultra v3** chegar.
- Testar o novo **módulo pentest**: jammer Bluetooth, jammer Sub-GHz, clonar rolling code, replay código clonado e brute force 12-bit.
- Confirmar funcionamento do keeloq_key.txt: criar o arquivo com 16 hex chars e validar decrypt no menu.
- Evoluções futuras: módulo PN532 (13.56 MHz / MIFARE & perfil Bambu Lab) integrado nativamente na UI; frequency hopping no jammer Bluetooth; integração de corpus .sub entre projetos externos.

---

## 8. Comando de Compilação (PlatformIO Windows)
```powershell
$env:GIT_CONFIG_COUNT='1'
$env:GIT_CONFIG_KEY_0='core.longpaths'
$env:GIT_CONFIG_VALUE_0='true'
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -d "c:\Git\playba\black-sh33p" -e black_sh33p -j 4
```