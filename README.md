# ogsmon

Surveillance autonome du système électrique hors réseau d'un chalet, sur ESP32
(ESPHome), sans Raspberry Pi, sans Home Assistant et sans Internet.

Prérequis:

- Microcontrôleur ESP32 tel que le ESP-WROOM-32 utilisé ici
- Réseau local géré par un routeur avec SSID et mot de passe
- Deux contrôleurs de charge Midnite Solar Classic 150 ou 250 avec interface réseau local Ethernet et reliés ensemble via la fonction Follow-me.
- Un shunt Midnite Solar Whizbang Junior relié au Classic primaire (dans notre cas, nous avons CLASSIC1 et CLASSIC2, CLASSIC1 étant le primaire)
- Un shunt Vicron Smartshunt branché en mode Compteur d'énergie CC
- 

- `esphome/` : firmware, composants `midnite_classic` (Modbus TCP) et `chalet_page`
  (page web locale avec historique). Voir `esphome/README.md`.
- `docs/` : document de départ du projet.

Étapes : 1) MidNite Classic 150 (fait) · 2) Victron SmartShunt en Bluetooth (fait, à valider sur place) · plus tard : BMS en RS485, écran 4848S040C.
