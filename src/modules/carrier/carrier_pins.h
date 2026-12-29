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

#ifndef PIN_CC1101_GDO2
#ifdef BS_PIN_CC1101_GDO2
#define PIN_CC1101_GDO2 BS_PIN_CC1101_GDO2
#else
#define PIN_CC1101_GDO2 RADIOLIB_NC
#endif
#endif

#ifndef PIN_CC1101_SW0
#ifdef BS_PIN_CC1101_SW0
#define PIN_CC1101_SW0 BS_PIN_CC1101_SW0
#else
#define PIN_CC1101_SW0 -1
#endif
#endif

#ifndef PIN_CC1101_SW1
#ifdef BS_PIN_CC1101_SW1
#define PIN_CC1101_SW1 BS_PIN_CC1101_SW1
#else
#define PIN_CC1101_SW1 -1
#endif
#endif

#ifndef PIN_NRF24_CSN
#if defined(BS_PIN_NRF24_CSN)
#define PIN_NRF24_CSN BS_PIN_NRF24_CSN
#elif defined(BS_PIN_NRF24_CS)
#define PIN_NRF24_CSN BS_PIN_NRF24_CS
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
#define BS_CC1101_GDO2  PIN_CC1101_GDO2
#define BS_CC1101_SW0   PIN_CC1101_SW0
#define BS_CC1101_SW1   PIN_CC1101_SW1
#define BS_NRF24_CSN    PIN_NRF24_CSN
#define BS_NRF24_CE     PIN_NRF24_CE
