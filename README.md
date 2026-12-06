# ogsmon

Surveillance autonome du système électrique hors réseau d'un chalet, sur ESP32
(ESPHome), sans Raspberry Pi, sans Home Assistant et sans Internet.

- `esphome/` : firmware, composants `midnite_classic` (Modbus TCP) et `chalet_page`
  (page web locale avec historique). Voir `esphome/README.md`.
- `docs/` : document de départ du projet.

Étapes : 1) MidNite Classic 150 (fait) · 2) Victron SmartShunt en Bluetooth (fait, à valider sur place) · plus tard : BMS en RS485, écran 4848S040C.
