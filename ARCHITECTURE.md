# Black Sh33p — Arquitetura & Memória do Projeto

- **Nome:** Black Sh33p Firmware (`v0.1.2-beta`)
- **Hardware Alvo:** LilyGO T-Embed CC1101 **Plus** (ESP32-S3, 16 MB Flash, 8 MB OPI PSRAM)
- **Identidade Visual:** Dark Stealth — Preto (`#0B0B0D`), Cinza (`#1E1F24` / `#9CA3AF`), Vermelho (`#DC2626` / `#EF4444`)
- **Logs Persistentes:** `/blacksh33p/logs/blacksh33p.log` no cartão SD + buffer circular em RAM visível na tela (`Sistema & Power -> Ver Logs` / `Cartao SD -> Ver Logs`).
- **USB Mass Storage (`USBMSC`):** `Cartao SD & Logs -> Modo USB Pendrive (Montar no PC)` expõe o SD diretamente como disco USB no Windows (`SD.readRAW` / `SD.writeRAW` via TinyUSB).
- **Retorno ao Dualboot (`loznoc/dualboot`):** usa `esp_sleep_enable_timer_wakeup(15000ULL)` + `esp_deep_sleep_start()` (`DEEPSLEEP_RESET`), pois `ESP.restart()` (`SW_CPU_RESET`) mantém a partição OTA atual no `loznoc/dualboot`.

## Mapa de Pinos Verificado (`examples/utilities.h`)
- **SPI Compartilhado (`HSPI` via `TFT_eSPI::getSPIinstance()` em `SCK=11, MOSI=9, MISO=10`)**:
  - `TFT ST7789 (170x320)`: `CS=41, DC=16, BL=21, RST=-1` (`#define USE_HSPI_PORT`, `-DSUPPORT_TRANSACTIONS=1`)
  - `SD Card`: `CS=13` (fallback automático `10 MHz -> 4 MHz -> 1 MHz`)
  - `CC1101 (Sub-GHz)`: `CS=12, GDO0=3, GDO2=38, SW0=48, SW1=47`
  - `nRF24L01 (2.4 GHz Plus)`: `CS=44, CE=43, IRQ=-1`
- **I2C Compartilhado (`SDA=8, SCL=18`)**:
  - `PN532 (NFC 13.56 MHz)`: `0x24` (`RST=45, IRQ=17`)
  - `BQ27220 (Fuel Gauge)`: `0x55`
  - `BQ25896 (PMU / Power Off)`: `0x6B`, `BOARD_PWR_EN=15`
- **Controles, IR e LEDs**:
  - `Encoder`: `INA=4, INB=5, KEY=0`
  - `Back / Wake`: `GPIO 6` (`EXT0` wake de deep sleep sem USB)
  - `IR`: `TX=2, RX=1`
  - `WS2812`: `GPIO 14` (`8 LEDs`)

## Causas-Raiz Resolvidas na `v0.1.1-beta`
1. **Conflito `FSPI` vs `HSPI` (`SD`, `CC1101` e `nRF24` falhando juntos):**
   - `Setup214_LilyGo_T_Embed_PN532.h` define `#define USE_HSPI_PORT`. Quando `TFT_eSPI::init()` rodava, ele mapeava os pinos `11/10/9` para o periférico `HSPI`, desconectando o `SPI` global (`FSPI`).
   - **Correção:** `DisplayUI::begin()` agora roda antes do `SD` e vincula `screen.getSPIinstance()` (`HSPI`) ao `SpiBus::bindSharedSpi()`, com `-DSUPPORT_TRANSACTIONS=1` e `SpiBus::deselectAll()` após cada frame.
2. **Chave de Antena `CC1101` (`SW1=47, SW0=48`) e OOK Async (`GDO2=38`):**
   - No T-Embed CC1101, `SW1/SW0` selecionam o filtro de banda (`315 MHz = H/L`, `433.92 MHz = H/H`, `868 MHz = L/H`), não `RX/TX`. Removido `setRfSwitchPins()` incorreto e aplicados os registradores OOK Async oficiais (`MDMCFG2`, `IOCFG0/2=0x0D`, `PKTCTRL0=0x32`).
3. **Protocolo SPI do `nRF24` no RadioLib 7.8.1:**
   - Adicionado `spiConfig.widths[RADIOLIB_MODULE_SPI_WIDTH_STATUS] = Module::BITS_0` e `statusPos = 0` antes de `nrf->begin(...)` conforme `page_nrf24.h`.
4. **Reboot ao sair do Scanner IR:**
   - `IRrecv` alocado na pilha causava crash no destrutor `~IRrecv()` no ESP32-S3 ao pressionar `Back`. Movido para instância estática (`gIrRecv`), usando apenas `enableIRIn()` / `disableIRIn()`.
5. **Navegação Recursiva no Cartão SD:**
   - `StorageSD::browseInteractive()` agora navega por pastas e subpastas (`[DIR]`, `[..] Voltar`) para `.sub`, `.ir` e explorador geral.
