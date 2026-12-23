# ogsmon : surveiller l'énergie d'un chalet hors réseau

Vous avez un chalet hors réseau, alimenté par des panneaux solaires et des contrôleurs de
charge **MidNite Solar Classic 150** ? Ce projet transforme un petit module électronique
peu coûteux, un **ESP32**, en tableau de bord que vous consultez avec votre téléphone.

D'un coup d'œil, vous voyez :

- l'état de charge de la batterie, en pourcentage ;
- la puissance solaire du moment et l'énergie produite aujourd'hui ;
- la consommation du chalet ;
- si la génératrice tourne, quand elle a démarré et ce qu'elle a donné à la batterie.

Tout fonctionne sur le réseau Wi-Fi du chalet : pas d'abonnement, pas de compte à créer et
pas d'ordinateur à laisser allumé. **Aucune connaissance en programmation n'est
nécessaire** : le logiciel est déjà prêt, il suffit de le copier dans l'ESP32.

<p align="center"><img src="docs/images/accueil.jpg" width="320" alt="Page d'accueil : état de charge, puissance solaire, consommation, graphique, contrôleurs et événements"></p>

**Sommaire**

1. [Comment ça marche](#comment-ça-marche)
2. [Ce qu'il vous faut](#ce-quil-vous-faut)
3. [Installer le logiciel avec un ordinateur Windows](#installer-le-logiciel-avec-un-ordinateur-windows)
4. [Mettre en service au chalet](#mettre-en-service-au-chalet)
5. [Utiliser les pages](#utiliser-les-pages)
6. [En cas de problème](#en-cas-de-problème)
7. [Mettre à jour le logiciel](#mettre-à-jour-le-logiciel)
8. [Pour les développeurs](#pour-les-développeurs)

## Comment ça marche

<!-- SCHÉMA : déposer l'image dans docs/images/schema.png, puis remplacer la ligne
     « Schéma à venir » par :
<p align="center"><img src="docs/images/schema.png" width="700" alt="Schéma des composants de l'installation"></p>
-->
*Schéma à venir.*

- **Les contrôleurs Classic** chargent la batterie avec les panneaux solaires. L'ESP32 les
  interroge par le réseau du chalet, toutes les 10 secondes.
- **Le WhizBang Jr**, branché au Classic primaire, mesure tout le courant qui entre dans la
  batterie et qui en sort. Le Classic en déduit l'**état de charge** (SOC). Dans
  l'installation d'origine, cette valeur s'est montrée plus précise que celle donnée par les
  batteries LiFePO4 elles-mêmes (MapleLeaf et RUiXU, par exemple). C'est donc elle qui est
  affichée et qui sert à démarrer la génératrice.
- **Le SmartShunt de Victron** (facultatif) mesure la consommation du chalet. L'ESP32 le lit
  par Bluetooth.
- **L'ESP32** rassemble ces mesures, garde l'historique et affiche le tout dans une page web.

### La génératrice

C'est le **Classic primaire** qui démarre et arrête la génératrice, par sa sortie **AUX1** :
il la démarre quand l'état de charge descend au seuil bas (25 % sur les captures) et l'arrête
quand il atteint le seuil haut (35 %).

**L'ESP32 ne commande rien.** Il observe et note les démarrages, les arrêts et les
changements de configuration. S'il tombe en panne, la génératrice continue de démarrer toute
seule.

> [!IMPORTANT]
> La sortie AUX1 est utilisée comme un **relais à contact sec** : un simple interrupteur
> qui se ferme et s'ouvre, sans fournir de tension. Il faut donc une génératrice **à
> démarrage automatique, capable de démarrer et de s'arrêter avec un tel signal**. Une
> génératrice qui n'a qu'un bouton ou une clé de contact ne convient pas sans module de
> démarrage automatique.
>
> Ce contact ne supporte qu'un petit courant de commande. Suivez les manuels du Classic
> (cavaliers JP6 et JP8, courant maximal) et de la génératrice, et confiez le branchement à
> une personne qualifiée au besoin.

## Ce qu'il vous faut

| Matériel | Obligatoire ? | Remarque |
|---|---|---|
| Un ou deux MidNite Solar Classic 150, reliés au routeur par câble réseau | oui | Avec deux appareils, reliez-les ensemble par la fonction *Follow-Me* |
| Un routeur Wi-Fi au chalet | oui | Wi-Fi de **2,4 GHz** : l'ESP32 ne voit pas le 5 GHz. Internet n'est pas nécessaire |
| Une carte ESP32 parmi celles du tableau [Quelle carte, quel fichier](#quelle-carte-quel-fichier) | oui | En cas de doute, prenez une carte « DevKit » avec module **ESP-WROOM-32** |
| Un câble USB **de données** | oui | Certains câbles ne font que la recharge et ne conviennent pas |
| Un chargeur USB de téléphone (5 V) | oui | Pour alimenter l'ESP32 au chalet |
| Un WhizBang Jr sur le Classic primaire | recommandé | Sans lui : pas d'état de charge, ni de démarrage de la génératrice selon l'état de charge |
| Un SmartShunt de Victron | facultatif | Pour voir la consommation. L'ESP32 doit être à portée de Bluetooth, à quelques mètres |
| Une génératrice à démarrage par contact sec | facultatif | Voir [La génératrice](#la-génératrice) |
| Un module micro SD (SPI) et une carte de 32 Go ou moins, en FAT32 | facultatif | Garde un an d'historique au lieu de 12 heures. Branchement : [esphome/README.md](esphome/README.md#carte-sd-historique-long) |

### Quelle carte, quel fichier

Chaque type de puce a son propre logiciel : celui d'une autre puce ne démarre pas.

| Carte | Première installation | Mise à jour |
|---|---|---|
| « DevKit » avec module **ESP-WROOM-32** (4 Mo) | [chalet-esp32-0.2.2.factory.bin](https://raw.githubusercontent.com/qcda1/ogsmon/main/firmware/chalet-esp32-0.2.2.factory.bin) | [chalet-esp32-0.2.2.ota.bin](https://raw.githubusercontent.com/qcda1/ogsmon/main/firmware/chalet-esp32-0.2.2.ota.bin) |
| **ESP32-C3 Super Mini** (4 Mo) | [chalet-c3-supermini-0.2.2.factory.bin](https://raw.githubusercontent.com/qcda1/ogsmon/main/firmware/chalet-c3-supermini-0.2.2.factory.bin) | [chalet-c3-supermini-0.2.2.ota.bin](https://raw.githubusercontent.com/qcda1/ogsmon/main/firmware/chalet-c3-supermini-0.2.2.ota.bin) |

Les puces S2, S3 et C6 ne sont pas prises en charge pour l'instant. La C3 Super Mini est
minuscule, mais sa petite antenne porte moins loin : placez-la près du routeur.

## Installer le logiciel avec un ordinateur Windows

Cette étape se fait une seule fois, à la maison ou au chalet. Il faut Internet et l'un de ces
navigateurs : **Google Chrome** ou **Microsoft Edge** (Edge est déjà dans Windows).

### 1. Télécharger le logiciel

Dans le tableau [Quelle carte, quel fichier](#quelle-carte-quel-fichier), cliquez sur le
fichier de votre carte, colonne « Première installation ». Son nom finit par `.factory.bin`.

Le fichier arrive dans votre dossier *Téléchargements*. Ne l'ouvrez pas : Windows ne sait
pas quoi en faire, c'est normal.

Le numéro dans le nom est la version du logiciel. Si vous avez déjà téléchargé une ancienne
version, supprimez-la pour ne pas les confondre. Un nom qui finit par « (1) » est une copie
téléchargée une deuxième fois.

<a id="le-téléchargement-ne-démarre-pas"></a>
**Le téléchargement ne démarre pas ?** Ouvrez le dossier [firmware](firmware/), cliquez sur le
fichier, puis sur le bouton ⬇ (*Download raw file*). Si GitHub affiche *Error loading page*,
cliquez sur *reloading the page* ou rechargez la page.

### 2. Copier le logiciel dans l'ESP32

1. Branchez l'ESP32 à l'ordinateur avec le câble USB. Une petite lumière s'allume
   sur la plupart des cartes.
2. Dans Chrome ou Edge, ouvrez **<https://web.esphome.io>**. Le site est en anglais.
3. Cliquez sur **Connect**. Une petite fenêtre montre une liste de ports. Choisissez celui
   qui ressemble à *CP2102 USB to UART Bridge*, *USB-SERIAL CH340 (COM3)* ou, pour la
   C3 Super Mini, *USB JTAG/serial debug unit*, puis confirmez. (La liste est vide ? Voir [juste en dessous](#la-liste-des-ports-est-vide).)
4. Cliquez sur **Install**. N'utilisez pas *Prepare for first use*, qui installerait un
   autre logiciel.
5. Choisissez le fichier `.factory.bin` dans *Téléchargements*, puis cliquez de nouveau
   sur **Install**.
6. Attendez la fin sans débrancher le câble. Cela prend quelques minutes.

Si l'installation ne démarre pas, recommencez en tenant enfoncé le bouton **BOOT** de
l'ESP32 jusqu'à ce que la progression commence. Pour la C3 Super Mini, débranchez-la, tenez
**BOOT** enfoncé en la rebranchant, puis relâchez et recommencez à l'étape 3. À la fin,
débranchez-la et rebranchez-la.

C'est fait : l'ESP32 contient maintenant le logiciel.

#### La liste des ports est vide

- Essayez un autre câble USB : c'est la cause la plus fréquente.
- Essayez une autre prise USB de l'ordinateur.
- Installez le pilote de la puce USB de votre carte, puis débranchez et rebranchez l'ESP32.
  Le nom de la puce est souvent écrit dessus, près de la prise USB :
  - CP2102 : [pilote de Silicon Labs](https://www.silabs.com/developers/usb-to-uart-bridge-vcp-drivers?tab=downloads)
  - CH340 ou CH341 : [pilote de WCH](https://www.wch.cn/downloads/CH341SER_ZIP.html) (site en chinois, bouton bleu)

## Mettre en service au chalet

### 1. Noter les adresses des appareils

- **Adresse IP de chaque Classic** : une suite de nombres comme `192.168.1.50`. Elle se
  trouve dans le menu réseau de l'écran du Classic, ou dans la liste des appareils
  connectés de votre routeur. Demandez au routeur de toujours donner la même adresse à
  chaque Classic (« réservation DHCP » ou « adresse réservée »), sinon elle pourrait changer.
- **SmartShunt, si vous en avez un** : dans l'application *VictronConnect*, ouvrez le
  SmartShunt, puis ⚙ › menu **⋮** › **Informations sur le produit**. Activez **Instant readout
  via Bluetooth** (« Données instantanées ») et appuyez sur **Afficher**. Notez l'adresse
  MAC et la clé de chiffrement de 32 caractères.

### 2. Relier l'ESP32 au Wi-Fi

1. Branchez l'ESP32 à son chargeur USB et attendez une minute.
2. Sur votre téléphone, ouvrez les réglages Wi-Fi et choisissez le réseau
   **Chalet-Energie**. Mot de passe : **`chalet1234`**
3. Une page s'ouvre toute seule. Sinon, ouvrez le navigateur à l'adresse
   `http://192.168.4.1`.
4. Touchez le Wi-Fi du chalet dans la liste, entrez son mot de passe et enregistrez. Si vous écrivez
   son nom vous-même, respectez les majuscules et les minuscules.
5. Le réseau *Chalet-Energie* disparaît. Remettez votre téléphone sur le Wi-Fi du chalet.

### 3. Entrer les réglages

1. Ouvrez **<http://chalet-energie.local>** dans le navigateur du téléphone. Si la page ne
   s'ouvre pas, cherchez l'appareil `chalet-energie` dans la liste de votre routeur et
   utilisez son adresse IP.
2. Tout en bas, touchez **Réglages**.

<p align="center"><img src="docs/images/reglages.jpg" width="320" alt="Page Réglages : adresses des Classic, SmartShunt, génératrice, batterie et mot de passe"></p>

| Réglage | Quoi entrer |
|---|---|
| Adresse IP du CLASSIC1 | Le Classic primaire, celui du WhizBang Jr. Obligatoire |
| Adresse IP du CLASSIC2 | Le deuxième Classic. Vide si vous n'en avez qu'un |
| SmartShunt : adresse MAC et clé | Les valeurs de VictronConnect. Vide si vous n'en avez pas |
| Démarrage automatique par AUX1 | Coché si le Classic primaire commande une génératrice |
| Capacité totale (Ah) | La capacité de votre batterie, écrite sur sa fiche technique |
| Nouveau mot de passe | Facultatif. Protège seulement cette page |

3. Touchez **Enregistrer et redémarrer**. Après une trentaine de secondes, la page d'accueil
   revient et les mesures apparaissent.

Les réglages restent en mémoire, même après une panne de courant.

> [!TIP]
> Sur iPhone, dans Safari : *Partager* › *Sur l'écran d'accueil*. Le tableau de bord s'ouvre
> alors comme une application.

### 4. Régler la génératrice dans le Classic

Si le Classic primaire commande une génératrice, réglez sa sortie AUX1, dans le menu du
Classic, en mode **Auto** avec la fonction **SOC% Low**, et choisissez les seuils bas et haut.
Si le mode ou la fonction est différent, la page d'accueil l'affiche **en rouge** : la
génératrice ne démarrerait pas comme prévu.

## Utiliser les pages

### Accueil

C'est la page montrée au début de ce document.

- **Ensemble** : l'essentiel, pour toute l'installation.
- **Historique** : le graphique de la mesure choisie. Touchez une valeur marquée « › » pour voir
  sa courbe. Avec une carte SD, les boutons ‹ et › reculent et avancent dans le temps.
- **Charges, CLASSIC1, CLASSIC2** : le détail de chaque appareil.
- **Événements** : les démarrages et arrêts de la génératrice, avec l'énergie reçue par la
  batterie, et les changements de configuration.

Sur ces captures, la consommation est **négative** quand le chalet tire de l'énergie.

### Diagnostic et journal

<p align="center"><img src="docs/images/diagnostic-journal.jpg" width="320" alt="Page Diagnostic : toutes les mesures, mise à jour et journal technique"></p>

Cette page, dont le lien est au bas de l'accueil, montre toutes les mesures et le journal
technique. Vous n'en avez pas besoin tous les jours : elle sert à trouver la cause d'un
problème.

## En cas de problème

| Problème | Quoi faire |
|---|---|
| Le réseau *Chalet-Energie* n'apparaît pas | Attendez deux minutes, puis débranchez et rebranchez l'ESP32. Il n'apparaît que si l'ESP32 n'est pas relié à un Wi-Fi |
| Le téléphone répond « Impossible de rejoindre » *Chalet-Energie* | Le mot de passe est `chalet1234`, en minuscules et sans espace. Rapprochez le téléphone à moins d'un mètre, débranchez et rebranchez l'ESP32, puis réessayez. Si la carte a un petit câble d'antenne, vérifiez que l'antenne y est branchée |
| Le Wi-Fi du chalet a changé de nom ou de mot de passe | L'ESP32 rouvre *Chalet-Energie* après une minute ou deux : refaites [l'étape du Wi-Fi](#2-relier-lesp32-au-wi-fi) |
| `chalet-energie.local` ne s'ouvre pas | Vérifiez que le téléphone est sur le Wi-Fi du chalet, puis utilisez l'adresse IP de l'ESP32 |
| Un Classic n'est pas « En ligne » | Vérifiez son câble réseau et son adresse IP dans les Réglages |
| « WBJr absent » à la place de l'état de charge | Le Classic primaire ne voit pas de WhizBang Jr. Vérifiez que CLASSIC1 est bien celui où il est branché |
| Pas de consommation | Rapprochez l'ESP32 du SmartShunt, puis vérifiez l'adresse MAC et la clé |
| Mot de passe des Réglages oublié | Pendant que l'ESP32 fonctionne, tenez son bouton **BOOT** enfoncé 10 secondes |

## Mettre à jour le logiciel

Pas besoin de câble, et vos réglages sont conservés :

1. Avec votre téléphone ou un ordinateur, téléchargez le fichier de votre carte, colonne
   « Mise à jour » du tableau [Quelle carte, quel fichier](#quelle-carte-quel-fichier).
   Attention, ce n'est pas le même fichier que pour la première installation : son nom finit
   par `.ota.bin`. (Un problème ? Voir
   [Le téléchargement ne démarre pas](#le-téléchargement-ne-démarre-pas).)
2. Revenez au Wi-Fi du chalet au besoin, ouvrez la page d'accueil de l'ESP32 et touchez
   **Mise à jour**, tout en bas.
3. Touchez le bouton pour choisir un fichier. Il est dans le dossier **Téléchargements** ou
   dans **Récents**. Sur iPhone, touchez d'abord **Choisir le fichier**.
4. Touchez **Mettre à jour** et laissez la page ouverte. Une barre et un compteur montrent que
   le travail avance.
5. L'ESP32 redémarre, puis la page affiche la version installée. Elle est aussi écrite au bas de
   la page d'accueil.

Réinstaller par câble avec le fichier `.factory.bin` efface tout : il faut alors refaire le
Wi-Fi et les réglages.

> [!NOTE]
> Toute personne reliée au Wi-Fi du chalet peut ouvrir ces pages et mettre le logiciel à
> jour. Protégez votre Wi-Fi par un bon mot de passe et ne rendez pas l'ESP32 accessible depuis
> Internet.

## Pour les développeurs

Le logiciel est écrit avec [ESPHome](https://esphome.io), avec des composants maison.

- [`esphome/`](esphome/) : code source, fonctionnement détaillé et compilation
  ([esphome/README.md](esphome/README.md)).
- [`firmware/`](firmware/) : fichiers `.bin` prêts à installer, compilés de
  `esphome/chalet-*-public.yaml`, sans réseau Wi-Fi, adresse ni clé.
- [`docs/`](docs/) : images et document de départ du projet.
- [`tools/`](tools/) : outil de nettoyage de la carte SD.

Une variante avec écran tactile Waveshare de 5 pouces est en préparation.

Licence : [MIT](LICENSE).
