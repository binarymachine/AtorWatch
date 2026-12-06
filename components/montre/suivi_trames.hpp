/*
 * AtorSpeed, trames manquées (décision seulement).
 *
 * Fonctions pures (aucun appel à ESP-IDF) : essayées sur le Mac par tests/test_geste_trames.cpp.
 * Défaut constaté sur route : AtorSpeed affichait parfois « ---- » ; au lieu de garder la valeur,
 * l'aiguille retombait puis remontait presque aussitôt à la trame suivante.
 * Avant : une seule mauvaise réponse du module (NO DATA, STOPPED, ERROR, « ? », vide) faisait passer
 * à « contact coupé » (régime effacé, « ---- », aiguille à 0) et relançait la recherche du protocole.
 * Maintenant, une fois le régime lu au moins une fois sur la liaison, « contact coupé » n'arrive
 * qu'après 3 mauvaises réponses de suite (« sans moteur ») OU 2 s sans régime valide (le premier des
 * deux) ; la recherche du protocole n'est relancée qu'à ce moment-là. Avant la première lecture,
 * rien ne change (une mauvaise réponse = contact coupé, comme avant).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

namespace montre::trames {

constexpr uint32_t ECHECS_CONTACT_COUPE = 3;          // mauvaises réponses de suite
constexpr int64_t TROU_CONTACT_COUPE_US = 2000000;    // 2 s sans régime valide

enum class Trame : uint8_t {
    REGIME = 0,       // régime lu
    PAS_DE_REPONSE,   // pas d'invite « > » dans le délai
    NO_DATA,
    STOPPED,
    ERREUR,           // … ERROR (CAN ERROR, BUS ERROR, FB ERROR…)
    AUTRE,            // « ? », vide, UNABLE TO CONNECT, BUS INIT, SEARCHING, ou réponse illisible
};

// Type d'une réponse sans régime (texte compacté : sans espaces, en majuscules).
// sans_moteur : la réponse est de celles qui comptaient déjà avant (obd_sans_moteur).
Trame classer(const char *compact, bool &sans_moteur);

struct Compteurs {
    uint32_t regimes = 0;           // régimes lus
    uint32_t pas_de_reponse = 0;
    uint32_t no_data = 0;
    uint32_t stopped = 0;
    uint32_t erreur = 0;
    uint32_t autre = 0;
    uint32_t contact_coupe = 0;     // passages à « contact coupé »
    uint32_t plus_long_trou_ms = 0; // plus long temps sans régime valide pendant la lecture (jusqu'au
                                    // régime suivant, ou jusqu'au passage à « contact coupé »)
    uint32_t manquees() const { return pas_de_reponse + no_data + stopped + erreur + autre; }
};

struct Decision {
    bool contact_coupe = false;     // passer à « contact coupé » (régime effacé)
    bool relancer_protocole = false; // prochaine requête : recherche du protocole (délai long)
    bool pause = false;             // contact déjà coupé : attendre 1 s avant la requête suivante
};

class Suivi {
public:
    void connexion();                               // nouvelle liaison (lire_en_boucle)
    void regime(int64_t t_us);
    Decision mauvaise(Trame type, bool sans_moteur, int64_t t_us);
    void pas_de_reponse() { ++_c.pas_de_reponse; }  // délai dépassé : géré à part (module muet)
    const Compteurs &compteurs() const { return _c; }
    void remettre_a_zero() { _c = Compteurs(); connexion(); }

private:
    void noter_trou(int64_t t_us);
    Compteurs _c;
    int64_t _dernier_us = -1;     // dernier régime valide sur cette liaison (-1 : aucun)
    uint32_t _echecs = 0;         // mauvaises réponses « sans moteur » de suite
    bool _coupe = false;          // « contact coupé » déjà annoncé
};

} // namespace montre::trames
