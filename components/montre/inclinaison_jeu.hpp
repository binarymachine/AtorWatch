/*
 * Inclinaison gauche-droite du poignet comme commande d'un jeu (module commun aux jeux
 * commandés en penchant la montre : casse-briques, course en voiture).
 *
 * Fonctions pures (aucun appel à ESP-IDF ni à LVGL) : essayées sur le Mac par tests/test_casse_briques.cpp.
 *
 * Entrée : les mesures de l'accéléromètre (mg, REPÈRE DE L'ÉCRAN : geste::vers_ecran + geste_axes()),
 * environ toutes les 10 ms. Repère de l'écran (niveau_calcul.hpp) : x vers 3 h, y vers 12 h, z sort
 * de l'écran ; un accéléromètre immobile mesure +1 g vers le HAUT.
 *
 * CONVENTION DE SENS
 *  - angle() = -asin(x / |g|), en degrés : POSITIF quand le côté 3 h est plus BAS que le côté 9 h
 *    (la montre penche vers la droite). C'est l'opposé de pente_x du niveau (positive quand 3 h est
 *    plus haut). Il ne dépend pas de l'inclinaison avant-arrière (écran vers le visage ou à plat).
 *  - commande() > 0 : vers la DROITE de l'écran (côté 3 h). Pencher à droite = aller à droite.
 *  - Reglages::inverse retourne la commande (pas l'angle) : le sens n'a pas encore été vérifié
 *    sur la montre ; le jeu garde ce choix en NVS.
 *
 * NEUTRE : le capteur de la montre essayée est décalé de plusieurs degrés par rapport au boîtier
 * (jusqu'à 9°) et chacun tient son poignet à sa façon : « à plat » ne vaut jamais 0. Le milieu de la
 * commande est l'angle du poignet au moment où le jeu le décide :
 *  - suivre_neutre() : le neutre suit l'angle lissé (commande 0), par exemple balle posée sur la
 *    raquette en attendant le lancer ;
 *  - figer_neutre() : le neutre est gardé, égal à l'angle lissé d'il y a retard_neutre_ms (150 ms) :
 *    le coup de poignet qui lance la balle (et secoue la mesure) n'y entre pas. À appeler au
 *    lancer, donc à chaque nouvelle vie ou partie.
 *
 * COMMANDE : écart = angle - neutre ; dans la zone morte (±zone_morte_deg) : 0 ; au-delà, de 0 à ±1
 * sans saut (écart - zone morte) / (course - zone morte) ; saturée à ±1 au-delà de ±course_deg.
 *
 * LISSAGE : exponentiel, constante de temps tau_s (70 ms : commande vive, bruit réduit), calculé
 * avec le temps réel entre deux mesures. Mesure invalide (norme hors de norme_min_mg..norme_max_mg :
 * secousse, choc) : ignorée, l'angle reste le même. Après plus de trou_ms sans mesure valide, la
 * mesure suivante recale le lissage d'un coup (pas de retard sur une vieille valeur).
 *
 * MODE D'EMPLOI (dans la tâche qui lit le capteur toutes les 10 ms, sous un verrou partagé avec le
 * minuteur LVGL, voir montre_briques.cpp) :
 *     inclinaison::Inclinaison inc;              // un objet par jeu
 *     inclinaison::Reglages r; r.course_deg = ...; r.inverse = ...; inc.regler(r);
 *     inc.suivre_neutre();                       // au départ : le neutre suit le poignet
 *     // à chaque mesure : geste::vers_ecran(axes, capteur, e);
 *     inc.mesure(t_ms, e[0], e[1], e[2]);
 *     // dans le jeu : inc.figer_neutre() au début de la partie ou de la vie, puis
 *     float c = inc.commande();                  // -1 (gauche) … +1 (droite)
 *     // écran éteint, capteur rendu : inc.remettre_a_zero() puis suivre_neutre() au retour.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

namespace montre::inclinaison {

constexpr float COURSE_MIN_DEG = 6.0f;
constexpr float COURSE_MAX_DEG = 45.0f;
constexpr float COURSE_DEFAUT_DEG = 18.0f;

struct Reglages {
    float tau_s = 0.07f;            // constante de temps du lissage (s)
    float course_deg = COURSE_DEFAUT_DEG;   // écart au neutre qui donne ±1
    float zone_morte_deg = 1.0f;    // écart au neutre qui donne encore 0
    bool inverse = false;           // vrai : commande retournée
    int32_t norme_min_mg = 750;     // mesure valide : norme entre 0,75 et 1,30 g (la montre essayée
    int32_t norme_max_mg = 1300;    // mesure 1 052 mg immobile à plat)
    uint32_t retard_neutre_ms = 150;   // figer_neutre() : angle d'il y a tant de ms
    uint32_t trou_ms = 250;         // plus longtemps sans mesure valide : lissage recalé
};

// Commande pour un écart au neutre donné (degrés), sans le sens (inverse) : -1 à +1.
float commande_de(float ecart_deg, float course_deg, float zone_morte_deg);

// Angle gauche-droite brut d'une mesure (degrés, > 0 : 3 h plus bas). 0 si la mesure est nulle.
float angle_de(int32_t x, int32_t y, int32_t z);

class Inclinaison {
public:
    void regler(const Reglages &r);   // course bornée à COURSE_MIN_DEG..COURSE_MAX_DEG
    const Reglages &reglages() const { return _r; }
    void definir_course(float course_deg);
    void definir_inverse(bool inverse);
    // Oublie les mesures et le neutre (le neutre suit de nouveau) ; garde les réglages et les compteurs.
    void remettre_a_zero();
    // Une mesure (mg, repère de l'écran). Faux : mesure ignorée (invalide).
    bool mesure(uint32_t t_ms, int32_t x, int32_t y, int32_t z);
    void suivre_neutre();
    void figer_neutre();

    bool pret() const { return _pret; }              // au moins une mesure valide
    bool neutre_suit() const { return _suit; }
    float angle() const { return _angle; }            // lissé (degrés)
    float angle_brut() const { return _brut; }        // dernière mesure valide (degrés)
    float neutre() const { return _neutre; }
    float ecart() const { return _angle - _neutre; }
    float commande() const;                           // -1 … +1 (> 0 : droite), 0 si pas prêt
    uint32_t valides() const { return _valides; }
    uint32_t invalides() const { return _invalides; }

private:
    static constexpr int HISTO = 32;   // angles lissés gardés (320 ms à 100 mesures par seconde)
    Reglages _r;
    bool _pret = false;
    bool _suit = true;
    bool _a_prendre = false;           // figé avant toute mesure : neutre = première mesure valide
    float _angle = 0.0f;
    float _brut = 0.0f;
    float _neutre = 0.0f;
    uint32_t _dernier_ms = 0;
    uint32_t _valides = 0;
    uint32_t _invalides = 0;
    float _histo_angle[HISTO] = {};
    uint32_t _histo_t[HISTO] = {};
    int _histo_n = 0;                  // entrées remplies (jusqu'à HISTO)
    int _histo_i = 0;                  // prochaine place
};

} // namespace montre::inclinaison
