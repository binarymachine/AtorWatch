/*
 * Réveil par le geste du poignet (décision). Voir geste_poignet.hpp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "geste_poignet.hpp"

#include <cstdio>
#include <cstdlib>

namespace montre::geste {

bool position_lecture(const Seuils &s, int32_t x, int32_t y, int32_t z)
{
    const int64_t n2 = static_cast<int64_t>(x) * x + static_cast<int64_t>(y) * y + static_cast<int64_t>(z) * z;
    const int64_t mini = static_cast<int64_t>(s.norme_min_mg) * s.norme_min_mg;
    const int64_t maxi = static_cast<int64_t>(s.norme_max_mg) * s.norme_max_mg;
    if (n2 < mini || n2 > maxi) {
        return false;   // la montre bouge encore (ou mesure fausse)
    }
    return z >= s.z_min_mg && y >= s.y_min_mg && std::abs(x) <= s.x_max_mg;
}

bool debut_en_position(const Seuils &s, int32_t x, int32_t y, int32_t z)
{
    return z >= s.z_min_mg - MARGE_DEBUT_MG && y >= s.y_min_mg && std::abs(x) <= s.x_max_mg + MARGE_DEBUT_MG;
}

void Decision::commencer(uint32_t t_ms, const Seuils &s)
{
    _s = s;
    if (_s.mesures == 0) {
        _s.mesures = 1;
    }
    _en_cours = true;
    _debut_ms = t_ms;
    _bonnes = 0;
    _vues = 0;
    _debut = 0;
    _debut_en_pos = 0;
    _deja = false;
}

Resultat Decision::mesure(uint32_t t_ms, int32_t x, int32_t y, int32_t z)
{
    if (!_en_cours) {
        return Resultat::ATTENTE;
    }
    ++_vues;
    // Début du geste. Si les MESURES_DEBUT premières mesures valables sont toutes en
    // position de lecture, la montre y était déjà (volant, bureau) : refus.
    if (_debut < MESURES_DEBUT) {
        const int64_t n2 = static_cast<int64_t>(x) * x + static_cast<int64_t>(y) * y + static_cast<int64_t>(z) * z;
        if (n2 < static_cast<int64_t>(NORME_VALIDE_MG) * NORME_VALIDE_MG) {
            return temps(t_ms);   // mesure pas encore sortie (registres à 0) : ne compte pas
        }
        ++_debut;
        if (debut_en_position(_s, x, y, z)) {
            ++_debut_en_pos;
        }
        if (_debut >= MESURES_DEBUT && _debut_en_pos >= MESURES_DEBUT) {   // toutes en position : déjà là (volant, bureau)
            _en_cours = false;
            _deja = true;
            return Resultat::REFUSE;
        }
        _bonnes = 0;
        return temps(t_ms);
    }
    if (position_lecture(_s, x, y, z)) {
        if (++_bonnes >= _s.mesures) {
            _en_cours = false;
            return Resultat::ACCEPTE;
        }
    } else {
        _bonnes = 0;
    }
    return temps(t_ms);
}

Resultat Decision::temps(uint32_t t_ms)
{
    if (!_en_cours) {
        return Resultat::ATTENTE;
    }
    if (t_ms - _debut_ms >= _s.fenetre_ms) {
        _en_cours = false;
        return Resultat::REFUSE;
    }
    return Resultat::ATTENTE;
}

bool lire_axes(const char *texte, Axes &axes)
{
    Axes a;
    bool vu[3] = {false, false, false};
    const char *p = texte;
    for (int i = 0; i < 3; ++i) {
        while (*p == ' ') {
            ++p;
        }
        int signe = 1;
        if (*p == '-') {
            signe = -1;
            ++p;
        } else if (*p == '+') {
            ++p;
        }
        int src = -1;
        if (*p == 'x' || *p == 'X') {
            src = 0;
        } else if (*p == 'y' || *p == 'Y') {
            src = 1;
        } else if (*p == 'z' || *p == 'Z') {
            src = 2;
        }
        if (src < 0 || vu[src]) {
            return false;
        }
        vu[src] = true;
        a.source[i] = static_cast<uint8_t>(src);
        a.signe[i] = static_cast<int8_t>(signe);
        ++p;
        while (*p == ' ') {
            ++p;
        }
        if (i < 2) {
            if (*p != ',') {
                return false;
            }
            ++p;
        }
    }
    while (*p == ' ') {
        ++p;
    }
    if (*p != '\0') {
        return false;
    }
    axes = a;
    return true;
}

void ecrire_axes(const Axes &axes, char *texte, size_t taille)
{
    static const char NOMS[] = "xyz";
    std::snprintf(texte, taille, "%s%c,%s%c,%s%c", axes.signe[0] < 0 ? "-" : "", NOMS[axes.source[0] % 3],
                  axes.signe[1] < 0 ? "-" : "", NOMS[axes.source[1] % 3], axes.signe[2] < 0 ? "-" : "",
                  NOMS[axes.source[2] % 3]);
}

void vers_ecran(const Axes &axes, const int32_t capteur[3], int32_t ecran[3])
{
    for (int i = 0; i < 3; ++i) {
        ecran[i] = capteur[axes.source[i] % 3] * (axes.signe[i] < 0 ? -1 : 1);
    }
}

} // namespace montre::geste
