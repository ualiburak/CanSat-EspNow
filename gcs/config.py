"""Yer istasyonu yazilimi ayarlari. Firmware'deki config.h ile UYUMLU olmali."""

TEAM_ID = 1000          # config.h -> TEAM_ID ile ayni
BAUD = 115200           # yer istasyonu ESP32'sinin seri hizi

# Grafiklerde tutulacak en fazla nokta (4 Hz x 1000 s ~ tum ucus)
PLOT_HISTORY = 4000

# Bir cihazdan bu kadar ms paket gelmezse "baglanti yok" (kirmizi) gosterilir
LINK_TIMEOUT_MS = 1500

# Arayuz yazi boyutu (GS12: en az 14 pt)
FONT_PT = 14
