/*
 * Jeu de casse-briques (règles seulement).
 *
 * Fonctions pures (aucun appel à ESP-IDF ni à LVGL) : essayées sur le Mac par tests/test_casse_briques.cpp.
 * L'écran (montre_briques.cpp) montre l'état de la partie et lui passe le temps écoulé, la commande
 * de la raquette (inclinaison du poignet, -1 à +1, ou position du doigt) et les lancers (coup de
 * poignet ou appui).
 *
 * Repère : celui de l'écran, en px : x vers la droite, y vers le BAS (y = 0 en haut de l'écran).
 * Terrain : gauche..droite, haut..bas ; la balle rebondit sur les murs (gauche, droite) et le plafond
 * (haut) ; elle est perdue quand elle passe sous bas. Briques en grille de COLONNES colonnes et
 * RANGEES rangées au plus (dispositions des niveaux : casse_briques.cpp), une couleur par rangée.
 *
 * Balle : vitesse constante dans un niveau (vitesse_base + vitesse_par_niveau × (niveau - 1), bornée
 * à vitesse_max) ; chaque tour est coupé en sous-pas de pas_max_px au plus (ni brique ni raquette
 * traversée, même à la vitesse maximale avec un tour de 100 ms) ; rebond sur une brique du bon côté
 * (face touchée, ou coin : symétrie autour de la direction coin → centre de la balle) ; sur la
 * raquette, l'angle de sortie dépend de l'endroit touché (centre : vers le haut, bords : jusqu'à
 * angle_raquette_max_deg de la verticale). Après chaque rebond, la direction est gardée entre
 * angle_min_horizontal_deg de l'horizontale et angle_min_vertical_deg de la verticale : jamais de
 * trajectoire presque horizontale (allers-retours sans fin entre les murs) ni verticale (balle qui
 * ne ferait que monter et descendre).
 *
 * Raquette : sa position (centre) va vers la cible (commande ou doigt) à raquette_vitesse_max au
 * plus. Pendant PRET, la balle est posée sur la raquette ; elle part au lancer.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

#include "jeu_course.hpp"   // jeu::Hasard

namespace montre::briques {

constexpr int COLONNES = 7;
constexpr int RANGEES = 6;
constexpr int MAX_BRIQUES = COLONNES * RANGEES;
constexpr int NB_DISPOSITIONS = 5;      // dispositions qui tournent : niveau 6 = disposition du niveau 1, plus vite
constexpr int NB_COULEURS = 6;

enum class Etat : uint8_t {
    PRET = 0,       // balle posée sur la raquette : un lancer la fait partir
    EN_JEU,
    NIVEAU_FINI,    // pause (pause_niveau_s), puis niveau suivant, PRET
    FIN,            // plus de vies : un lancer (après pause_fin_s) commence une nouvelle partie (PRET)
};

// Dernier contact de la balle (essais, outil USB).
enum class Contact : uint8_t {
    AUCUN = 0,
    MUR,
    PLAFOND,
    BRIQUE_FACE,    // dessus ou dessous d'une brique
    BRIQUE_COTE,    // côté gauche ou droit
    BRIQUE_COIN,
    RAQUETTE,
    RAQUETTE_COTE,
    PERDUE,
};

struct Params {
    // Terrain (px, repère de l'écran).
    float gauche = 24.0f;
    float droite = 386.0f;
    float haut = 72.0f;
    float bas = 490.0f;             // balle perdue quand son centre passe dessous
    // Briques : grille centrée entre gauche et droite, première rangée en grille_y.
    float grille_y = 100.0f;
    float brique_l = 48.0f;
    float brique_h = 16.0f;
    float ecart_x = 4.0f;
    float ecart_y = 6.0f;
    // Balle.
    float balle_r = 6.0f;
    float vitesse_base = 240.0f;    // px/s au niveau 1
    float vitesse_par_niveau = 30.0f;
    float vitesse_max = 420.0f;     // plafond (atteint au niveau 7)
    float pas_max_px = 3.0f;        // sous-pas : la moitié du rayon de la balle
    float angle_raquette_max_deg = 60.0f;   // sortie au bord de la raquette (depuis la verticale)
    float angle_min_vertical_deg = 12.0f;   // jamais plus près de la verticale
    float angle_min_horizontal_deg = 22.0f; // jamais plus près de l'horizontale
    float lancer_min_deg = 15.0f;   // départ de la balle : entre 15° et 35° de la verticale,
    float lancer_max_deg = 35.0f;   // à gauche ou à droite (hasard)
    // Raquette (y = haut de la raquette).
    float raquette_l = 76.0f;
    float raquette_h = 12.0f;
    float raquette_y = 432.0f;
    float raquette_vitesse_max = 900.0f;    // px/s : traverse le terrain en 0,4 s
    // Parties.
    int vies = 3;
    float pause_vie_s = 0.6f;       // après une balle perdue, lancers ignorés ce temps-là
    float pause_niveau_s = 1.5f;    // « Niveau 2 » affiché, puis balle posée
    float pause_fin_s = 1.0f;       // après la fin, lancers ignorés ce temps-là
    uint32_t points_rangee_bas = 10;   // brique de la rangée du bas : 10 points, +5 par rangée au-dessus
    uint32_t points_par_rangee = 5;
    uint32_t bonus_niveau = 100;    // × numéro du niveau fini
};

struct Brique {
    float x = 0.0f;                 // coin haut gauche
    float y = 0.0f;
    uint8_t couleur = 0;            // 0 … NB_COULEURS - 1
    bool vivante = false;
};

// Disposition d'un niveau : RANGEES chaînes de COLONNES caractères, '#' = brique, '.' = vide.
const char *const *disposition(int n);   // n de 0 à NB_DISPOSITIONS - 1
int briques_disposition(int n);

class Partie {
public:
    void initialiser(const Params &p, uint32_t graine);   // niveau 1, PRET, record gardé
    void nouvelle_partie();          // score 0, vies pleines, niveau 1, PRET
    // Lancer (coup de poignet, appui) : PRET → EN_JEU ; FIN → nouvelle partie (PRET). Vrai si pris.
    bool lancer();
    // Cible de la raquette : commande -1 (tout à gauche) … +1 (tout à droite), ou centre en px.
    void viser_commande(float c);
    void viser_x(float x);
    void avancer(float dt_s);

    Etat etat() const { return _etat; }
    int niveau() const { return _niveau; }
    int vies() const { return _vies; }
    uint32_t score() const { return _score; }
    uint32_t record() const { return _record; }
    void definir_record(uint32_t r) { _record = r; }
    bool prendre_record_battu();     // vrai une fois après une partie qui a battu le record
    int briques_restantes() const { return _restantes; }
    const Brique &brique(int i) const { return _briques[i]; }
    float balle_x() const { return _bx; }
    float balle_y() const { return _by; }
    float balle_vx() const { return _vx; }
    float balle_vy() const { return _vy; }
    float vitesse() const;           // vitesse de la balle au niveau en cours (px/s)
    float raquette_x() const { return _rx; }    // centre
    float raquette_cible() const { return _cible; }
    float raquette_min() const;      // centre tout à gauche / tout à droite
    float raquette_max() const;
    float temps_etat() const { return _temps_etat; }
    Contact dernier_contact() const { return _contact; }
    uint32_t rebonds_raquette() const { return _rebonds_raquette; }
    uint32_t briques_cassees() const { return _cassees; }
    const Params &params() const { return _p; }
    float brique_x(int colonne) const;
    float brique_y(int rangee) const;

    // Essais : niveau chargé à la main ; balle posée en jeu avec une vitesse ; briques vidées ou posées.
    void charger_niveau(int niveau);
    void poser_balle(float x, float y, float vx, float vy);
    void vider_briques();
    void poser_brique(int colonne, int rangee);
    void poser_raquette(float x);    // centre, cible comprise

private:
    void preparer_vie();             // balle sur la raquette, PRET
    void pas(float dt);              // un sous-pas
    bool collision_briques();
    void collision_raquette();
    void normaliser();               // vitesse du niveau, angle borné
    void perdre_vie();

    Params _p;
    jeu::Hasard _hasard;
    Etat _etat = Etat::PRET;
    int _niveau = 1;
    int _vies = 3;
    uint32_t _score = 0;
    uint32_t _record = 0;
    bool _record_battu = false;
    int _restantes = 0;
    Brique _briques[MAX_BRIQUES];
    float _bx = 0.0f, _by = 0.0f, _vx = 0.0f, _vy = 0.0f;
    float _rx = 0.0f, _cible = 0.0f;
    float _temps_etat = 0.0f;
    Contact _contact = Contact::AUCUN;
    uint32_t _rebonds_raquette = 0;
    uint32_t _cassees = 0;
};

// Joueur de démonstration (mode démo de l'application, essais) : cible de la raquette pour renvoyer
// la balle vers une brique restante. À donner à viser_x à chaque tour.
float cible_demo(const Partie &p);

} // namespace montre::briques
