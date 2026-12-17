# AtorWatch

Programme pour la montre **Waveshare ESP32-S3-Touch-AMOLED-2.06** : sept cadrans, un menu simple en
français, un réveil de l'écran au choix (tapoter deux fois, geste du poignet ou bouton seulement),
**AtorSpeed**, un compte-tours qui lit le régime du moteur directement sur un module OBD Bluetooth, et,
depuis la version 3.1, trois jeux joués avec le poignet et un niveau à bulle.

<p align="center">
  <img src="photos/montre-sur-la-table.jpg" width="30%" alt="La montre sur la table, cadran Classique">
  <img src="photos/montre-dans-la-main.jpg" width="30%" alt="La montre dans la main, cadran Grand numérique">
  <img src="photos/atorspeed-et-modules-obd.jpg" width="30%" alt="AtorSpeed au milieu de modules OBD Bluetooth">
</p>

*Photos de la montre ; l'image de l'écran est une vraie capture de la montre, incrustée sur la photo.*

## Installer sans compiler

Le dossier [`firmware/`](firmware/) contient le programme déjà compilé, prêt à installer avec esptool
(Python, `pip install esptool`, un câble USB) : voir [`firmware/LISEZMOI.md`](firmware/LISEZMOI.md).
Pour la Waveshare ESP32-S3-Touch-AMOLED-2.06 seulement. Version **3.1** (17/12/2026) : voir
« Version 3.1 » juste en dessous.

Versions précédentes : **3.0** (06/12/2026) : réglage « Réveil » (tapoter deux fois, geste du poignet ou
bouton seulement), plus de sommeil profond automatique, heure remise sur l'horloge RTC au rallumage (détail
dans « Version 3.0 » plus bas). **2.1** (03/12/2026) : sommeil profond corrigé, économies écran éteint en plus,
historique de la batterie gardé pendant le sommeil profond. **2.0** : batterie qui tient enfin écran éteint,
réveil par double appui du premier coup, cadrans sur fond noir.

## Version 3.1

Quatre applications de plus : trois jeux commandés avec le poignet et un niveau à bulle. Le menu a
maintenant sept icônes : les six premières sur la première page, **Course** sur la seconde (glisser vers la
gauche dans le menu).

| Un petit bond | Casse-briques | Course | Niveau |
|:---:|:---:|:---:|:---:|
| <img src="captures/un-petit-bond.png" width="160"> | <img src="captures/casse-briques.png" width="160"> | <img src="captures/course.png" width="160"> | <img src="captures/niveau.png" width="160"> |

- **Un petit bond** : un astronaute court sur la Lune ; des rochers et des cristaux arrivent par la droite.
  Un **coup de poignet** vers le haut le fait sauter (toucher l'écran aussi). La course accélère ; le score
  est la distance parcourue, le record est gardé. Sur la montre, le jeu tourne à **55 à 58 images par
  seconde** (mesuré le 17/12/2026, la montre jouant seule).
- **Casse-briques** : la raquette suit l'**inclinaison gauche-droite** de la montre ; un coup de poignet (ou
  un toucher) lance la balle. Le milieu de la raquette est la façon dont on tient le poignet au moment du
  lancer. Trois vies ; à chaque niveau une autre disposition de briques et une balle plus rapide (jusqu'au niveau 7). Glisser le
  doigt sur l'écran déplace aussi la raquette. Mesuré de la même façon : 62 images par seconde.
- **Course** : une Clio II grise, vue de derrière, sur une route de trois voies. On **penche le poignet**
  pour changer de voie et doubler les autres voitures ; un coup de poignet (ou un toucher) donne le départ.
  La vitesse part de 80 km/h et monte jusqu'à 240 km/h. Score : un point tous les 10 m, voitures doublées
  comptées, record gardé. Toucher la moitié gauche ou droite de l'écran fait aussi changer de voie.
  Mesuré de la même façon : 51 à 53 images par seconde.
- **Niveau** : montre posée **à plat**, une bulle sur deux axes et les deux pentes en degrés ; posée **sur
  la tranche**, une barre, sa bulle et l'angle en grands chiffres. Vert quand c'est de niveau (±0,5°).
  Le capteur de la montre n'est pas tout à fait parallèle au boîtier : chaque position (à plat et chacun des
  quatre bords) se **calibre** une fois, guidé à l'écran (poser, toucher, faire un demi-tour sur place,
  toucher). Ensuite, un toucher court met le « zéro ici » (pas gardé), un appui d'une seconde refait le
  calibrage de la position.

Dans les trois jeux : le coup de poignet est détecté à partir de **300 mg** par défaut (réglable par l'outil
USB, `jeu seuil <mg>`) ; l'écran reste allumé pendant la partie ; après 60 s sans jouer (3 min sans
mouvement pour le niveau), la montre revient au cadran ; **BOOT** ramène au cadran ; aucun son, aucun
vibreur. Pendant un jeu ou le niveau, le capteur de mouvement passe dans un mode à part (accéléromètre seul, ±4 g,
128 mesures par seconde) ; il est rendu à la fermeture, et le réveil par le geste du poignet n'est pas
dérangé.

## Version 3.0

Ce qui change :

