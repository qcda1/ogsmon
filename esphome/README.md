# ESP32 Chalet — MidNite Classic et SmartShunt

Firmware ESPHome pour un ESP-WROOM-32 qui lit les deux MidNite Classic 150 par
Modbus TCP et affiche l'état sur une page web locale, sans Internet.

## Pages

- **`/` (page d'accueil) :** page simplifiée faite pour le téléphone. L'Ensemble en
  haut, puis un graphique des 12 dernières heures, puis CLASSIC1 et CLASSIC2.
  Toucher une valeur marquée « › » affiche son graphique.
- **`/diag` (ou `/?diag`) :** la page standard d'ESPHome, avec le diagnostic et le journal,
  et un lien « Accueil » (ajouté par `diag.js`).

L'historique (un point aux 5 minutes, moyenne des lectures, 144 points = 12 h) est
gardé en mémoire dans l'ESP32 : il repart à zéro quand l'appareil redémarre.
Composant `components/chalet_page/` ; la page elle-même est `page.html`.

## Ce que la page montre

- **Ensemble :** état de charge (SOC du WhizBang Jr sur CLASSIC1), puissance solaire
  totale, énergie du jour, courant batterie au shunt, Ah restants.
- **CLASSIC1 / CLASSIC2 :** état (Repos, Charge, Absorption, Entretien…), puissance,
  tension PV, courant de charge, énergie du jour, température, raison du repos.

## SmartShunt (étape 2)

Lu en Bluetooth (« instant readout ») avec le composant
[esphome-victron_ble](https://github.com/Fabian-Schmidt/esphome-victron_ble), version figée.
Le SmartShunt est branché entre les Classic et les charges : il mesure seulement la
consommation. La page affiche Consommation (W, positif = consommation), le courant et
la tension. Sans annonce reçue depuis 2 minutes, les valeurs passent à « inconnu ».

Dans VictronConnect : SmartShunt › ⚙ › Informations sur le produit › Instant readout
via Bluetooth : activé, puis « Afficher » pour lire la MAC et la clé à mettre dans
`secrets.yaml` (`smartshunt_mac`, `smartshunt_key`).

## Installer

1. Copier `secrets.yaml.exemple` en `secrets.yaml` et le remplir.
2. Vérifier les adresses IP des Classic au début de `chalet-energie.yaml`.
3. Brancher l'ESP32 en USB : `esphome run chalet-energie.yaml`.
4. Ouvrir `http://chalet-energie.local` (ou l'adresse IP de l'appareil).

## Wi-Fi

Si l'appareil ne trouve pas le Wi-Fi configuré, il ouvre après environ une minute
son propre réseau **Chalet-Energie**. Se connecter avec un téléphone affiche une
page pour choisir le réseau et entrer le mot de passe.

## Composant `midnite_classic`

Dans `components/midnite_classic/`. Il lit à chaque cycle les registres 4101-4144,
4361-4382 (WhizBang Jr), 4210-4213 (nom) et 4275 (raison du repos), avec le
décodage du dépôt qcda1/MidniteClassic. Il ouvre une connexion par cycle puis la
ferme, pour laisser la place aux autres clients du Classic. Après trois cycles ratés,
les valeurs passent à « inconnu » et « CLASSICx joignable » passe à OFF.

Testé avec ESPHome 2026.10.2 et 2026.11.2 : compilation pour ESP32 (2026-12-06), compilation et lecture contre un Classic simulé (valeurs du
README de MidniteClassic, toutes retrouvées). Pas encore testé sur ESP32 ni sur un
vrai Classic.
