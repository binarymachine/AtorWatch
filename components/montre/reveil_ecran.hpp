/*
 * Réveil de l'écran par le tactile, écran éteint.
 *
 * Fonctions pures (aucun appel à ESP-IDF) : essayées sur le Mac par tests/test_reveil_batterie.cpp.
 * La tâche de veille interroge le tactile et donne chaque lecture à echantillon().
 *
 *  - DOUBLE (par défaut) : deux appuis courts et nets ; un contact qui dure ou qui glisse
 *    (un pull, une manche) est ignoré ;
 *  - SIMPLE : le moindre contact rallume (ancien comportement) ;
 *  - JAMAIS : l'écran ne rallume rien (boutons PWR et BOOT seulement).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

namespace montre::reveil {

enum class Mode : uint8_t {
    DOUBLE = 0,
    SIMPLE = 1,
    JAMAIS = 2,
};

// Délais et distances (écran de 410 x 502 points).
constexpr uint32_t APPUI_MAX_MS = 350;      // un appui « court » (vu par la montre)
constexpr uint32_t ECART_MAX_MS = 500;      // du lever du 1er appui au 2e appui
constexpr uint32_t CONTACT_LONG_MS = 600;   // contact qui dure : ignoré jusqu'au lever
constexpr int32_t DEPLACEMENT_MAX = 40;     // un appui qui bouge plus que ça glisse : ignoré
constexpr int32_t DISTANCE_MAX = 120;       // les deux appuis au même endroit (à peu près)
// Un front de la broche INT sans contact lu ensuite est un appui trop bref pour la
// lecture (vu par l'INT seulement), sauf s'il suit de près un contact déjà vu (c'est alors
// l'annonce du lever de ce contact).
constexpr uint32_t LEVER_ANNONCE_MS = 60;

enum class Resultat : uint8_t {
    RIEN = 0,
    REVEIL,          // rallumer l'écran
    IGNORE,          // un contact a été ignoré (trop long, glissé, seul, trop lent…)
};

class Detecteur {
public:
    void configurer(Mode mode);
    Mode mode() const { return _mode; }

    // Une lecture du tactile à l'instant t_ms : contact = au moins un doigt (ou un tissu) posé.
    Resultat echantillon(uint32_t t_ms, bool contact, int32_t x, int32_t y);

    // Lecture faite après un réveil par la broche INT du tactile. front = un front
    // INT est arrivé à t_front_ms depuis la lecture précédente. Un appui si bref qu'il est déjà
    // levé à la lecture est compté quand même (position : celle du 1er appui, ou la dernière vue).
    Resultat lecture(uint32_t t_ms, bool contact, int32_t x, int32_t y, bool front, uint32_t t_front_ms);

    // Vrai pendant un geste qui peut encore rallumer : la tâche interroge alors plus souvent.
    bool interroger_vite() const;

    // Vrai si un contact qui dure ou qui glisse est encore posé (attente du lever) :
    // la tâche ne se réveille plus à chaque annonce du tactile et relit lentement.
    bool attend_lever() const { return _etat == Etat::ATTENTE_LEVER; }

    void remettre_a_zero();

private:
    enum class Etat : uint8_t { REPOS, APPUI1, ENTRE, APPUI2, ATTENTE_LEVER };

    Resultat ignorer(bool contact);

    Mode _mode = Mode::DOUBLE;
    Etat _etat = Etat::REPOS;
    uint32_t _debut_ms = 0;
    uint32_t _fin1_ms = 0;
    int32_t _x0 = 0, _y0 = 0;     // début de l'appui en cours
    int32_t _x1 = 0, _y1 = 0;     // début du 1er appui
    bool _contact_vu = false;     // Un contact a déjà été lu
    uint32_t _dernier_contact_ms = 0;
    int32_t _xd = 205, _yd = 251; // dernière position lue (centre de l'écran au départ)
};

} // namespace montre::reveil