- **Réglage « Réveil »** (Settings › Display › Montre), trois choix : **Tapoter deux fois** (par défaut,
  comme avant), **Geste du poignet** ou **Bouton seulement**. Les boutons PWR et BOOT rallument toujours
  l'écran. Hors « Tapoter deux fois », l'écran tactile ne réveille plus rien écran éteint (une manche qui
  frotte ne rallume plus l'écran) : le contrôleur tactile est mis en hibernation.
- **Geste du poignet** : la montre s'allume quand on la tient face à soi un instant. Elle doit **arriver**
  en position : une montre déjà tournée vers soi (avant-bras posé sur un bureau, mains sur le volant) ne
  s'allume pas quand elle bouge un peu. Au réglage, l'écran s'est allumé **5 regards sur 6**. C'est le
  capteur de mouvement de la montre qui la réveille ; il ne tourne que dans ce réglage, écran éteint.
- **Plus de sommeil profond automatique** : il consommait plus que la veille légère sur une nuit mesurée.
  La montre reste en veille légère écran éteint. Le sommeil profond reste possible pour des essais, par
  l'outil USB seulement. L'interrupteur et le délai du sommeil profond ont quitté les Réglages.
- **Autonomie au poignet** : environ **6 % de batterie en 10 h** avec le réveil en tapotant l'écran, soit
  environ **une semaine**.
- **Heure** : à chaque rallumage de l'écran, l'heure est remise sur l'horloge RTC de la montre si elle a
  dérivé (sans sommeil profond, la montre ne redémarre plus la nuit et l'horloge interne dérive en veille).
- **Rallumage** : la lumière de l'écran ne revient qu'une fois l'heure à jour dessinée (avant, l'heure de
  l'extinction se voyait un instant).
- **AtorSpeed** : une trame manquée ne fait plus retomber l'aiguille. Le dernier régime reste affiché jusqu'à
  ce que le module se taise vraiment ; « ---- » seulement quand le contact est coupé.
- **Retirés** : la carte microSD (plus rien ne s'en sert ; la page Settings › Storage est retirée) et
  l'application qui affichait au poignet les mesures envoyées par un téléphone (le menu n'a plus que trois
  icônes).
- **Batterie** : la page Settings › Power & Network › Battery n'a plus de phrase sous « Recharge rapide » (elle
  se superposait) ; le détail de la batterie du cadran n'a plus la ligne qui comparait avec l'estimation de
  la puce.

Limites connues de la 3.0 :

- Un geste **très lent** ne réveille pas le capteur de mouvement : l'écran reste éteint. Il suffit de refaire
  le geste un peu plus franchement, ou d'appuyer sur PWR.
- **Au volant**, l'essai du geste du poignet est en cours.
- Les réglages gardés dans la montre sont repris : « Double appui » et « Simple appui » deviennent
  « Tapoter deux fois », « Jamais » devient « Bouton seulement ».

## À quoi sert le projet

- Donner à la montre un vrai cadran de montre, lisible et économe, au lieu de l'écran de démonstration d'origine.
- Avoir un compte-tours au poignet qui lit lui-même le module OBD de la voiture, avec une alerte « changez de rapport ».

AtorWatch est présenté sur [steve-colinet.fr/projets/atorwatch](https://steve-colinet.fr/projets/atorwatch).

## Le matériel

- **La montre** : Waveshare ESP32-S3-Touch-AMOLED-2.06 (écran AMOLED tactile 410 × 502, ESP32-S3,
  PSRAM 8 Mo, flash 32 Mo, horloge RTC, circuit de charge AXP2101, boutons **BOOT** et **PWR**, port USB-C).
  Le dossier d'origine du fabricant :
  [github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06).
- **La batterie, à ajouter** : la montre de ce projet marche pour l'instant sur le câble USB. Il faut une
  batterie lithium-polymère 3,7 V à **2 fils**, branchée sur le connecteur « BAT » de la carte (vérifier le
  connecteur et la polarité avant de brancher). La place libre dans le boîtier fait environ
  **35 × 25 mm** (le haut-parleur prend le fond). **400 mAh conseillés.**
- **Pour AtorSpeed** : un module OBD (compatible ELM327) en **Bluetooth basse consommation** (BLE). L'ESP32-S3 n'a pas
  le Bluetooth classique : un module seulement Bluetooth classique ou Wi-Fi ne marche pas avec la montre.

<p align="center">
  <img src="photos/profil-boutons.jpg" width="30%" alt="Profil de la montre : boutons BOOT et PWR, port USB">
  <img src="photos/interieur-place-batterie.jpg" width="30%" alt="La montre ouverte : la carte et le boîtier">
  <img src="photos/interieur-avec-regle.jpg" width="30%" alt="La place libre pour la batterie, avec une règle">
</p>

## Les applications

Le menu des applications a sept icônes : **Settings** (réglages), **Cadrans**, **AtorSpeed**, **Un petit
bond**, **Niveau**, **Casse-briques** et, sur la seconde page, **Course** (les jeux et le niveau : voir
« Version 3.1 »).

<p align="center"><img src="captures/menu.png" width="200" alt="Première page du menu : six des sept icônes"></p>

*Première page du menu ; Course est sur la seconde.*

### Cadrans

Sept cadrans, choisis dans l'application **Cadrans** (glisser à gauche ou à droite pour les voir, toucher
pour choisir ; le choix est gardé après un redémarrage) :

| Noir | LCD gris-vert | Classique | Sport |
|:---:|:---:|:---:|:---:|
| <img src="captures/cadrans/1-noir.png" width="160"> | <img src="captures/cadrans/2-lcd-gris-vert.png" width="160"> | <img src="captures/cadrans/3-classique.png" width="160"> | <img src="captures/cadrans/4-sport.png" width="160"> |
| **Minimal** | **Mixte** | **Grand numérique** | **Classique, en cadran principal** |
| <img src="captures/cadrans/5-minimal.png" width="160"> | <img src="captures/cadrans/6-mixte.png" width="160"> | <img src="captures/cadrans/7-grand-numerique.png" width="160"> | <img src="captures/cadrans/classique-principal.png" width="160"> |

Depuis la version 2.0, **tous les cadrans sont sur fond noir pur** (sur un écran AMOLED, un point noir est
éteint et ne consomme rien).

1. **Noir** (par défaut) et 2. **LCD gris-vert** (chiffres gris-vert sur noir) : chiffres à segments,
   seulement les segments allumés.
3. **Classique** : 60 index, aiguilles blanches, trotteuse orange, jour en haut, date à 3 h.
4. **Sport** : cercle bleu, trotteuse rouge, compteur de batterie (toucher le compteur ouvre le détail).
5. **Minimal** : quatre traits, deux aiguilles fines.
6. **Mixte** : aiguilles et heure en chiffres à segments dans une fenêtre en bas.
7. **Grand numérique** : heures blanches, minutes orange, en très grands chiffres.

Sur le cadran :

- le pourcentage de la batterie n'apparaît, en tout petit, que si une batterie est branchée et descend sous 20 % ;
- **toucher le bas au centre** ouvre le détail de la batterie (pourcentage, tension, en charge ou non) ;
- **BOOT**, glisser vers la gauche ou un appui long ouvre le menu des applications ; **BOOT** ramène toujours au cadran.

**Heure** : fuseau de Paris (heure d'été et d'hiver automatiques). Au démarrage, l'heure est relue dans
l'horloge RTC de la montre ; dès que le Wi-Fi est connecté (Settings › WLAN), elle est remise à l'heure par
Internet (`pool.ntp.org`). Sans Wi-Fi, l'outil USB met la montre à l'heure de l'ordinateur. Avec le réglage
**Heure par Internet chaque nuit** (arrêt par défaut), la montre dont le Wi-Fi est coupé l'allume vers 4 h,
30 s au plus, se connecte au réseau déjà enregistré, se remet à l'heure et le recoupe (le réglage Wi-Fi ne
change pas).

