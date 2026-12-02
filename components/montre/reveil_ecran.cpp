/*
 * Réveil de l'écran par le tactile. Voir reveil_ecran.hpp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "reveil_ecran.hpp"

#include <cstdlib>

namespace montre::reveil {

void Detecteur::configurer(Mode mode)
{
    _mode = mode;
    remettre_a_zero();
}

void Detecteur::remettre_a_zero()
{
    _etat = Etat::REPOS;
}

bool Detecteur::interroger_vite() const
{
    return _etat == Etat::APPUI1 || _etat == Etat::ENTRE || _etat == Etat::APPUI2;
}

Resultat Detecteur::ignorer(bool contact)
{
    _etat = contact ? Etat::ATTENTE_LEVER : Etat::REPOS;
    return Resultat::IGNORE;
}

Resultat Detecteur::echantillon(uint32_t t_ms, bool contact, int32_t x, int32_t y)
{
    if (_mode == Mode::JAMAIS) {
        _etat = Etat::REPOS;
        return Resultat::RIEN;
    }
    if (_mode == Mode::SIMPLE) {
        // Comportement d'avant : le moindre contact rallume.
        _etat = Etat::REPOS;
        return contact ? Resultat::REVEIL : Resultat::RIEN;
    }

    switch (_etat) {
    case Etat::REPOS:
        if (contact) {
            _etat = Etat::APPUI1;
            _debut_ms = t_ms;
            _x0 = _x1 = x;
            _y0 = _y1 = y;
        }
        return Resultat::RIEN;

    case Etat::APPUI1:
    case Etat::APPUI2: {
        const uint32_t duree = t_ms - _debut_ms;
        if (contact) {
            if (std::abs(x - _x0) > DEPLACEMENT_MAX || std::abs(y - _y0) > DEPLACEMENT_MAX) {
                return ignorer(true);   // le contact glisse
            }
            if (duree > CONTACT_LONG_MS) {
                return ignorer(true);   // le contact dure
            }
            return Resultat::RIEN;
        }
        // Le doigt se lève.
        if (duree > APPUI_MAX_MS) {
            return ignorer(false);      // pas un appui court
        }
        if (_etat == Etat::APPUI1) {
            _etat = Etat::ENTRE;
            _fin1_ms = t_ms;
            return Resultat::RIEN;
        }
        _etat = Etat::REPOS;
        return Resultat::REVEIL;
    }

    case Etat::ENTRE:
        if (t_ms - _fin1_ms > ECART_MAX_MS) {
            // Le 2e appui n'est pas venu : un appui seul est ignoré. Un contact qui arrive
            // maintenant compte comme un nouveau 1er appui.
            _etat = Etat::REPOS;
            if (contact) {
                _etat = Etat::APPUI1;
                _debut_ms = t_ms;
                _x0 = _x1 = x;
                _y0 = _y1 = y;
            }
            return Resultat::IGNORE;
        }
        if (contact) {
            if (std::abs(x - _x1) > DISTANCE_MAX || std::abs(y - _y1) > DISTANCE_MAX) {
                // Trop loin du 1er appui : c'est lui qui devient le 1er appui.
                _etat = Etat::APPUI1;
                _debut_ms = t_ms;
                _x0 = _x1 = x;
                _y0 = _y1 = y;
                return Resultat::IGNORE;
            }
            _etat = Etat::APPUI2;
            _debut_ms = t_ms;
            _x0 = x;
            _y0 = y;
        }
        return Resultat::RIEN;

    case Etat::ATTENTE_LEVER:
        if (!contact) {
            _etat = Etat::REPOS;
        }
        return Resultat::RIEN;
    }
    return Resultat::RIEN;
}

} // namespace montre::reveil
