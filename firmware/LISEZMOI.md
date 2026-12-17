# Installer AtorWatch sans compiler

**Version 3.1** (17/12/2026). Ces fichiers ont été compilés depuis ce dépôt. Le programme `atorwatch.bin` de la
version 3.1 a été installé tel quel sur une montre le 17/12/2026 (programme seul, à l'adresse `0x200000`) : la
montre démarre, les quatre nouvelles applications s'ouvrent, les trois jeux ont tourné en démonstration (la
montre joue seule) et le niveau s'affiche. Il n'a pas été porté au poignet tel quel : les jeux et le niveau ont
été joués au poignet dans une autre version du programme (mêmes règles ; pour Un petit bond, avec des images
provisoires).

## Pour quelle montre

**Waveshare ESP32-S3-Touch-AMOLED-2.06 seulement.** Ne pas les installer sur une autre carte ou une autre
montre : l'écran, le tactile et les broches ne correspondent pas.

## Ce qu'il faut

- Python 3 ;
- esptool : `pip install esptool` ;
- un câble USB-C qui transporte les données (pas seulement la charge).

Conseillé avant la première installation : garder une copie complète de la montre (voir le
[README](../README.md), « 4. Garder une copie de la montre »).

## La commande

Brancher la montre, trouver son port (`ls /dev/cu.usbmodem*` sur macOS, `ls /dev/ttyACM*` sur Linux,
`COM3`… sur Windows), puis, **depuis ce dossier `firmware/`**, en remplaçant le port :

```sh
python -m esptool --chip esp32s3 -p /dev/cu.usbmodem14201 -b 460800 --before default_reset --after hard_reset write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB 0x0 bootloader.bin 0x8000 partitions.bin 0x10d000 ota_data_initial.bin 0x200000 atorwatch.bin 0xa00000 storage.bin
```

La montre redémarre toute seule à la fin, sur le cadran (Noir par défaut).

| Fichier | Adresse | Rôle | Taille (octets) |
|---|---|---|---|
| `bootloader.bin` | `0x0` | chargeur de démarrage | 22 224 |
| `partitions.bin` | `0x8000` | table des partitions (celle d'origine de Waveshare) | 3 072 |
| `ota_data_initial.bin` | `0x10d000` | choix du programme à démarrer | 8 192 |
| `atorwatch.bin` | `0x200000` | le programme AtorWatch 3.1 | 4 258 528 |
| `storage.bin` | `0xa00000` | partition `storage` (images, sons, polices) | 6 291 456 |

Ce sont exactement les fichiers et les adresses que `idf.py flash` écrit (d'après `build/flash_args`).

## Si la montre ne répond pas

Aucun port, ou esptool n'arrive pas à se connecter : **maintenir BOOT**, appuyer brièvement sur **PWR**
(ou rebrancher le câble), **relâcher BOOT**. La montre passe en mode chargement ; relancer la commande.
Fermer tout autre programme qui utilise le port (moniteur série).

## Mettre à jour une montre qui a déjà AtorWatch

Pour passer de la version 1.0, 2.0, 2.1 ou 3.0 à la 3.1, seul `atorwatch.bin` a changé : on peut n'écrire que lui (réglages,
Wi-Fi et images de la montre gardés) :

```sh
python -m esptool --chip esp32s3 -p /dev/cu.usbmodem14201 -b 460800 --before default_reset --after hard_reset write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB 0x200000 atorwatch.bin
```

Version 3.1 : quatre applications de plus dans le menu (Un petit bond, Casse-briques, Course, Niveau) ; les
réglages et les autres applications ne changent pas. Version 3.0 : nouveau réglage **Réveil** (Settings › Display › Montre : Tapoter deux fois, Geste du poignet,
Bouton seulement). L'ancien réglage « Réveil par l'écran » est repris (double ou simple appui → Tapoter deux
fois, jamais → Bouton seulement). « Sommeil profond après » disparaît : la montre ne passe plus seule en
sommeil profond. Version 2.1 : les économies écran éteint se coupent une par une par l'outil USB (`eco`, voir
le README).

