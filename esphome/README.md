# ESP32 Chalet — MidNite Classic et SmartShunt

Firmware ESPHome pour un ESP-WROOM-32 qui lit les deux MidNite Classic 150 par
Modbus TCP et affiche l'état sur une page web locale, sans Internet.

## Deux variantes, un noyau commun

| Variante | Fichier | Carte | Affichage |
|---|---|---|---|
| Sans écran | `chalet-esp32.yaml` | ESP32-WROOM (esp32dev) | site web local |
| Sans écran | `chalet-c3-supermini.yaml` | ESP32-C3 Super Mini | site web local |
| Avec écran | `chalet-waveshare5.yaml` (à venir) | Waveshare ESP32-S3-Touch-LCD-5 | écran tactile 800×480 (LVGL), sans site |

Chaque variante assemble des morceaux communs (`packages:` d'ESPHome) :

- `communs/noyau.yaml` : Wi-Fi, heure, Classic, SmartShunt, calculs, et le composant
  `chalet_core` (historique en mémoire et sur carte SD, journal d'événements,
  génératrice, réglages gardés en flash). Partagé par les deux variantes.
- `communs/web.yaml` : site web (`chalet_page`), portail Wi-Fi et page /diag.
- Le fichier de la variante : la carte, les broches de la carte SD et les valeurs
  par défaut des réglages.

### Ajouter une carte

`communs/carte-*.yaml` contient seulement ce qui change d'une carte à l'autre : la puce, la
broche du bouton BOOT (`broche_boot`) et celles de la carte SD. Deux petits fichiers
l'assemblent avec le reste : `chalet-<carte>.yaml` (valeurs de `secrets.yaml`) et
`chalet-<carte>-public.yaml` (firmware à distribuer). Prendre la C3 Super Mini comme modèle.

Composants (`components/`) : `midnite_classic` (Modbus TCP), `chalet_core` (noyau, sans
affichage) et `chalet_page` (pages web, qui lisent tout dans le noyau).

## Pages

- **`/` (page d'accueil) :** page simplifiée faite pour le téléphone. L'Ensemble en
  haut, puis un graphique des 12 dernières heures, puis CLASSIC1 et CLASSIC2.
  Toucher une valeur marquée « › » affiche son graphique.
- **`/reglages` :** réglages de l'installation, gardés en flash (voir plus bas).
- **`/maj` :** mise à jour par un fichier `.ota.bin`, avec la progression. Vérifie la puce et
  affiche la version du fichier avant l'envoi à `/update` (composant `ota.web_server`).
- **`/diag` :** la page standard d'ESPHome (diagnostic et journal), sous une barre
  avec un bouton « ‹ Accueil ».

L'historique récent (un point par minute, 12 h) est gardé en mémoire vive et sert
quand la carte SD est absente. Avec la carte SD, le graphique se fait défiler (‹ ›),
offre 12 h, 24 h ou 7 jours, et un choix de date.

## Carte SD (historique long)

Module micro SD SPI (régulateur 3,3 V intégré, **alimenté en 5 V**), carte FAT32 de
32 Go ou moins :

| Module | ESP32 |
|---|---|
| CS | GPIO 5 |
| SCK | GPIO 18 |
| MOSI | GPIO 23 |
| MISO | GPIO 19 |
| VCC | 5 V (VIN) |
| GND | GND |

Sur l'ESP32-C3 Super Mini : CS = GPIO 7, SCK = GPIO 4, MOSI = GPIO 6, MISO = GPIO 5.

Un point aux 30 s par courbe (moyenne des lectures), un fichier par jour
(`H/AAAAMMJJ.BIN`, jour UTC, environ 30 ko), gardé 365 jours. L'heure vient du
serveur de temps (SNTP) ; sans Internet, la page envoie l'heure du téléphone à
l'ESP32. Sans heure connue, rien n'est écrit. Si la carte est retirée, l'ESP32
réessaie de la monter toutes les 2 minutes.

Format d'un fichier : en-tête de 128 octets (`OGS1`, nombre de courbes, intervalle,
clés séparées par des virgules), puis des enregistrements `heure UTC (uint32)` +
une valeur `int16` par courbe (valeur × 10 pour les courbes à décimales,
`-32768` = pas de donnée).

## Ce que la page montre

- **Ensemble :** état de charge (SOC du WhizBang Jr sur CLASSIC1), puissance solaire
  totale, énergie du jour, courant batterie au shunt, Ah restants.
- **CLASSIC1 / CLASSIC2 :** état (Repos, Charge, Absorption, Entretien…), puissance,
  tension PV, courant de charge, énergie du jour, température, raison du repos.
- **CLASSIC1 seulement :** état de charge, génératrice (sortie AUX1 : en marche
  depuis combien de temps, énergie reçue par la batterie), mode et fonction AUX1 (registre 4165),
  seuils bas et haut AUX1 (registres 4166 et 4172, valeur brute, en % pour SOC% Low/High).
  Mode attendu 1 (Auto), fonction attendue 23 (SOC% Low) : sinon la ligne est en rouge
  (valeurs attendues dans `page.html`, `AUX_MODE_OK` et `AUX_FN_OK`).
- **Événements (bas de la page) :** démarrage du moniteur et sa cause (mise sous tension,
  erreur du programme, tension trop basse…), démarrage et arrêt de la génératrice, changements de mode ou de fonction AUX (en rouge : ils brisent
  l'automatisme de la génératrice), changements de seuils et délais AUX (couleur
  normale). Les plus récents en haut ; la liste défile (environ 10 lignes visibles).

## Réglages sans ESPHome (page /reglages)

Le même firmware sert dans un autre chalet sans recompiler. Ces réglages remplacent les
valeurs par défaut du YAML ; « Enregistrer » redémarre l'appareil.

| Réglage | Effet |
|---|---|
| Adresse IP du CLASSIC1 | obligatoire |
| Adresse IP du CLASSIC2 | vide = pas de CLASSIC2 : carte masquée, solaire = CLASSIC1 seul |
| SmartShunt : adresse MAC et clé | MAC vide = pas de SmartShunt : carte Charges masquée, consommation « – » |
| Génératrice sur AUX1 | décoché = lignes Génératrice et AUX1 masquées, pas de suivi |
| Capacité de la batterie (Ah) | affichée comme « Ah restants » quand il n'y a pas de WhizBang Jr |

Le **Wi-Fi** se règle par le point d'accès « Chalet-Energie » (mot de passe `ap_password`),
qui s'ouvre quand l'appareil ne trouve pas son réseau : la page demande le réseau et son
mot de passe (champ masqué).

Le **WhizBang Jr** se détecte seul (AUX2 du CLASSIC1 en fonction 18). Sans lui :
« WBJr absent » à la place de l'état de charge, barre vide, capacité en Ah restants,
et pas d'énergie sur la ligne d'arrêt de la génératrice.

**Mot de passe (facultatif) :** vide par défaut, la page n'est alors pas protégée. Une fois
défini dans la page, le navigateur le demande (nom d'utilisateur au choix). Oublié :
tenir le bouton **BOOT** de l'ESP32 enfoncé 10 secondes pendant qu'il fonctionne ; le mot
de passe est effacé et un événement l'indique. Ne pas tenir BOOT pendant la mise sous
tension (l'ESP32 démarrerait en mode programmation).

## Génératrice et événements

- **Marche/arrêt :** bit « Aux1 State On » (0x4000) du registre 4130 (InfoFlags) du
  CLASSIC1, lu aux 10 s.
- **Énergie à l'arrêt :** énergie reçue par la batterie pendant la marche, mesurée
  avec le courant du WhizBang Jr × la tension du SmartShunt (plus proche de la
  batterie ; tension du CLASSIC1 si le SmartShunt n'est pas reçu), intégrés aux 10 s. Elle comprend aussi le
  solaire reçu pendant ce temps. Le chargeur (onduleur Magnum MS4448PAE) est derrière
  le SmartShunt, avec les autres charges.
- **Configuration :** registres 4165-4172 (fonctions et seuils AUX1/AUX2). La dernière
  configuration connue est gardée en flash : un changement fait pendant que l'ESP32
  était éteint est aussi signalé au démarrage.
- **Journal :** les 40 derniers événements en mémoire (`/events.json`), tous dans
  `EVENTS.TXT` sur la carte SD (une ligne par événement : heure UTC, type, texte).
  L'état de la génératrice est gardé en flash : un redémarrage du moniteur pendant
  une marche ne coupe pas le calcul.

## SmartShunt (étape 2)

Lu en Bluetooth (« instant readout ») avec le composant
[esphome-victron_ble](https://github.com/Fabian-Schmidt/esphome-victron_ble), version figée.
Le SmartShunt est branché entre les Classic et les charges : il mesure seulement la
consommation. La page affiche Consommation (W, négatif = retrait de la batterie, positif = dépôt, quand la génératrice charge), le courant et
la tension. Sans annonce reçue depuis 2 minutes, les valeurs passent à « inconnu ».
L'écoute Bluetooth démarre seulement quand le Wi-Fi est relié et qu'un SmartShunt est réglé :
elle partage la radio du Wi-Fi et pourrait empêcher un téléphone de rejoindre le point d'accès.

Dans VictronConnect : SmartShunt › ⚙ › Informations sur le produit › Instant readout
via Bluetooth : activé, puis « Afficher » pour lire la MAC et la clé à mettre dans
`secrets.yaml` (`smartshunt_mac`, `smartshunt_key`).

## Installer

1. Copier `secrets.yaml.exemple` en `secrets.yaml` et le remplir.
2. Vérifier les adresses IP des Classic au début de `chalet-esp32.yaml`.
3. Brancher l'ESP32 en USB : `esphome run chalet-esp32.yaml`.
4. Ouvrir `http://chalet-energie.local` (ou l'adresse IP de l'appareil).

`esphome run` garde le Wi-Fi et les réglages déjà en flash. Pour repartir d'une carte vide
(essayer la première mise en service, par exemple), l'effacer d'abord :
`esptool --port <port> erase-flash`.

## Refaire le firmware public

Le dossier `../firmware/` contient le firmware installable sans ESPHome (voir le README à la
racine). Il vient de `chalet-esp32-public.yaml` : la variante sans écran, sans Wi-Fi, adresses
des Classic, SmartShunt ni mot de passe OTA. **Ne jamais y mettre un `.bin` compilé de
`chalet-esp32.yaml`**, qui contient les valeurs de `secrets.yaml`.

Avant de compiler, augmenter `version` dans `communs/noyau.yaml` : elle s'affiche au bas de
l'accueil et fait partie du nom des fichiers. Remplacer ensuite les anciens fichiers de
`firmware/` et les noms dans le README à la racine.

```
V=0.2.2
esphome compile chalet-esp32-public.yaml
cp .esphome/build/chalet-energie/build/firmware.factory.bin ../firmware/chalet-esp32-$V.factory.bin
cp .esphome/build/chalet-energie/build/firmware.ota.bin ../firmware/chalet-esp32-$V.ota.bin

esphome compile chalet-c3-supermini-public.yaml
cp .esphome/build/chalet-energie/build/firmware.factory.bin ../firmware/chalet-c3-supermini-$V.factory.bin
cp .esphome/build/chalet-energie/build/firmware.ota.bin ../firmware/chalet-c3-supermini-$V.ota.bin
```

`secrets.yaml` doit exister (la copie de l'exemple suffit), mais ses valeurs ne se retrouvent
pas dans le firmware public.

## Wi-Fi

Si l'appareil ne trouve pas le Wi-Fi configuré, il ouvre après environ une minute
son propre réseau **Chalet-Energie**. Se connecter avec un téléphone affiche une
page pour choisir le réseau et entrer le mot de passe.

## Composant `midnite_classic`

Dans `components/midnite_classic/`. Il lit à chaque cycle les registres 4101-4144,
4361-4382 (WhizBang Jr), 4210-4213 (nom), 4275 (raison du repos) et 4165-4172
(configuration AUX), avec le
décodage du dépôt qcda1/MidniteClassic. Il ouvre une connexion par cycle puis la
ferme, pour laisser la place aux autres clients du Classic. Après trois cycles ratés,
les valeurs passent à « inconnu » et « CLASSICx joignable » passe à OFF.

Testé avec ESPHome 2026.10.2 et 2026.11.2 : compilation pour ESP32 (2026-12-06), compilation et lecture contre un Classic simulé (valeurs du
README de MidniteClassic, toutes retrouvées). Pas encore testé sur ESP32 ni sur un
vrai Classic.
