#pragma once

// Black Sh33p - Pinout Verificado para LilyGO T-Embed CC1101 Plus (ESP32-S3)

#define BS_BOARD_NAME "T-Embed CC1101 Plus"
#define BS_FW_VERSION "1.10.0-beta"

// Power & Controls
#define BS_PIN_PWR_EN       15
#define BS_PIN_BACK_KEY     6
#define BS_PIN_ENC_A        4
#define BS_PIN_ENC_B        5
#define BS_PIN_ENC_KEY      0

// WS2812 RGB Strip
#define BS_PIN_WS2812       14
#define BS_WS2812_COUNT     8

// Infrared
#define BS_PIN_IR_TX        2
#define BS_PIN_IR_RX        1

// Display ST7789 (320x170 Landscape)
#define BS_TFT_WIDTH        320
#define BS_TFT_HEIGHT       170
#define BS_PIN_TFT_BL       21
#define BS_PIN_TFT_CS       41
#define BS_PIN_TFT_DC       16
#define BS_PIN_TFT_RST      -1

// Shared SPI Bus
#define BS_PIN_SPI_SCK      11
#define BS_PIN_SPI_MOSI     9
#define BS_PIN_SPI_MISO     10

// SD Card (SPI)
#define BS_PIN_SD_CS        13

// CC1101 Sub-GHz (SPI)
#define BS_PIN_CC1101_CS    12
#define BS_PIN_CC1101_GDO0  3
#define BS_PIN_CC1101_GDO2  38
#define BS_PIN_CC1101_SW0   48
#define BS_PIN_CC1101_SW1   47

// nRF24L01 2.4 GHz (SPI - integrado na versão Plus)
#define BS_PIN_NRF24_CS     44
#define BS_PIN_NRF24_CE     43
#define BS_PIN_NRF24_IRQ    -1

// Shared I2C Bus
#define BS_PIN_I2C_SDA      8
#define BS_PIN_I2C_SCL      18

// I2C Addresses & PN532 Pins
#define BS_I2C_ADDR_PN532   0x24
#define BS_I2C_ADDR_BQ27220 0x55
#define BS_I2C_ADDR_BQ25896 0x6B
#define BS_PIN_PN532_RST    45
#define BS_PIN_PN532_IRQ    17