**Économies de batterie** : l'écran s'éteint après le délai réglé (10 secondes par défaut) ou par **PWR** ;
il se rallume par **PWR**, **BOOT**, et selon le réglage **Réveil** par un **double appui** sur l'écran ou par
le **geste du poignet**, toujours sur le cadran. Écran éteint et sur batterie seulement, le processeur passe en
veille légère. Le son (canaux I2S, codec, micros, ampli) dort tant qu'aucune application ne joue de son ; le
capteur de mouvement est arrêté, sauf dans le réglage « Geste du poignet » (accéléromètre seul, en basse
consommation). Depuis la version 3.0, la montre ne passe plus seule en **sommeil profond**.

**Autonomie (version 2.0)** : avant, la veille légère ne se faisait jamais (le canal I2S du son, ouvert au
démarrage, gardait un verrou de gestion d'énergie, et la tâche de l'interface tournait toutes les 1 à 2 ms
écran éteint). Mesuré le 02/12 avec la version 1 : environ **50 mA écran éteint** (une batterie de 350 mAh vide
en 7 h environ). Avec la version 2.0, la montre passe **87 % du temps en veille légère** écran éteint (mesuré),
avec environ une sortie de veille par seconde ; la consommation réelle sur batterie n'est pas encore mesurée
(voir « Limites connues »). L'alimentation de l'écran (ALDO2) n'est jamais coupée : la couper retarde le
rallumage de 340 ms et, mesuré le 03/12 sur batterie, fait consommer **environ 10 mA de plus** (les broches
restent reliées à l'écran non alimenté) ; l'écran est seulement mis en sommeil.

**Sommeil profond (essais seulement depuis la 3.0)** : `essai_profond <s>` endort la montre tout de suite,
réveil par une minuterie, PWR ou BOOT ; `sommeil marche` remet le sommeil profond automatique pour un essai,
jusqu'au prochain démarrage (rien n'est gardé). Pendant le sommeil profond, l'écran reste alimenté mais en
sommeil, les sorties inutilisées du circuit d'alimentation restent coupées et les broches sans usage sont
isolées. Seuls PWR et BOOT réveillent d'un sommeil profond (pas le tactile ni le geste).

**Réglages ajoutés** (en français) :

- Settings › Display › **Montre** : **Extinction de l'écran** (5 s, 10 s, 15 s, 30 s, 1 min, 5 min, Jamais),
  **Réveil** (Tapoter deux fois, Geste du poignet, Bouton seulement), **Heure par Internet chaque nuit (4 h)**
  (arrêt par défaut) et **Réveils aujourd'hui** (boutons, écran, poignet ; contacts et gestes ignorés) ;
- Settings › Power & Network › Battery : **Tension** de la batterie et **Recharge rapide** (400 mA au lieu de
  200 mA). **La recharge rapide ne convient qu'à une batterie d'au moins 400 mAh** ; sinon, laisser 200 mA.
  Aussi : **Jauge puce**, **Par tension**, **Source** et le bouton **Nouvelle batterie**.

<p align="center"><img src="captures/reglages-reveil.png" width="200" alt="Settings › Display : réglage Réveil"></p>