## Ce qui est gardé

Les réglages gardés dans la montre (partitions `nvs` et `nvsfactory` : Wi-Fi, cadran choisi…) ne sont pas
touchés : la commande n'écrit pas à ces adresses. La partition `model` (modèle vocal de Waveshare, à
`0x110000`) n'est pas touchée non plus.

## Revenir au programme d'origine

Voir le [README](../README.md), « 6. Revenir au programme d'origine de Waveshare » (avec sa propre copie,
ou avec l'image d'usine de Waveshare).

## Empreintes SHA-256

Vérifier avec `shasum -a 256 *.bin` (macOS, Linux) ou `certutil -hashfile atorwatch.bin SHA256` (Windows).

```
80c28dedb313f4fa893a7df284cf69616aa2e4a81f787d3cf1e0641207c43f6f  bootloader.bin
922bc52f1c5451bb6f8f12fc864696b5308283df69e54d3e82582459de044ade  partitions.bin
7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f  ota_data_initial.bin
07dabbae0640fafaae1e93da16ea80021f4fddd0e507be71f79de818a42ed074  atorwatch.bin
fb195b95c527f4a7c22e0fd5ba7591563ed5156a0ababf7be24bbd8246674732  storage.bin
```

## Compilation

- Version **3.1**, date : 17/12/2026 (trois jeux joués avec le poignet, Un petit bond, Casse-briques et Course, et
  un niveau à bulle ; mode jeu du capteur de mouvement, rendu à la fermeture).
- Version 3.0, date : 06/12/2026 (réglage Réveil à trois choix et réveil par le geste du poignet ; plus de
  sommeil profond automatique ; heure remise sur l'horloge RTC au rallumage ; lumière allumée après le dessin
  de l'heure ; AtorSpeed garde le dernier régime quand une trame manque ; carte microSD et application
  compagnon du téléphone retirées).
- Version 2.1, date : 03/12/2026 (sommeil profond corrigé : en 2.0, sur batterie, la montre redémarrait 0 à
  1 s après s'être endormie ; alimentation de l'écran gardée pendant le sommeil profond ; écran éteint : broches de l'écran et du son tenues pendant la veille
  légère, sorties inutilisées du circuit d'alimentation coupées, tactile en veille tout de suite ; historique
  de la batterie gardé pendant le sommeil profond ; commandes `diag`, `taches`, `eco`, `cycles`, `te`).
- Version 2.0, date : 02/12/2026 (veille légère enfin effective écran éteint, réveil par double appui du
  premier coup, 100 % à 4,16 V, sommeil profond, heure par Internet chaque nuit, cadrans sur fond noir).
- Source : le commit `e32ab0d` de ce dépôt (les commits suivants, jusqu'au tag `v3.1`, n'ajoutent que des captures
  d'écran, des retouches du README et `firmware/`), dans un clone neuf nommé `AtorWatch`. Seul `atorwatch.bin` a changé depuis la version 1.0 (29/11/2026) : `bootloader.bin`, `partitions.bin`,
  `ota_data_initial.bin` et `storage.bin` sont identiques octet pour octet.
- ESP-IDF v5.5.5, `sh tools/idf.sh build`, compilation reproductible (`CONFIG_APP_REPRODUCIBLE_BUILD=y`) :
  aucun chemin de la machine de compilation dans les fichiers. Deux clones neufs, dans deux dossiers
  différents, donnent le même `atorwatch.bin` (le nom du dossier du dépôt, `AtorWatch`, entre dans le
  programme : garder ce nom pour retrouver la même empreinte ; compiler dans un dossier dont le chemin
  ne passe pas par un lien symbolique, par exemple pas sous `/tmp` sur macOS).
- Version du programme écrite dans l'image : `3.1` (`esptool.py image_info atorwatch.bin`).
