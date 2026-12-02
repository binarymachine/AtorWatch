/*
 * Pourcentage de la batterie calculé à partir de la tension.
 * Voir batterie_calcul.hpp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "batterie_calcul.hpp"

#include <cstdlib>

namespace brookesia::system_status::batterie {

namespace {

struct Point {
    int mv;
    int pourcent;
};

// Courbe habituelle d'une cellule LiPo 4,2 V au repos (après quelques minutes sans courant),
// à température ambiante. Entre deux points : ligne droite.
// Une batterie pleine (chargée à 4,20 V) se repose entre 4,15 et 4,17 V dès qu'elle
// est débranchée : 100 % à 4,16 V au repos (4,20 V avant ; débranchée pleine, la montre affichait
// 97 puis 95 %). Le haut de la courbe est resserré : 95 % à 4,135 V, 90 % à 4,11 V (inchangé).
constexpr Point COURBE[] = {
    {3300, 0},  {3610, 5},  {3690, 10}, {3710, 15}, {3730, 20}, {3750, 25}, {3770, 30},
    {3790, 35}, {3800, 40}, {3820, 45}, {3840, 50}, {3850, 55}, {3870, 60}, {3910, 65},
    {3950, 70}, {3980, 75}, {4020, 80}, {4080, 85}, {4110, 90}, {4135, 95}, {4160, 100},
};
constexpr int NB_POINTS = sizeof(COURBE) / sizeof(COURBE[0]);

} // namespace

int pourcent_tension(int mv)
{
    if (mv <= COURBE[0].mv) {
        return 0;
    }
    if (mv >= COURBE[NB_POINTS - 1].mv) {
        return 100;
    }
    for (int i = 1; i < NB_POINTS; ++i) {
        if (mv <= COURBE[i].mv) {
            const Point &a = COURBE[i - 1];
            const Point &b = COURBE[i];
            // Arrondi au plus proche.
            const int num = (mv - a.mv) * (b.pourcent - a.pourcent);
            const int den = b.mv - a.mv;
            return a.pourcent + (num + den / 2) / den;
        }
    }
    return 100;
}

Estimateur::Estimateur(Source source_initiale)
    : _source(source_initiale)
{
}

void Estimateur::nouvelle_batterie()
{
    _source = Source::TENSION;
    _bons = 0;
    _mauvais = 0;
    _dernier_controle_ms = -1;
    _source_changee = true; // toujours gardé en NVS après le bouton
}

Resultat Estimateur::mettre_a_jour(const Mesure &m)
{
    Resultat r;
    r.pourcent_jauge = (m.jauge >= 0 && m.jauge <= 100) ? m.jauge : -1;

    // Écran éteint depuis quand (pour juger la jauge au repos seulement).
    if (m.ecran_allume || m.usb) {
        _ecran_eteint_depuis_ms = -1;
    } else if (_ecran_eteint_depuis_ms < 0) {
        _ecran_eteint_depuis_ms = m.t_ms;
    }

    if (m.mv <= 0) {
        r.source = _source;
        r.pourcent = r.pourcent_jauge;
        r.changement_source = _source_changee;
        _source_changee = false;
        return r;
    }

    // Branchement ou débranchement : la tension saute, on repart de la mesure.
    if (m.usb != _etait_usb) {
        _mv_lisse_x16 = -1;
        _affiche_tension = -1;
        _etait_usb = m.usb;
    }

    // Tension corrigée : estimation de la tension au repos.
    int mv = m.mv;
    const bool charge_active = m.usb && m.en_charge && m.etat_charge >= 1 && m.etat_charge <= 3;
    if (charge_active) {
        mv -= m.charge_rapide ? CORRECTION_CHARGE_400_MV : CORRECTION_CHARGE_200_MV;
    } else if (!m.usb && m.ecran_allume) {
        mv += CORRECTION_ECRAN_MV;
    }

    // Lissage (constante de temps d'environ 16 mesures).
    if (_mv_lisse_x16 < 0) {
        _mv_lisse_x16 = static_cast<int64_t>(mv) * 16;
    } else {
        _mv_lisse_x16 += (static_cast<int64_t>(mv) * 16 - _mv_lisse_x16) / 16;
    }
    r.mv_repos = static_cast<int>((_mv_lisse_x16 + 8) / 16);

    int p = pourcent_tension(r.mv_repos);
    if (m.usb && m.etat_charge == 4) {
        p = 100; // fin de charge annoncée par la puce
    }

    // Sans à-coups : sur batterie le pourcentage ne remonte pas (l'écran qui s'éteint fait
    // remonter la tension) ; en charge il ne redescend pas. Un grand écart est suivi tout de suite.
    if (_affiche_tension < 0) {
        _affiche_tension = p;
    } else if (!m.usb) {
        if (p < _affiche_tension || p > _affiche_tension + SAUT_PERMIS) {
            _affiche_tension = p;
        }
    } else if (charge_active) {
        if (p > _affiche_tension || p < _affiche_tension - SAUT_PERMIS) {
            _affiche_tension = p;
        }
    } else {
        _affiche_tension = p;
    }
    r.pourcent_tension = _affiche_tension;

    // Contrôle de la jauge : seulement au repos (sur batterie, écran éteint depuis 2 min).
    const bool repos = !m.usb && !m.ecran_allume && _ecran_eteint_depuis_ms >= 0 &&
                       m.t_ms - _ecran_eteint_depuis_ms >= REPOS_ECRAN_ETEINT_MS;
    if (repos && r.pourcent_jauge >= 0 &&
            (_dernier_controle_ms < 0 || m.t_ms - _dernier_controle_ms >= PERIODE_CONTROLE_MS)) {
        _dernier_controle_ms = m.t_ms;
        const int ecart = std::abs(r.pourcent_jauge - p);
        if (ecart > ECART_MAUVAIS) {
            ++_mauvais;
            _bons = 0;
        } else if (ecart <= ECART_BON) {
            ++_bons;
            _mauvais = 0;
        } else {
            _bons = 0;
            _mauvais = 0;
        }
        if (_source == Source::JAUGE && _mauvais >= CONTROLES_MAUVAIS) {
            _source = Source::TENSION;
            _source_changee = true;
            _bons = 0;
        } else if (_source == Source::TENSION && _bons >= CONTROLES_BONS) {
            _source = Source::JAUGE;
            _source_changee = true;
            _mauvais = 0;
        }
    }

    r.source = _source;
    if (_source == Source::TENSION || r.pourcent_jauge < 0) {
        r.pourcent = r.pourcent_tension;
    } else {
        r.pourcent = r.pourcent_jauge;
    }
    r.changement_source = _source_changee;
    _source_changee = false;
    return r;
}

} // namespace brookesia::system_status::batterie
