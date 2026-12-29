#pragma once
#include "config/board_pins.h"

// Fallbacks seguros caso o board_pins.h do alvo não exponha algum pino
#ifndef PIN_CC1101_CS
#ifdef BS_PIN_CC1101_CS
#define PIN_CC1101_CS BS_PIN_CC1101_CS
#else
#define PIN_CC1101_CS -1
#endif
#endif

#ifndef PIN_CC1101_GDO0
#ifdef BS_PIN_CC1101_GDO0
#define PIN_CC1101_GDO0 BS_PIN_CC1101_GDO0
#else
#define PIN_CC1101_GDO0 -1
#endif
#endif

#ifndef PIN_NRF24_CSN
#ifdef BS_PIN_NRF24_CSN
#define PIN_NRF24_CSN BS_PIN_NRF24_CSN
#else
#define PIN_NRF24_CSN -1
#endif
#endif

#ifndef PIN_NRF24_CE
#ifdef BS_PIN_NRF24_CE
#define PIN_NRF24_CE BS_PIN_NRF24_CE
#else
#define PIN_NRF24_CE -1
#endif
#endif

#define BS_CC1101_CS    PIN_CC1101_CS
#define BS_CC1101_GDO0  PIN_CC1101_GDO0
#define BS_NRF24_CSN    PIN_NRF24_CSN
#define BS_NRF24_CE     PIN_NRF24_CE
