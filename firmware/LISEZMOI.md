# Installer AtorWatch sans compiler

Ces fichiers ont été compilés depuis ce dépôt. Ils n'ont pas encore été essayés sur une montre après
compilation.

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
| `atorwatch.bin` | `0x200000` | le programme AtorWatch | 3 756 864 |
| `storage.bin` | `0xa00000` | partition `storage` (images, sons, polices) | 6 291 456 |

Ce sont exactement les fichiers et les adresses que `idf.py flash` écrit (d'après `build/flash_args`).

## Si la montre ne répond pas

Aucun port, ou esptool n'arrive pas à se connecter : **maintenir BOOT**, appuyer brièvement sur **PWR**
(ou rebrancher le câble), **relâcher BOOT**. La montre passe en mode chargement ; relancer la commande.
Fermer tout autre programme qui utilise le port (moniteur série).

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
e3de7850a53636f110bd3d12277f81ea0ae0641891adb5d72d2f85bec99bf646  atorwatch.bin
fb195b95c527f4a7c22e0fd5ba7591563ed5156a0ababf7be24bbd8246674732  storage.bin
```

## Compilation

- Date : 02/12/2026 (réveil par double appui, pourcentage de batterie selon la tension).
- Source : le commit `f9fa868` de ce dépôt, dans un clone neuf. Seul `atorwatch.bin` a changé depuis la
  version 1.0 (29/11/2026) : `bootloader.bin`, `partitions.bin`, `ota_data_initial.bin` et `storage.bin` sont
  identiques octet pour octet.
- ESP-IDF v5.5.5, `sh tools/idf.sh build`, compilation reproductible (`CONFIG_APP_REPRODUCIBLE_BUILD=y`) :
  aucun chemin de la machine de compilation dans les fichiers.
