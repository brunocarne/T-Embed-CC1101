#pragma once
#include <stdint.h>

// Black Sh33p - Paleta Stealth (Vermelho, Cinza e Preto) em RGB565
// Suporta override opcional de cores via /theme.json ou /blacksh33p/theme.json (formato Bruce Theme)
namespace bs_theme {

inline uint16_t kBgBlack      = 0x0841; // #08080A Preto profundo
inline uint16_t kSurfaceDark  = 0x18E3; // #181C18 Cinza chumbo
inline uint16_t kCardGray     = 0x2965; // #282C28 Cinza card selecionado
inline uint16_t kBorderGray   = 0x4228; // #404440 Borda sutil
inline uint16_t kTextMuted    = 0x9CF3; // #9C9E9C Cinza texto secundário
inline uint16_t kTextPrimary  = 0xF7BE; // #F0F2F0 Branco suave

inline uint16_t kRedAccent    = 0xD8A4; // #DC1420 Vermelho Black Sh33p
inline uint16_t kRedBright    = 0xF800; // #FF0000 Vermelho alerta
inline uint16_t kRedDark      = 0x6000; // #600000 Vermelho escuro

inline uint16_t kStatusOk     = 0x2E8B; // #2ED158 Verde discreto para status OK
inline uint16_t kStatusWarn   = 0xFD20; // #FFA500 Laranja aviso
inline bool     kShowBorder   = true;   // border: 0 ou 1 em theme.json

// Layout constants (320x170 landscape)
constexpr int16_t kHeaderH = 26;
constexpr int16_t kFooterH = 20;
constexpr int16_t kContentY = kHeaderH + 4;
constexpr int16_t kContentH = 170 - kHeaderH - kFooterH - 6;

} // namespace bs_theme
