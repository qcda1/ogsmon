# Projet ESP32 — surveillance du système électrique du chalet (pour l'acheteur)

Document de départ, tiré du projet REA-MapleLeaf (2026-12-05). À déposer dans le nouveau projet.

## But

Un petit appareil autonome que l'acheteur du chalet pourra utiliser sans Raspberry Pi, sans Home Assistant
et sans Internet : il lit la banque de batteries (et si possible les Midnite et le SmartShunt) et affiche
l'état sur une page web locale, éventuellement sur un écran.

## Contraintes connues

- Chalet hors réseau, en forêt; lien Internet cellulaire parfois mauvais : l'appareil ne doit dépendre d'aucun service en ligne.
- Le routeur Wi-Fi Linksys est éteint en l'absence des occupants (économie des batteries) : prévoir un mode point d'accès (AP).
- L'acheteur n'est pas forcément technique : configuration simple (portail Wi-Fi en mode AP), aucune ligne de commande.
- Consommation faible (l'appareil tourne sur la banque).

## Équipement du chalet

| Élément | Interface | Ce qu'on sait |
|---|---|---|
| Banque LiFePO4 : 4 Maple Leaf Beaver BAML48V100AH + 1 RUiXU RX-LFP48100-H, BMS Shenzhen Topband | RS485 (port Link IN du maître ou port RS485), 9600 bauds, DIP 1 OFF | Voir « Protocole BMS » ci-dessous |
| 2 × MidNite Solar Classic 150 + WhizBang Jr | Ethernet, Modbus TCP | Intégration HA `ha_midnite_classic` existante (registres connus) |
| Victron SmartShunt (négatif de la banque) | Bluetooth (Instant Readout, clé de chiffrement) ou VE.Direct (série TTL) | |
| Onduleur Magnum Energy | RS485 (RJ14) | Hors portée pour l'instant |
| Génératrice au propane, relais AUX1 d'un Classic | | |

## Matériel déjà en main

- Interface TTL-RS485
- ESP32-4848S040C_I (écran tactile 480×480, ESPHome/LVGL déjà maîtrisé)
- WT32-ETH01 (ESP32 + Ethernet, ESPHome)

## Protocole BMS (acquis du projet REA-MapleLeaf)

- Pylontech/YD1363 ASCII : `~ VER ADR CID1 CID2 LENGTH INFO CHKSUM \r`, VER=21, CID1=46.
  - 42H : valeurs (16 cellules, 7 températures — T1-T4 cellules, T5 équilibrage, T6 ambiante, T7 MOSFET —, courant, tension, capacité, cycles, SOH).
  - 44H : alarmes et état.
  - Ces deux commandes sont **propres à chaque pack** (adresses 0 à 4).
- Topband binaire (`EF ADR CMD LEN DATA CHK_H CHK_L 16`) : paramètres (83H), identification (BDH), historique (04/01/03).
  - Dans la chaîne Link IN/OUT, **seul le maître (adresse 0) y répond vraiment**; pour les adresses 1-4 il renvoie ses propres données.
- Bruit sur la ligne : prévoir une reprise sur trame manquante ou somme de contrôle invalide.
- Référence complète : dépôt `qcda1/MapleLeafBeaver` (Python) et `qcda1/mlb` (collecteur + web).

## Pistes techniques

- ESPHome (déjà maîtrisé) avec un composant personnalisé pour le BMS, ou un firmware Arduino/ESP-IDF dédié.
- Page web locale servie par l'ESP32, en mode AP et/ou client Wi-Fi.
- Ethernet (WT32-ETH01) si l'appareil est près de la switch et des Classic.

## Questions à régler au départ

1. Quelles données l'acheteur doit-il voir : batteries seulement, ou aussi solaire (Classic) et SmartShunt?
2. Écran local, page web, ou les deux?
3. Wi-Fi (AP + client) ou Ethernet?
4. ESPHome ou firmware dédié?
5. Faut-il garder un historique (sur l'ESP32 ou une carte SD), ou seulement l'état actuel et les alarmes?
6. Coexistence avec rasp02 : rasp02 sera-t-il retiré à la vente? Sinon, un seul maître à la fois sur le bus RS485.
