/*
 * Jeu « Course » (règles seulement) : une Clio II grise, vue de derrière, sur une
 * route de trois voies ; on penche le poignet pour changer de voie, on double des voitures plus lentes,
 * la vitesse monte, le score est la distance parcourue.
 *
 * Fonctions pures (aucun appel à ESP-IDF ni à LVGL) : essayées sur le Mac par tests/test_course_auto.cpp.
 * L'écran (montre_course.cpp) montre l'état de la partie et lui passe le temps écoulé, la cible de la
 * Clio (commande de l'inclinaison, -1 à +1, ou position voulue par le doigt) et les départs (coup de
 * poignet ou appui).
 *
 * Repère : celui de l'écran, en px : x vers la droite, y vers le BAS (y = 0 en haut de l'écran).
 * Route : de bord_gauche à bord_droit, NB_VOIES voies de même largeur (100 px par défaut, centres à
 * 105, 205 et 305). Une voiture est représentée par sa CAISSE (voiture_l × voiture_h, la même pour
 * toutes) : x = centre de la caisse, y = HAUT de la caisse ; l'écran centre chaque image sur sa caisse.
 *
 * La route reste immobile : seuls les marquages et le décor (defilement(), px à la vitesse de la Clio),
 * les autres voitures (vitesse relative : (vitesse - trafic_kmh) × px_par_kmh) et la Clio (de côté)
 * bougent.
 *
 * Clio du joueur : en bas (haut de la caisse à joueur_haut) ; position latérale CONTINUE, qui va vers
 * la cible à vitesse_laterale_max au plus ; bloquée aux bords de la route (toucher le bord n'est pas
 * un accident). Commande -1 … +1 = d'un bord à l'autre.
 *
 * Trafic : toutes les autres voitures roulent à la même vitesse (trafic_kmh) : leurs écarts ne changent
 * jamais une fois posées, ce qui permet de garantir le passage. Elles arrivent par « lignes » : une ou
 * deux voitures à la même hauteur, jamais trois (il reste toujours une voie libre). Entre deux lignes,
 * l'écart vertical laisse le temps de passer de n'importe quelle voie libre de la première à la voie
 * libre la plus proche de la seconde : écart ≥ voiture_h + vitesse relative × (reaction_s + distance
 * latérale / vitesse_laterale_max), la vitesse relative étant estimée horizon_s plus tard (la vitesse
 * monte). Au plus MAX_VOITURES à l'écran : une ligne attend qu'il y ait de la place (l'écart ne fait
 * que grandir). Couleur tirée au hasard parmi NB_COULEURS.
 *
 * Accident : la caisse de la Clio, rentrée de marge px de chaque côté, touche la caisse d'une voiture.
 * Score = distance parcourue / metres_par_point (un point tous les 10 m) ; voitures doublées comptées
 * (une voiture est doublée quand le haut de sa caisse passe sous le bas de celle de la Clio).
 *
 * Chaque tour est coupé en sous-pas de pas_max_s au plus (aucune voiture traversée, même avec un tour
 * de 100 ms à la vitesse maximale). Aucune allocation.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

#include "jeu_course.hpp"   // jeu::Hasard

namespace montre::course {

constexpr int NB_VOIES = 3;
constexpr int MAX_VOITURES = 3;     // voitures du trafic à l'écran au plus (pas d'allocation)
constexpr int NB_COULEURS = 4;      // rouge, bleu, jaune, vert (images course-auto-1 à 4)

enum class Etat : uint8_t {
    PRET = 0,       // Clio au milieu, rien ne bouge : un départ commence la partie
    EN_JEU,
    PERDU,          // accident : un départ (après pause_perdu_s) recommence une partie
};

struct Params {
    // Route (px, repère de l'écran).
    float bord_gauche = 55.0f;
    float bord_droit = 355.0f;      // 3 voies de 100 px
    float apparition_y = -112.0f;   // haut de la caisse d'une voiture qui arrive (image encore cachée)
    float bas_ecran = 502.0f;       // voiture partie quand le haut de sa caisse passe dessous
    // Caisse d'une voiture (px) : la même pour la Clio et le trafic.
    float voiture_l = 72.0f;
    float voiture_h = 98.0f;
    float joueur_haut = 343.0f;     // haut de la caisse de la Clio (image de 124 px dont le haut est à 330)
    float marge = 6.0f;             // caisse de la Clio rentrée de tant de px de chaque côté (accident)
    float vitesse_laterale_max = 520.0f;   // px/s : une voie en 0,19 s, d'un bord à l'autre en 0,44 s
    // Vitesses (km/h) ; défilement (px/s) = vitesse × px_par_kmh.
    float vitesse_depart_kmh = 80.0f;
    float vitesse_max_kmh = 240.0f;
    float acceleration_kmh_s = 1.0f;       // jusqu'au palier (200 km/h atteints en 2 min)
    float vitesse_palier_kmh = 200.0f;     // au-delà, la vitesse monte plus doucement : à 240 km/h une voiture met 0,6 s
    float acceleration_haute_kmh_s = 0.25f; // de l'écran à la Clio, il faut laisser le temps d'y arriver (240 après 4 min 40 s)
    float trafic_kmh = 40.0f;              // vitesse des autres voitures (toutes la même)
    float px_par_kmh = 3.0f;               // trafic : 120 px/s au départ, 600 px/s au plafond
    float metres_par_point = 10.0f;        // score = distance (m) / metres_par_point
    // Trafic.
    float premier_s = 1.5f;         // temps avant la première ligne
    float reaction_s = 0.45f;       // temps de réaction laissé au joueur entre deux lignes
    float ecart_hasard_s = 1.0f;    // écart en plus entre deux lignes : de 0 à tant de secondes
    float double_depart = 0.2f;     // probabilité d'une ligne de deux voitures au départ…
    float double_max = 0.5f;        // … et à la vitesse maximale (proportionnelle entre les deux)
    float horizon_s = 10.0f;        // vitesse relative de l'écart estimée tant de secondes plus tard
    // Divers.
    float pause_perdu_s = 1.0f;     // après un accident, départs ignorés ce temps-là
    float pas_max_s = 0.01f;        // sous-pas
    float virage_tau_s = 0.06f;     // lissage de la vitesse latérale (image « tourne »)
    float virage_seuil = 80.0f;     // px/s : au-delà, la Clio tourne (image de côté)
    bool generer = true;            // faux : aucun trafic tiré au hasard (essais : placer_voiture)
};

struct Voiture {
    float x = 0.0f;                 // centre de la caisse
    float y = 0.0f;                 // haut de la caisse
    uint8_t voie = 0;
    uint8_t couleur = 0;            // 0 … NB_COULEURS - 1
    uint32_t ligne = 0;             // numéro de la ligne (voitures posées ensemble : même numéro)
    bool active = false;
    bool doublee = false;
};

class Partie {
public:
    void initialiser(const Params &p, uint32_t graine);   // PRET, record gardé (0 au premier appel)
    void nouvelle_partie();          // PRET : Clio au milieu, aucune voiture, compteurs à zéro
    // Départ (coup de poignet, appui) : PRET → EN_JEU ; PERDU (après la pause) → nouvelle partie EN_JEU.
    bool lancer();
    // Cible de la Clio : commande -1 (bord gauche) … +1 (bord droit), ou centre en px.
    void viser_commande(float c);
    void viser_x(float x);
    void avancer(float dt_s);

    Etat etat() const { return _etat; }
    float vitesse_kmh() const { return _vitesse; }
    float vitesse_relative() const;  // px/s : descente des autres voitures
    float defilement() const { return _defilement; }  // px parcourus (marquages, bornes)
    float distance_m() const { return _distance_m; }
    uint32_t score() const;
    uint32_t record() const { return _record; }
    void definir_record(uint32_t r) { _record = r; }
    bool prendre_record_battu();     // vrai une fois après une partie qui a battu le record
    uint32_t doublees() const { return _doublees; }
    int voitures_actives() const;
    const Voiture &voiture(int i) const { return _voitures[i]; }
    uint32_t lignes() const { return _lignes; }      // lignes posées depuis le début de la partie
    float joueur_x() const { return _x; }            // centre de la caisse
    float joueur_cible() const { return _cible; }
    float joueur_vx() const { return _vx_lisse; }    // px/s (lissée)
    int virage() const;              // -1 : tourne à gauche, 0 : tout droit, +1 : à droite
    float x_min() const;             // centre de la Clio tout à gauche / tout à droite
    float x_max() const;
    float largeur_voie() const;
    float centre_voie(int v) const;
    int voie_de(float x) const;      // voie la plus proche (0 … NB_VOIES - 1)
    float temps_etat() const { return _temps_etat; }
    float temps_jeu() const { return _temps_jeu; }
    const Params &params() const { return _p; }

    // Vrai si la Clio touche cette voiture (caisse de la Clio rentrée de la marge).
    bool touche(const Voiture &v) const;
    // Distance latérale à prévoir entre deux lignes (masques des voies occupées, bit v = voie v) :
    // la plus grande, sur les voies libres de la première, de la distance à la voie libre la plus proche
    // de la seconde (px, entre centres de voies).
    float distance_laterale(uint8_t avant, uint8_t apres) const;
    // Écart vertical minimal (px, bas de la ligne du haut → haut de celle du bas) pour cette distance
    // latérale et cette vitesse relative (px/s).
    float ecart_minimal(float distance_laterale_px, float vitesse_relative) const;

    // Essais : voiture posée à la main (haut de la caisse en y), faux s'il n'y a plus de place ;
    // Clio posée (centre, cible comprise) ; vitesse imposée (km/h) ; partie lancée sans attendre.
    bool placer_voiture(int voie, float y, int couleur = 0);
    void poser_joueur(float x);
    void definir_vitesse(float kmh);

private:
    void pas(float dt);
    void planifier();                // composition et écart de la prochaine ligne
    void poser_ligne();
    float vitesse_relative_de(float kmh) const;
    void accident();

    Params _p;
    jeu::Hasard _hasard;
    Etat _etat = Etat::PRET;
    float _vitesse = 0.0f;           // km/h
    float _defilement = 0.0f;
    float _distance_m = 0.0f;
    float _x = 0.0f;
    float _cible = 0.0f;
    float _vx_lisse = 0.0f;
    float _temps_etat = 0.0f;
    float _temps_jeu = 0.0f;
    uint32_t _record = 0;
    bool _record_battu = false;
    uint32_t _doublees = 0;
    uint32_t _lignes = 0;
    // Prochaine ligne : haut de ses caisses (descend avec le trafic), voies occupées.
    float _prochaine_y = 0.0f;
    uint8_t _prochaines_voies = 0;
    uint8_t _dernieres_voies = 0;    // voies de la dernière ligne posée (0 : aucune)
    Voiture _voitures[MAX_VOITURES];
};

// Pilote automatique (démonstration de l'application, essais) : centre visé par la Clio pour aller dans
// la voie la plus dégagée qu'elle peut atteindre sans toucher une voiture. À donner à viser_x à chaque tour.
float cible_pilote(const Partie &p);

} // namespace montre::course
