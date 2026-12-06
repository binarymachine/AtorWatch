/*
 * Réveil par le geste du poignet (décision seulement).
 *
 * Fonctions pures (aucun appel à ESP-IDF) : essayées sur le Mac par tests/test_geste_trames.cpp.
 * Écran éteint, le capteur de mouvement QMI8658 (accéléromètre seul, basse consommation)
 * réveille le processeur quand la montre bouge (« Wake on Motion »). La tâche de veille lit
 * alors l'accélération pendant un court instant et donne chaque mesure à Decision : l'écran ne
 * se rallume que si la montre est tournée vers le visage (écran vers le haut, haut de l'écran
 * relevé vers le porteur, pas trop penchée sur le côté) et presque immobile, plusieurs mesures
 * de suite. Sinon le geste est ignoré (compté).
 *
 * Repère de l'écran (en mg, 1000 mg = 1 g ; un accéléromètre immobile mesure +1 g vers le haut) :
 *   x : vers 3 h (bord droit de l'écran) ; y : vers 12 h (haut de l'écran) ; z : sort de l'écran.
 *   Montre posée à plat écran vers le haut : x = 0, y = 0, z = +1000.
 *   Montre regardée (bras devant la poitrine, haut de l'écran relevé) : z > 0 et y > 0.
 * Le passage des axes du capteur à ceux de l'écran (Axes) dépend du montage du capteur sur la
 * carte : réglable par l'outil USB (« geste axes »), à vérifier sur la montre.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace montre::geste {

struct Seuils {
    int16_t z_min_mg = 300;       // écran vers le haut : penché de 72° au plus
    int16_t y_min_mg = 200;       // haut de l'écran relevé d'au moins 12° (100 laissait passer la montre presque à plat)
    int16_t x_max_mg = 550;       // penché sur le côté de 33° au plus (800, soit 53°, laissait passer les mains sur le volant)
    int16_t norme_min_mg = 850;   // montre immobile : entre 0,85 et 1,15 g (l'écran s'allume quand la position est TENUE)
    int16_t norme_max_mg = 1150;
    uint8_t mesures = 4;          // 4 mesures immobiles en position de suite (≈ 200 ms à 21 Hz) ; 5 regards sur 6 au réglage
    uint16_t fenetre_ms = 2500;   // Temps laissé au geste après le réveil (1200 avant)
    uint8_t wom_mg = 100;         // seuil du réveil par le mouvement (mg) ; 200 essayé : réveil trop tard, gestes refusés
};

// Vrai si la montre est en position de lecture (mesure dans le repère de l'écran, en mg).
bool position_lecture(const Seuils &s, int32_t x, int32_t y, int32_t z);

// « arriver en position ». Début du geste = les MESURES_DEBUT premières mesures valables
// après le réveil par le capteur (≈ 150 ms à 21 Hz). Si UNE d'elles est déjà tournée vers le visage
// (debut_en_position), la montre y était déjà (mains posées sur le volant ou le bureau) : geste refusé
// tout de suite, rien d'autre n'est mesuré. Le geste n'est donc accepté que si la montre ARRIVE en
// position : hors position au début, puis position de lecture `mesures` fois de suite.
// debut_en_position : mêmes angles que position_lecture, SANS la norme (une vibration ne la cache pas)
// et un peu plus large sur le côté (x) et vers l'avant (z) de MARGE_DEBUT_MG (≈ 6°), pour qu'une montre
// posée tout près de la limite ne passe pas pour « arrivée » au gré des vibrations. Pas de marge sur y :
// une montre à plat (y ≈ 0, clavier, table) qu'on relève pour lire doit toujours rallumer l'écran.
// Une mesure dont la norme est sous NORME_VALIDE_MG (registres encore à 0) ne compte pas dans le début.
constexpr uint8_t MESURES_DEBUT = 3;
constexpr int32_t NORME_VALIDE_MG = 300;
constexpr int32_t MARGE_DEBUT_MG = 100;
// Essai au poignet (7 refus « déjà en position » sur 7 vrais gestes quand UNE mesure suffisait) : un vrai
// geste est rapide (≈ 0,5 s), une des premières mesures tombait déjà en position. On ne refuse plus que si
// les MESURES_DEBUT premières mesures sont TOUTES en position (mains posées sur le volant ou le bureau) ;
// un bras qui arrive a au moins sa première mesure hors position, le geste continue alors normalement.
// Limite connue (essais sur le Mac, vibrations avec à-coups de 450 mg) : environ 4 à 8 % des réveils au volant
// peuvent encore rallumer l'écran, contre presque tous sans cette règle (247 rallumages en 6 h au poignet).
bool debut_en_position(const Seuils &s, int32_t x, int32_t y, int32_t z);

enum class Resultat : uint8_t {
    ATTENTE = 0,     // continuer à mesurer
    ACCEPTE,         // rallumer l'écran
    REFUSE,          // geste ignoré (fenêtre écoulée sans position de lecture, ou déjà en position au début)
};

class Decision {
public:
    void commencer(uint32_t t_ms, const Seuils &s);
    Resultat mesure(uint32_t t_ms, int32_t x, int32_t y, int32_t z);
    // Fin de la fenêtre sans nouvelle mesure (capteur illisible) : refus.
    Resultat temps(uint32_t t_ms);
    bool en_cours() const { return _en_cours; }
    void arreter() { _en_cours = false; }
    uint32_t mesures_vues() const { return _vues; }
    // Dernier refus parce que la montre était déjà en position de lecture au début.
    bool deja_en_position() const { return _deja; }

private:
    Seuils _s;
    bool _en_cours = false;
    uint32_t _debut_ms = 0;
    uint32_t _bonnes = 0;
    uint32_t _vues = 0;
    uint32_t _debut = 0;    // Mesures valables du début déjà vues
    uint32_t _debut_en_pos = 0;          // mesures du début en position
    bool _deja = false;
};

// Passage des axes du capteur (0 = X, 1 = Y, 2 = Z) à ceux de l'écran (x, y, z).
struct Axes {
    uint8_t source[3] = {1, 0, 2};   // écran x = capteur Y, écran y = capteur X, écran z = capteur Z
    int8_t signe[3] = {1, 1, -1};    // … et z inversé (voir montre_geste.cpp : d'après Gravitysphere)
};

// Texte « y,x,-z » : trois axes du capteur, chacun une seule fois, signe « - » facultatif.
bool lire_axes(const char *texte, Axes &axes);
void ecrire_axes(const Axes &axes, char *texte, size_t taille);
void vers_ecran(const Axes &axes, const int32_t capteur[3], int32_t ecran[3]);

} // namespace montre::geste
