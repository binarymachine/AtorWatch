/*
 * « Un petit bond » : jeu de course à obstacles (règles seulement).
 *
 * Fonctions pures (aucun appel à ESP-IDF ni à LVGL) : essayées sur le Mac par tests/test_jeu_course.cpp.
 * L'écran (montre_jeu.cpp) ne fait que montrer l'état de la partie et lui passer le temps écoulé,
 * les sauts demandés (coup de poignet ou toucher) et les mesures de l'accéléromètre.
 *
 * Repère du jeu : x en px depuis le bord gauche de l'écran ; hauteur en px au-dessus du sol (0 = au
 * sol, vers le haut positive). Le personnage reste à x fixe ; les obstacles viennent de la droite.
 * Toutes les tailles viennent des Params (tailles des images lues dans leur en-tête par l'écran).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

namespace montre::jeu {

enum class Etat : uint8_t {
    ATTENTE = 0,    // « prêt » : rien ne bouge, un saut commence la partie
    EN_JEU,
    PERDU,          // un saut (après pause_perdu_s) recommence une partie
};

constexpr int NB_TYPES = 3;         // 0 petit, 1 haut, 2 large
constexpr int MAX_OBSTACLES = 4;    // obstacles en même temps au plus (pas d'allocation)

struct Taille {
    float l = 0.0f;
    float h = 0.0f;
};

struct Params {
    // Tailles des images (px).
    Taille perso;
    Taille obstacles[NB_TYPES];
    float largeur_ecran = 410.0f;   // les obstacles entrent par ce bord
    float perso_x = 40.0f;          // bord gauche de l'image du personnage
    float marge = 8.0f;             // boîtes de collision rentrées de tant de px de chaque côté
    // Saut : hauteur maximale = impulsion² / (2 × gravité) ≈ 149 px ; durée = 2 × impulsion / gravité ≈ 0,74 s.
    float gravite = 2150.0f;        // px/s²
    float impulsion = 800.0f;       // px/s, vers le haut
    float tampon_saut_s = 0.12f;    // saut demandé juste avant l'atterrissage : fait à l'atterrissage
    // Défilement.
    float vitesse_min = 260.0f;     // px/s au départ
    float vitesse_max = 520.0f;     // plafond
    float acceleration = 2.5f;      // px/s par seconde (plafond atteint en ≈ 104 s)
    // Écart entre deux obstacles (bord à bord), en temps à la vitesse courante : un saut complet,
    // plus ecart_sol_s au sol, plus un hasard de 0 à ecart_hasard_s.
    float ecart_sol_s = 0.35f;
    float ecart_hasard_s = 0.8f;
    float premier_s = 1.2f;         // temps avant le premier obstacle
    float pause_perdu_s = 0.6f;     // après une chute, les sauts sont ignorés ce temps-là
    float px_par_point = 20.0f;     // score = distance / px_par_point
    bool generer = true;            // faux : aucun obstacle tiré au hasard (essais : placer_obstacle)
};

struct Obstacle {
    float x = 0.0f;                 // bord gauche de l'image
    uint8_t type = 0;
    bool actif = false;
};

// Générateur pseudo-aléatoire à graine (xorshift32) : même graine, même partie.
class Hasard {
public:
    explicit Hasard(uint32_t graine = 1) { semer(graine); }
    void semer(uint32_t graine) { _x = graine != 0 ? graine : 0x9E3779B9u; }
    uint32_t suivant();
    float entre0et1();              // [0, 1)
    uint32_t moins_que(uint32_t n); // [0, n)

private:
    uint32_t _x = 1;
};

class Partie {
public:
    void initialiser(const Params &p, uint32_t graine);
    void commencer();               // nouvelle partie, en jeu (record gardé)
    // Saut demandé (coup de poignet ou toucher). En attente ou perdu : commence une partie (et saute).
    // En l'air : gardé tampon_saut_s, fait à l'atterrissage. Vrai si la demande est prise.
    bool sauter();
    void avancer(float dt_s);

    Etat etat() const { return _etat; }
    float hauteur() const { return _h; }             // pieds du personnage au-dessus du sol (px)
    float vitesse_verticale() const { return _vy; }  // px/s, > 0 en montant
    bool en_l_air() const { return _en_l_air; }
    float vitesse() const { return _vitesse; }
    float distance() const { return _distance; }
    uint32_t score() const;
    uint32_t record() const { return _record; }
    void definir_record(uint32_t r) { _record = r; }
    // Vrai une fois après une partie qui a battu le record (à garder en NVS).
    bool prendre_record_battu();
    uint32_t sauts() const { return _sauts; }
    float temps_perdu() const { return _temps_perdu; }
    const Obstacle &obstacle(int i) const { return _obs[i]; }
    const Params &params() const { return _p; }
    float hauteur_max() const;      // sommet du saut (px)
    float duree_saut() const;       // temps en l'air (s)

    // Essais : un obstacle posé à la main (bord gauche en x). Faux s'il n'y a plus de place.
    bool placer_obstacle(int type, float x);
    // Vrai si le personnage touche cet obstacle (boîtes rentrées de la marge).
    bool touche(const Obstacle &o) const;

private:
    void tirer_obstacle();
    float ecart_suivant();

    Params _p;
    Hasard _hasard;
    Etat _etat = Etat::ATTENTE;
    float _h = 0.0f;
    float _vy = 0.0f;
    bool _en_l_air = false;
    float _tampon = 0.0f;
    float _vitesse = 0.0f;
    float _distance = 0.0f;
    float _prochain_x = 0.0f;       // bord gauche du prochain obstacle (défile avec le sol)
    float _temps_perdu = 0.0f;
    uint32_t _record = 0;
    bool _record_battu = false;
    uint32_t _sauts = 0;
    Obstacle _obs[MAX_OBSTACLES];
};

/* --- Détecteur du coup de poignet --- */
// Mesures de l'accéléromètre (mg, repère de l'écran) environ toutes les 10 ms. Un coup = la norme de
// l'accélération (filtre médian sur 3 mesures) dépasse la gravité (moyenne lente de la norme, ≈ 1 g
// quelle que soit l'orientation) d'au moins seuil_mg ; puis rien pendant refractaire_ms, et tant que
// l'écart n'est pas redescendu sous la moitié du seuil (un coup = un saut).
constexpr int SEUIL_MIN_MG = 150;
constexpr int SEUIL_MAX_MG = 3000;
constexpr int SEUIL_DEFAUT_MG = 300;   // réglé sur un vrai coup de poignet (500 n'était pas assez sensible)
constexpr uint32_t REFRACTAIRE_DEFAUT_MS = 300;

class DetecteurCoup {
public:
    void regler(int seuil_mg, uint32_t refractaire_ms = REFRACTAIRE_DEFAUT_MS);
    void remettre_a_zero();         // garde le réglage et les compteurs, oublie les mesures
    // Vrai : un coup de poignet (saut).
    bool mesure(uint32_t t_ms, int32_t x, int32_t y, int32_t z);
    int seuil_mg() const { return _seuil; }
    int ecart_mg() const { return _ecart; }         // dernier écart filtré à la gravité
    int pic_max_mg() const { return _pic_max; }     // plus grand écart vu (réglage du seuil)
    void oublier_pic() { _pic_max = 0; }
    uint32_t coups() const { return _coups; }

private:
    int _seuil = SEUIL_DEFAUT_MG;
    uint32_t _refractaire_ms = REFRACTAIRE_DEFAUT_MS;
    int32_t _normes[3] = {0, 0, 0};
    int _n = 0;                     // mesures reçues (jusqu'à 3)
    float _gravite = 1000.0f;       // moyenne lente de la norme (mg)
    int _ecart = 0;
    int _pic_max = 0;
    bool _arme = true;
    uint32_t _dernier_ms = 0;
    uint32_t _coups = 0;
};

} // namespace montre::jeu
