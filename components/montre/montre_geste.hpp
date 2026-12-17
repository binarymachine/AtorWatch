/*
 * Réveil par le geste du poignet, liens entre le capteur (montre_geste.cpp), la veille
 * (montre_veille.cpp) et l'outil USB (montre_debug.cpp). En-tête privé du composant « montre ».
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

#include "driver/gpio.h"
#include "geste_poignet.hpp"

namespace montre {

// Sortie d'interruption du QMI8658 reliée à l'ESP32-S3 (schéma Waveshare : GPIO21, broche RTC).
constexpr gpio_num_t GPIO_GESTE_INT = GPIO_NUM_21;

/* --- Capteur de mouvement QMI8658 (montre_geste.cpp) --- */
// Accéléromètre seul en basse consommation (gyroscope coupé) et réveil par le mouvement (« Wake on
// Motion ») sur la sortie INT choisie. Faux si le capteur ne répond pas.
bool geste_capteur_armer();
// Capteur arrêté (réveil par le mouvement retiré, accéléromètre et gyroscope coupés, horloge
// arrêtée, sorties INT inactives) : comme bsp_imu_sommeil().
void geste_capteur_couper();
bool geste_capteur_actif();
// En « Wake on Motion », le QMI8658A ne sort AUCUNE mesure (registres de données et
// horodatage à 0, vu sur la montre). Pour mesurer le geste, le réveil par le mouvement est retiré
// (accéléromètre seul, mêmes 21 Hz basse consommation) jusqu'au prochain geste_capteur_armer().
// Attend la première mesure (100 ms au plus). Faux si le capteur ne répond pas ou est arrêté.
bool geste_capteur_mode_mesure();
bool geste_capteur_en_mesure();
// Une mesure de l'accélération (mg, axes du capteur). Faux si illisible ou capteur arrêté.
bool geste_capteur_lire(int32_t capteur_mg[3]);
// Mode jeu (jeux et niveau à bulle), écran allumé seulement : accéléromètre seul ±4 g à 128 Hz,
// sans réveil par le mouvement. Faux si l'écran est éteint, si le capteur est armé pour le réveil
// ou s'il ne répond pas. geste_capteur_armer() et geste_capteur_couper() mettent fin au mode jeu.
bool geste_capteur_mode_jeu();
bool geste_capteur_en_jeu();
// Une mesure en mode jeu (mg, axes du capteur, échelle ±4 g). Faux hors du mode jeu ou si illisible.
bool geste_capteur_lire_jeu(int32_t capteur_mg[3]);
// Fin du mode jeu : capteur arrêté (état attendu écran allumé), seulement s'il est encore en mode jeu.
void geste_capteur_fin_jeu();
// STATUS1 du capteur (lu : efface l'indication de mouvement) ; -1 si illisible.
int geste_capteur_statut();
// Réglages (NVS « montre » / « geste_reg ») : seuils de la décision et axes.
geste::Seuils geste_seuils();
geste::Axes geste_axes();
// Essais (outil USB, non gardés) : tactile en hibernation écran éteint (« Geste du poignet » et
// « Bouton seulement ») ; sortie INT du capteur utilisée (1 ou 2).
bool geste_hiberner_tactile();
// Outil USB : « geste … » (voir montre_geste.cpp).
void geste_commande(const char *arg);

/* --- Veille (montre_veille.cpp) --- */
struct GesteInfos {
    bool capteur_actif = false;
    bool broche_armee = false;      // GPIO21 armée comme réveil de la veille légère
    bool fenetre = false;           // mesure du geste en cours
    int niveau_broche = -1;         // niveau de GPIO21 maintenant
    uint32_t interruptions = 0;     // réveils par le capteur vus (depuis le démarrage)
    uint32_t fenetres = 0;          // gestes examinés (capteur ou simulés)
    uint32_t acceptes = 0;
    uint32_t refuses = 0;
    uint32_t echecs_capteur = 0;    // armement refusé ou mesures illisibles
    uint32_t deja = 0;              // Refusés, montre déjà en position au début du geste
    uint32_t delai_ms = 0;          // Interruption du capteur → 1re mesure (dernier geste)
    uint32_t delai_max_ms = 0;      // … et le plus long depuis le démarrage
    int32_t derniere[3] = {0, 0, 0};   // dernière mesure, repère de l'écran (mg)
};
GesteInfos veille_geste_infos();
// Outil USB : geste simulé écran éteint (accepté : bras qui arrive puis montre tournée vers le visage ;
// refusé : montre à plat). Faux si l'écran est allumé.
bool veille_geste_simuler(bool accepte);
// Geste simulé « déjà en position » (mains sur le volant) : refusé dès le début.
bool veille_geste_simuler_deja();

} // namespace montre