**Réveil « Tapoter deux fois »** : écran éteint, un seul toucher ne rallume pas l'écran (un pull ou une manche
qui frotte le rallumait sans cesse). Il faut deux appuis courts et nets au même endroit : chacun de 350 ms au
plus, le 2e moins de 500 ms après le 1er. Un contact qui dure plus de 600 ms ou qui glisse est ignoré. Rallumé
par l'écran sans vrai appui ensuite, l'écran se rééteint après 3 s. Les réveils du jour (boutons, écran,
poignet, contacts et gestes ignorés) sont comptés.
Depuis la version 2.0, l'écran éteint n'est plus interrogé 10 fois par seconde : la broche d'interruption du
contrôleur tactile réveille la montre, puis l'écran est lu toutes les 20 ms pendant le geste. Un appui très
bref, déjà levé quand on lit l'écran, compte quand même : **deux appuis suffisent** (il en fallait parfois trois).
Un contact qui dure (un pull) n'est relu que toutes les 250 ms jusqu'à ce qu'il se lève.

**Réveil « Geste du poignet »** : écran éteint, le capteur de mouvement (QMI8658, accéléromètre seul en basse
consommation) réveille le processeur quand la montre bouge. La montre lit alors l'accélération un court
instant : l'écran ne s'allume que si elle **arrive** face au visage (écran vers le haut, haut de l'écran relevé
vers soi, pas trop penchée sur le côté) et y reste **immobile** quelques mesures de suite. Si elle était déjà
dans cette position au début du mouvement (bras posé, mains sur le volant), le geste est ignoré. Allumée par le
geste, l'écran se rééteint après 3 s si on ne le touche pas. Les seuils se règlent par l'outil USB
(`geste seuils`) et sont gardés dans la montre.

**Réveil « Bouton seulement »** : seuls PWR et BOOT rallument l'écran.

**Batterie** : la jauge du circuit d'alimentation (AXP2101) peut se tromper, surtout avec une nouvelle batterie.
La montre calcule aussi un pourcentage à partir de la tension (courbe d'une batterie LiPo 4,2 V au repos,
corrigée en charge et écran allumé ; 100 % à 4,16 V au repos, la tension d'une batterie pleine juste
débranchée) et l'affiche à la place de la jauge quand, au repos, l'écart dépasse
20 points ; elle revient à la jauge quand elle redevient cohérente. **Nouvelle batterie** remet la jauge à zéro
(sans toucher à la tension de fin de charge ni au courant de charge). Le journal donne la tension et les deux
pourcentages toutes les 5 minutes ; les dernières 24 h restent en mémoire (`batterie_hist`).

### AtorSpeed : compte-tours

**AtorSpeed** est un projet libre qui ne fait qu'une chose : afficher le **régime du moteur**, le plus vite
possible, en lisant lui-même un module OBD Bluetooth basse consommation : le téléphone n'est pas nécessaire.

| Recherche | Lecture | Seuil à 5000 | Alerte | Module perdu | Échelle à 7000 | Échelle à 9000 | Contact coupé |
|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| <img src="captures/atorspeed/1-recherche.png" width="95"> | <img src="captures/atorspeed/2-lecture.png" width="95"> | <img src="captures/atorspeed/3-seuil-5000.png" width="95"> | <img src="captures/atorspeed/5-alerte.png" width="95"> | <img src="captures/atorspeed/6-module-perdu.png" width="95"> | <img src="captures/atorspeed/7-max-7000.png" width="95"> | <img src="captures/atorspeed/8-max-9000.png" width="95"> | <img src="captures/atorspeed/9-contact-coupe.png" width="95"> |

- **Connexion toute seule** : à l'ouverture, la montre cherche un module OBD compatible ELM327 en Bluetooth basse
  consommation (services FFF0, FFE0 ou 18F0), se connecte au plus proche et le retient
  pour la fois suivante. Le Bluetooth ne tourne que pendant qu'AtorSpeed est ouverte.
- **Seulement des commandes ELM327 publiques** : `ATZ`, `ATE0`, `ATL0`, `ATS0`, `ATH0`, `ATSP0`, `ATAT2`
  (ou `ATAT1`), `ATDPN`, puis `01 0C` (régime moteur, norme SAE J1979) en boucle. Une requête à la fois.
  Aucune autre demande n'est faite à la voiture.
- **Compte-tours** : graduations tous les 250 tr/min, aiguille orange, régime en chiffres au centre.
  Maximum 5000 tr/min au départ ; un régime plus haut fait passer l'échelle à 7000, puis 9000 tr/min
  (gardé après un redémarrage).
- **Zone rouge** à partir du seuil (3500 tr/min au départ). **Chaque toucher de l'écran** monte le seuil de
  250 tr/min ; au-delà du maximum, il revient à 2000 tr/min. Le seuil est gardé.
- **Alerte « changez de rapport »** : au-dessus du seuil, l'écran entier clignote en rouge 5 fois par seconde,
  avec un bip court à chaque éclat.
- **Trame manquée** : depuis la 3.0, une mauvaise réponse isolée du module (NO DATA, STOPPED, erreur) ne fait
  plus retomber l'aiguille. Une fois le régime lu, « contact coupé » n'arrive qu'après 3 mauvaises réponses de
  suite ou 2 s sans régime ; en attendant, chiffres, aiguille, alerte et bip restent sur la dernière valeur.
- Messages : « Recherche du module… », « Connexion… », « Contact coupé ? », « Module perdu, nouvelle
  recherche… », « Module occupé ? Fermez l'appli OBD du téléphone » (un module ne sert qu'à un appareil à la fois).
- **BOOT** ramène au cadran (Bluetooth et son coupés).

