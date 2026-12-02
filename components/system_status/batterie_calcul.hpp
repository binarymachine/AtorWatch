/*
 * Pourcentage de la batterie calculé à partir de la tension.
 *
 * Fonctions pures (aucun appel à ESP-IDF) : elles sont essayées sur le Mac
 * par tests/test_reveil_batterie.cpp.
 *
 *  - pourcent_tension() : courbe d'une batterie LiPo 4,2 V au repos ;
 *  - Estimateur : corrige la tension (charge, écran allumé), la lisse, et
 *    choisit entre la jauge de l'AXP2101 et la tension (« source »).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

namespace brookesia::system_status::batterie {

// Pourcentage (0 à 100) d'une batterie LiPo 4,2 V au repos, pour une tension en mV.
int pourcent_tension(int mv);

enum class Source : uint8_t {
    JAUGE = 0,      // pourcentage de la jauge de l'AXP2101
    TENSION = 1,    // pourcentage calculé à partir de la tension
};

struct Mesure {
    int64_t t_ms = 0;           // heure de la mesure (ms, horloge qui ne recule pas)
    int mv = -1;                // tension de la batterie
    int jauge = -1;             // pourcentage de la jauge de la puce (-1 inconnu)
    bool usb = false;           // câble USB branché
    bool en_charge = false;     // la puce charge la batterie
    uint8_t etat_charge = 0;    // 1 précharge, 2 courant constant, 3 tension constante, 4 fin
    bool charge_rapide = false; // 400 mA au lieu de 200 mA
    bool ecran_allume = false;
};

struct Resultat {
    int pourcent = -1;          // pourcentage affiché
    int pourcent_jauge = -1;
    int pourcent_tension = -1;  // à partir de la tension corrigée et lissée
    int mv_repos = -1;          // tension corrigée (estimation de la tension au repos)
    Source source = Source::JAUGE;
    bool changement_source = false; // la source vient de changer (à garder en NVS)
};

// Réglages de la décision « jauge fiable ou non ».
constexpr int ECART_MAUVAIS = 20;           // écart jauge / tension (points de %) jugé important
constexpr int ECART_BON = 10;               // écart jugé cohérent
constexpr int CONTROLES_MAUVAIS = 3;        // contrôles de suite avant de quitter la jauge
constexpr int CONTROLES_BONS = 30;          // contrôles de suite avant de revenir à la jauge
constexpr int64_t PERIODE_CONTROLE_MS = 60 * 1000;      // un contrôle par minute au plus
constexpr int64_t REPOS_ECRAN_ETEINT_MS = 2 * 60 * 1000; // écran éteint depuis au moins 2 min

// Corrections de la tension (résistance interne + fils : environ 0,3 ohm).
constexpr int CORRECTION_CHARGE_200_MV = 60;   // 200 mA x 0,3 ohm
constexpr int CORRECTION_CHARGE_400_MV = 120;  // 400 mA x 0,3 ohm
constexpr int CORRECTION_ECRAN_MV = 20;        // écran allumé (environ 60 mA de plus)
constexpr int SAUT_PERMIS = 8;                 // au-delà, l'affichage suit tout de suite

class Estimateur {
public:
    // source_initiale : celle gardée en NVS (TENSION si la jauge était jugée non fiable).
    explicit Estimateur(Source source_initiale = Source::JAUGE);

    Resultat mettre_a_jour(const Mesure &m);

    // Bouton « Nouvelle batterie » : retour à la tension jusqu'à ce que la jauge redevienne cohérente.
    void nouvelle_batterie();

    Source source() const { return _source; }
    int controles_bons() const { return _bons; }
    int controles_mauvais() const { return _mauvais; }

private:
    Source _source;
    bool _source_changee = false;
    int64_t _mv_lisse_x16 = -1;     // tension corrigée lissée, en 1/16 de mV
    int _affiche_tension = -1;      // pourcentage « tension » affiché (sans à-coups)
    bool _etait_usb = false;
    int64_t _ecran_eteint_depuis_ms = -1;
    int64_t _dernier_controle_ms = -1;
    int _bons = 0;
    int _mauvais = 0;
};

} // namespace brookesia::system_status::batterie
