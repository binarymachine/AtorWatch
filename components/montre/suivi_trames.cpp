/*
 * AtorSpeed, trames manquées. Voir suivi_trames.hpp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "suivi_trames.hpp"

#include <cstring>

namespace montre::trames {

Trame classer(const char *c, bool &sans_moteur)
{
    // Mêmes textes que reponse_sans_moteur() de montre_obd.cpp (inchangée).
    sans_moteur = std::strstr(c, "NODATA") || std::strstr(c, "UNABLE") || std::strstr(c, "ERROR") ||
                  std::strstr(c, "STOPPED") || std::strstr(c, "BUSINIT") || std::strstr(c, "SEARCHING") ||
                  std::strstr(c, "?") || c[0] == '\0';
    if (std::strstr(c, "NODATA")) {
        return Trame::NO_DATA;
    }
    if (std::strstr(c, "STOPPED")) {
        return Trame::STOPPED;
    }
    if (std::strstr(c, "ERROR")) {
        return Trame::ERREUR;
    }
    return Trame::AUTRE;
}

void Suivi::connexion()
{
    _dernier_us = -1;
    _echecs = 0;
    _coupe = false;
}

void Suivi::noter_trou(int64_t t_us)
{
    if (_dernier_us < 0 || _coupe || t_us <= _dernier_us) {
        return;
    }
    const int64_t ms = (t_us - _dernier_us) / 1000;
    const uint32_t m = ms > 0xFFFFFFFFLL ? 0xFFFFFFFFu : static_cast<uint32_t>(ms);
    if (m > _c.plus_long_trou_ms) {
        _c.plus_long_trou_ms = m;
    }
}

void Suivi::regime(int64_t t_us)
{
    ++_c.regimes;
    noter_trou(t_us);
    _dernier_us = t_us;
    _echecs = 0;
    _coupe = false;
}

Decision Suivi::mauvaise(Trame type, bool sans_moteur, int64_t t_us)
{
    switch (type) {
    case Trame::NO_DATA: ++_c.no_data; break;
    case Trame::STOPPED: ++_c.stopped; break;
    case Trame::ERREUR: ++_c.erreur; break;
    case Trame::PAS_DE_REPONSE: ++_c.pas_de_reponse; break;
    default: ++_c.autre; break;
    }
    if (sans_moteur) {
        ++_echecs;
    }
    Decision d;
    if (_coupe) {
        // Déjà « contact coupé » : comme avant (recherche du protocole, pause d'1 s sans marteler).
        d.relancer_protocole = true;
        d.pause = sans_moteur;
        return d;
    }
    if (_dernier_us < 0) {
        // Aucun régime lu sur cette liaison : comme dans la version 2.
        d.relancer_protocole = true;
        if (sans_moteur) {
            d.contact_coupe = true;
            _coupe = true;
            ++_c.contact_coupe;
        }
        return d;
    }
    const bool trop_long = t_us - _dernier_us >= TROU_CONTACT_COUPE_US;
    if ((sans_moteur && _echecs >= ECHECS_CONTACT_COUPE) || trop_long) {
        noter_trou(t_us);
        d.contact_coupe = true;
        d.relancer_protocole = true;
        _coupe = true;
        ++_c.contact_coupe;
    }
    return d;
}

} // namespace montre::trames