Mesuré avec le faux module du Mac (voir plus bas) : **3,4 lectures par seconde** quand le module répond en
250 ms (comme une voiture ancienne en ligne K) et **12,5 par seconde** quand il répond en 50 ms (CAN).

## Compiler et installer (pas à pas)

Tout est gratuit, sans compte. Testé sur macOS ; sous Linux, seuls le nom du port et les outils en Swift
changent (voir plus bas).

### 1. Installer ESP-IDF v5.5.5

Le projet est compilé avec **ESP-IDF v5.5.5** exactement (la version du programme d'origine de Waveshare).

```sh
mkdir -p ~/esp && cd ~/esp
git clone -b v5.5.5 --recursive --depth 1 --shallow-submodules \
  https://github.com/espressif/esp-idf.git esp-idf-v5.5.5
cd esp-idf-v5.5.5
./install.sh esp32s3
# si cmake ou ninja manquent sur la machine :
. ./export.sh && python3 tools/idf_tools.py install cmake ninja
```

Les outils du dépôt (`tools/idf.sh`, `tools/montre.sh`) cherchent ESP-IDF dans `$IDF_PATH`, sinon dans
`~/esp/esp-idf-v5.5.5`.

### 2. Récupérer le dépôt et compiler

```sh
git clone https://github.com/binarymachine/AtorWatch.git
cd AtorWatch
. ~/esp/esp-idf-v5.5.5/export.sh
idf.py set-target esp32s3      # la première fois : crée sdkconfig à partir de sdkconfig.defaults
idf.py build                   # ou : sh tools/idf.sh build
```

La première compilation télécharge les composants déclarés dans les fichiers `idf_component.yml`
(registre d'Espressif, Internet nécessaire) dans `managed_components/` et écrit `dependencies.lock` ;
ces fichiers, comme `build/` et `sdkconfig`, sont créés sur place et ne sont pas dans le dépôt. Compter quelques minutes.
À la fin : `Project build complete`, et le programme
`build/esp32-s3-touch-amoled-2-06-brookesia.bin` (environ 4,3 Mo, pour une partition de 8 Mo).

Versions des composants avec lesquelles la compilation a été vérifiée : LVGL 9.5.0, esp_lvgl_port 2.9.2,
esp_lcd_sh8601 2.0.0, esp_lcd_touch_ft5x06 1.1.1, pcf85063a 2.1.0, xpowerslib 0.3.3, esp_codec_dev 1.5.11,
esp-audio-player 1.1.0, cJSON 1.7.19~2, esp-boost 0.6.0. Le composant de la carte
(`waveshare/esp32_s3_touch_amoled_2_06`) est fourni, modifié, dans `components/`.

### 3. Brancher la montre et trouver le port

```sh
ls /dev/cu.usbmodem*     # macOS (exemple : /dev/cu.usbmodem14201)
ls /dev/ttyACM*          # Linux (exemple : /dev/ttyACM0)
```

Si la montre ne répond pas (aucun port, ou l'installation échoue) : **maintenir BOOT**, appuyer brièvement
sur **PWR** (ou rebrancher le câble), **relâcher BOOT** : elle passe en mode téléchargement.
Un seul programme à la fois sur le port (fermer le moniteur avant d'installer).

### 4. Garder une copie de la montre (conseillé, avant la première installation)

```sh
esptool.py --chip esp32s3 -p /dev/cu.usbmodem14201 read_flash 0 0x2000000 sauvegarde-montre-32Mo.bin
```

Cette copie contient les réglages de la montre, dont le Wi-Fi : ne pas la partager.

### 5. Installer

```sh
idf.py -p /dev/cu.usbmodem14201 flash        # installation complète
idf.py -p /dev/cu.usbmodem14201 app-flash    # seulement le programme (plus rapide)
idf.py -p /dev/cu.usbmodem14201 monitor      # journal de la montre (Ctrl+] pour quitter)
```

- **`flash`** écrit le chargeur de démarrage, la table des partitions, le programme (à `0x200000`) et la
  partition `storage` (à `0xA00000`). Les réglages gardés dans la montre (NVS : Wi-Fi, cadran choisi…) ne
  sont pas effacés.
- **`app-flash`** n'écrit que le programme. La table des partitions est celle d'origine de Waveshare
  (`partitions.csv`, inchangée) : `app-flash` suffit dès que la montre a déjà un programme de ce type.
- Après l'installation, la montre redémarre toute seule sur le cadran (Noir par défaut).

### 6. Revenir au programme d'origine de Waveshare

Avec sa propre copie (étape 4) :

```sh
esptool.py --chip esp32s3 -p /dev/cu.usbmodem14201 write_flash 0x0 sauvegarde-montre-32Mo.bin
```

Sans copie : prendre l'image d'usine dans le dossier
[`firmware/`](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06/tree/main/firmware) du dépôt
Waveshare (`ESP32-S3-Touch-AMOLED-2.06_FactoryOnly_20261016.bin` au moment de l'écriture), puis :

```sh
esptool.py --chip esp32s3 -p /dev/cu.usbmodem14201 erase_flash     # efface tout, réglages compris
esptool.py --chip esp32s3 -p /dev/cu.usbmodem14201 write_flash 0x0 ESP32-S3-Touch-AMOLED-2.06_FactoryOnly_20261016.bin
```

## Outils USB

Le journal et une petite console passent par le port USB de la montre. `tools/montre.sh` lance
`tools/montre.py` avec le Python d'ESP-IDF (pyserial est déjà installé). Le port est trouvé tout seul
(`/dev/cu.usbmodem*`, puis `/dev/ttyACM*`) ; `MONTRE_PORT=/dev/…` le force.

```sh
sh tools/montre.sh etat                       # écran, batterie, tension, USB, heure, mémoire
sh tools/montre.sh mettre_a_l_heure           # heure de l'ordinateur -> montre (et son horloge RTC)
sh tools/montre.sh capture captures/x.png     # image de l'écran (PNG)
sh tools/montre.sh "style 2"                  # cadran : 0 Noir … 6 Grand numérique
sh tools/montre.sh "page applis"              # ou "page heure"
sh tools/montre.sh batterie                   # ouvre le détail de la batterie
sh tools/montre.sh eteindre                   # ou allumer ; "garder 1" garde l'écran allumé
sh tools/montre.sh pmu                        # registres du circuit d'alimentation (lecture seule)
sh tools/montre.sh journal 20                 # lit le journal pendant 20 s
sh tools/montre.sh demarrage 30               # redémarre la montre et lit le journal 30 s
sh tools/montre.sh "glisser gauche"           # doigt virtuel (aussi : glisser droite, "toucher x y")
sh tools/montre.sh suite "ouvrir atorspeed" pause=2 capture=x.png "page heure"   # plusieurs commandes
sh tools/montre.sh aide                       # liste des commandes
```

Autres commandes : `simuler_batterie <0-100>|-1`, `ouvrir cadrans|atorspeed|jeu|niveau|briques|course`,
`redemarrer` ;
pour AtorSpeed : `atorspeed info` (lectures par seconde, seuil, maximum, bips, trames manquées),
`atorspeed regime <n>|reel` (régime simulé), `atorspeed trou <ms> [muet]` (trames manquées simulées pendant
`atorspeed regime`), `atorspeed toucher`, `atorspeed seuil <n>`, `atorspeed max <n>`,
`atorspeed defaut` (3500 / 5000), `atorspeed amplitude <0-9000>` (volume du bip, non gardé),
`atorspeed oublier` (oublie le module retenu) ; réveil et batterie : `reveil [tapoter|poignet|bouton]`,
`contact 150 150 150` (double appui virtuel écran éteint), `contact 900` (contact long), `contact_glisse 300 150`,
`batterie_journal`, `batterie_hist` ; énergie : `pm` (verrous de gestion d'énergie, temps par mode), `veille`
(part du temps en veille légère depuis la mesure précédente, sorties de veille par seconde, durée du dernier
rallumage), `minuteries`, `sommeil marche [<minutes>]|arret` (essai, perdu au prochain démarrage),
`essai_profond <s> [ls]` (sommeil profond tout de suite,
réveil par une minuterie après `<s>` s ; l'USB se coupe pendant ce temps ; `ls` : veille légère active pendant
8 s avant, comme sur batterie), `wifi_jour [0|1|maintenant]`,
`style_essai <n>|-1` (montre un cadran sans changer le choix gardé), `broches` (configuration des broches
INT du tactile, BOOT, PWR et INT du capteur de mouvement : type d'interruption, réveil), `diag` (registres de
sommeil du tactile, du son, du capteur de mouvement et du circuit d'alimentation, état du Bluetooth et du Wi-Fi, et
statistiques des veilles légères depuis l'appel précédent : nombre, cause du réveil, temps éveillé), `taches`
(tâches et temps de calcul depuis l'appel précédent), `eco [broches|rails|tactile 0|1|defaut]` (économies écran
éteint, une par une, gardées dans la montre ; toutes actives par défaut), `cycles <n>` puis `cycles` (n cycles
éteindre / rallumer sans lumière, vérifiés : broche INT du tactile, circuit d'alimentation, signal TE de
l'écran ; résultat), `te` (fronts du signal TE de l'écran en 200 ms : 24 écran allumé, 0 en sommeil).
`batterie_hist` a les colonnes `evenement` (`avant_sommeil_profond`, `reveil_sommeil_profond`), `dormi_s`
(durée du sommeil profond), `rev_geste` et `gestes_ignores`. Dans `suite`, `lire=<s>` attend en écrivant le journal.

Geste du poignet et heure :

```sh
sh tools/montre.sh "reveil poignet"           # ou tapoter, bouton
sh tools/montre.sh geste                      # capteur, registres, interruptions, gestes acceptés et refusés, seuils, axes
sh tools/montre.sh "geste lire 20"            # 20 mesures (repère du capteur et de l'écran, en mg)
sh tools/montre.sh "geste simuler oui"        # écran éteint : geste accepté simulé (non : refusé ; deja : déjà en position)
sh tools/montre.sh "geste seuils y=200 x=550 z=300 n=4 nmin=850 nmax=1150 fenetre=2500 wom=100"   # ou « geste seuils defaut »
sh tools/montre.sh "geste axes y,x,-z"        # axes du capteur vers l'écran (ou « geste axes defaut »)
sh tools/montre.sh "heure_decaler -30"        # essai : décale l'heure du processeur seule, remise sur la RTC au rallumage
```

`etat` donne aussi la version, le réglage Réveil, l'écart entre l'heure du processeur et celle de la RTC
(`ecart_rtc`) et les remises à l'heure faites (`heure_recalee`). Les seuils du geste : `y` (haut de l'écran
relevé, mg), `x` (penché sur le côté au plus), `z` (écran vers le haut), `nmin`/`nmax` (montre immobile),
`n` (mesures bonnes de suite), `fenetre` (ms laissées au geste), `wom` (seuil du réveil par le mouvement du
capteur, mg). Commandes d'essai du capteur : `geste registres` (lecture seule), `geste ecrire <reg> <val>`,
`geste broche 1|2`, `geste hiberner 0|1`.

Jeux et niveau à bulle :

```sh
sh tools/montre.sh "ouvrir jeu"               # ouvre Un petit bond (aussi : ouvrir briques, ouvrir course, ouvrir niveau)
sh tools/montre.sh jeu                        # état : partie, score, record, seuil, sauts vus, images par seconde
sh tools/montre.sh "jeu seuil 300"            # seuil du coup de poignet (150 à 3000 mg), gardé ; sert aux trois jeux
sh tools/montre.sh "jeu trace 200"            # 200 mesures à 100 Hz pour régler le seuil
sh tools/montre.sh "briques inverse 1"        # sens de la raquette retourné (gardé) ; « briques course 18 » : degrés pour aller au bord
sh tools/montre.sh "course inverse 1"         # sens de la Clio retourné (gardé) ; « course inclinaison 18 » : degrés pour aller au bord
sh tools/montre.sh "course demo 1"            # la montre joue seule (aussi « jeu demo 1 », « briques demo 1 ») ; le record ne change pas
sh tools/montre.sh "niveau calibrer"          # calibrage guidé de la position en cours (« niveau calibrer 0 » : tout oublier)
```

Autres commandes des jeux : `jeu sauter`, `jeu record 0`, `briques lancer|record 0|trace <n>`,
`course lancer|record 0|trace <n>`, `niveau etape|zero|zero 0|trace <n>`. La commande `aide` les liste.

Essais sans la montre : `sh tests/test_reveil_batterie.sh` (double appui, pourcentage selon la tension) et
`sh tests/test_geste_trames.sh` (geste du poignet, trames manquées d'AtorSpeed, relecture du code) ; pour les
jeux et le niveau : `sh tests/test_jeu_course.sh` (Un petit bond et détecteur du coup de poignet),
`sh tests/test_casse_briques.sh` (casse-briques et commande par l'inclinaison), `sh tests/test_course_auto.sh`
(Course), `sh tests/test_niveau.sh` et `sh tests/test_niveau_calibrage.sh` (niveau à bulle et son calibrage).

Le doigt virtuel agit comme un vrai doigt : ne pas s'en servir pendant que quelqu'un utilise la montre.
`atorspeed regime` au-dessus du seuil fait biper la montre : baisser d'abord le volume avec
`atorspeed amplitude`.

### Faux module OBD du Mac

`tools/faux_obd_ble.swift` fait du Mac un faux module « ELM327 » en Bluetooth basse consommation, pour
essayer AtorSpeed sans voiture (macOS seulement : CoreBluetooth ; aucune installation, le compilateur Swift
des outils de ligne de commande d'Apple suffit).

```sh
swiftc -O tools/faux_obd_ble.swift -o /tmp/faux_obd_ble
/tmp/faux_obd_ble --allure k          # réponse en 250 ms, comme une voiture ancienne en ligne K
/tmp/faux_obd_ble --allure can        # réponse en 50 ms (CAN 500 kbit/s)
# autres choix : --pointe 6200, --fixe 3000, --contact-coupe, --muet, --refus ATAT2,010C1, --duree 600
```

Il ne donne que des valeurs inventées (voiture fictive, numéro de série de test). Le Mac doit avoir
le droit d'utiliser le Bluetooth (Réglages Système › Confidentialité › Bluetooth, pour le Terminal).

### Autres outils

- `tools/dseg_vers_lvgl.py` : convertit une police TTF en police C pour LVGL 9 (il faut Pillow).
- `tools/png_vers_lvgl.py` : convertit une image PNG en image C pour LVGL (icônes du menu, images des jeux ;
  taille carrée ou `LxH`).
- `tools/jeu_images.sh` et `tools/course_images.sh` : reconvertissent en C les images de Un petit bond et de
  Course (`components/montre/images/src/`). Ces images sont fournies telles quelles : l'astronaute, les
  obstacles et l'icône de Un petit bond sont des dessins faits par programme, les voitures de Course des vues
  d'un modèle 3D de Clio II dessiné par l'auteur ; le programme de dessin et le modèle 3D ne sont pas dans ce
  dépôt.
- `tools/jeu_decor.py` (la Terre du décor), `tools/briques_images.py` et `tools/niveau_images.py` (icônes du
  casse-briques et du niveau, grande police de l'angle du niveau) dessinent leurs images eux-mêmes (Pillow).
- `tools/jeu_apercu.py <dossier>` : aperçu sur l'ordinateur de l'écran de Un petit bond, à partir des
  positions et couleurs lues dans `montre_jeu.cpp`.

## Où est quoi

- `main/main.cpp` : démarrage, installation des sept applications, cadran, veille, outil USB.
- `components/montre/` : cadrans (`montre_cadran.cpp`, `montre_faces.cpp`), heure (`montre_temps.cpp`),
  veille et réveil (`montre_veille.cpp`, `reveil_ecran.cpp`), geste du poignet (`montre_geste.cpp` pour le
  capteur, `geste_poignet.cpp` pour la décision), application Cadrans (`montre_applis.cpp`), AtorSpeed
  (`montre_atorspeed.cpp`, `montre_obd.cpp`, `suivi_trames.cpp`), jeux et niveau (écran : `montre_jeu.cpp`,
  `montre_briques.cpp`, `montre_course.cpp`, `montre_niveau.cpp` ; règles et calculs, sans ESP-IDF, essayés
  sur l'ordinateur : `jeu_course.cpp`, `casse_briques.cpp`, `course_auto.cpp`, `inclinaison_jeu.cpp`,
  `niveau_calcul.cpp`), outil USB (`montre_debug.cpp`), polices (`fonts/`) et images (`images/`).
- `components/system_status/` : batterie, tension, USB, recharge 200 / 400 mA.
- `components/Settings/` : réglages (pages Display et Power).
- `components/waveshare__esp32_s3_touch_amoled_2_06/` : composant de la carte, avec la veille de l'écran.
- `components/brookesia_core/` : lanceur d'applications ESP-Brookesia d'Espressif.
- `CMakeLists.txt` : nom du projet et composants laissés de côté.
- `sdkconfig.defaults` : réglages d'ESP-IDF (console USB, économies d'énergie, Bluetooth NimBLE).
- `tests/` : essais sur l'ordinateur, sans la montre.
- `captures/` : captures de l'écran ; `photos/` : photos de la montre.

**Ajouter un cadran** : une valeur dans `montre::Style` (`components/montre/include/montre.hpp`), une ligne
dans la table `STYLES` (`montre_cadran.cpp`) et une fonction `construire_…` dans `montre_faces.cpp`.

## Limites connues

- **Batterie** : une batterie LiPo de 350 mAh est posée. Le circuit d'alimentation AXP2101 ne mesure pas le
  courant : la consommation se déduit de la tension. Écran éteint, Wi-Fi coupé, une fois la tension posée :
  environ **1 mA** (pente de la tension sur 2 h, nuit du 02 au 03/12, à ± 1 mA près). Les « 20 à 25 mA »
  annoncés pour la 2.0 venaient très probablement de la baisse de tension qui suit une recharge (mesures
  faites juste après le débranchement : la tension baisse seule pendant plus d'une heure), pas d'un courant :
  le 03/12, aucun des états essayés écran éteint (écran réinitialisé, tactile en hibernation, redémarrage)
  n'a changé la consommation. Le sommeil profond, mesuré sur une nuit, a consommé plus que la veille
  légère : il n'est plus automatique depuis la 3.0 (cause non trouvée).
  La carte microSD ne sert plus depuis la 3.0 ; son lecteur reste alimenté (pas d'interrupteur sur la carte) :
  ne pas laisser de carte dedans. Le pourcentage selon la tension n'est qu'une estimation (à quelques points près).
- **Écran** : couper son alimentation (DSI_PWR_EN) écran éteint obligerait à le réinitialiser au rallumage
  (0,37 s au lieu de 0,02 s) : elle reste allumée.
- **Sommeil profond** (essais seulement) : seuls PWR et BOOT réveillent la montre. La broche d'interruption du
  tactile (GPIO38) n'est pas une broche RTC de l'ESP32-S3 : elle ne peut pas réveiller d'un sommeil profond ;
  le capteur de mouvement est arrêté avant.
- **Geste du poignet** : un geste très lent ne réveille pas le capteur. Au volant, l'essai est en cours.
  Le sens des axes du capteur a été réglé sur une seule montre (`geste axes` pour le changer).
- **Heure** : en veille légère, l'horloge interne du processeur dérive ; elle est remise sur l'horloge RTC au
  rallumage de l'écran, une fois par minute au plus. La RTC n'est jamais réécrite à partir du processeur.
- **Réveil par double appui** : essayé au vrai doigt sur une montre. Juste après l'extinction de l'écran :
  10 réveils sur 10. Plus de 15 secondes après l'extinction (le contrôleur tactile est alors dans sa veille
  « monitor ») : 8 sur 10, un premier appui très bref pouvant ne pas être vu ; il suffit de recommencer.
  Reste à confirmer sur d'autres montres.
- **Démarrage** : après une remise à zéro par le câble USB, un démarrage sur quatre environ a planté une fois
  (erreur dans l'interruption de l'écran) ; la montre a redémarré seule et normalement. Pas vu aux réveils
  sur batterie. Non corrigé.
- **AtorSpeed** a été essayé sur route : un trajet de 60 km avec un module OBD Bluetooth. Il ne marche
  qu'avec un module en Bluetooth basse consommation, et pas en même temps qu'un téléphone connecté au même
  module. Le maintien du dernier régime (3.0) a été essayé en simulation ; l'essai en voiture est à faire.
- Le fuseau horaire est celui de Paris, écrit dans le programme (`montre_temps.cpp`).
- Les réglages d'origine de Waveshare restent en anglais ; seuls les réglages ajoutés sont en français.
- Le doigt virtuel de l'outil USB ne fait pas défiler les pages du menu (le lanceur lit ses gestes sur l'écran
  tactile réel) ; `ouvrir course` ouvre Course directement.
- **Jeux et niveau** : le sens de l'inclinaison et le seuil du coup de poignet ont été réglés sur une seule
  montre (`briques inverse`, `course inverse`, `jeu seuil` pour les changer). Les calibrages du niveau sont
  propres à chaque montre.
- Les applications de démonstration de Waveshare (lecteur de musique, galerie, assistant vocal…) ne sont pas
  dans ce dépôt.

## Licence

Apache 2.0 (fichier [`LICENSE`](LICENSE)). Le projet part du programme d'origine de Waveshare
(`examples/factory`, Apache 2.0) : voir [`NOTICE`](NOTICE) pour l'origine, les mentions de Waveshare et
d'Espressif, et les licences des polices DSEG et Montserrat (SIL Open Font License 1.1).
