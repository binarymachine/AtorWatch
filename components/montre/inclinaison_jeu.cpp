/*
 * Inclinaison gauche-droite du poignet comme commande d'un jeu (voir inclinaison_jeu.hpp).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "inclinaison_jeu.hpp"

#include <cmath>

namespace montre::inclinaison {

namespace {
constexpr float DEG = 57.29577951f;

float borner(float v, float mini, float maxi)
{
    return v < mini ? mini : (v > maxi ? maxi : v);
}
} // namespace

float commande_de(float ecart_deg, float course_deg, float zone_morte_deg)
{
    if (zone_morte_deg < 0.0f) zone_morte_deg = 0.0f;
    if (course_deg <= zone_morte_deg + 0.1f) course_deg = zone_morte_deg + 0.1f;
    const float a = std::fabs(ecart_deg);
    if (a <= zone_morte_deg) {
        return 0.0f;
    }
    float c = (a - zone_morte_deg) / (course_deg - zone_morte_deg);
    if (c > 1.0f) c = 1.0f;
    return ecart_deg < 0.0f ? -c : c;
}

float angle_de(int32_t x, int32_t y, int32_t z)
{
    const float fx = static_cast<float>(x), fy = static_cast<float>(y), fz = static_cast<float>(z);
    const float n = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (n < 1.0f) {
        return 0.0f;
    }
    // Pesanteur mesurée vers le HAUT : 3 h plus bas = axe x tourné vers le bas = x < 0.
    return -std::asin(borner(fx / n, -1.0f, 1.0f)) * DEG;
}

void Inclinaison::regler(const Reglages &r)
{
    _r = r;
    _r.course_deg = borner(_r.course_deg, COURSE_MIN_DEG, COURSE_MAX_DEG);
    if (_r.tau_s < 0.0f) _r.tau_s = 0.0f;
}

void Inclinaison::definir_course(float course_deg)
{
    _r.course_deg = borner(course_deg, COURSE_MIN_DEG, COURSE_MAX_DEG);
}

void Inclinaison::definir_inverse(bool inverse)
{
    _r.inverse = inverse;
}

void Inclinaison::remettre_a_zero()
{
    _pret = false;
    _suit = true;
    _a_prendre = false;
    _angle = _brut = _neutre = 0.0f;
    _histo_n = 0;
    _histo_i = 0;
}

bool Inclinaison::mesure(uint32_t t_ms, int32_t x, int32_t y, int32_t z)
{
    const float fx = static_cast<float>(x), fy = static_cast<float>(y), fz = static_cast<float>(z);
    const float n = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (n < static_cast<float>(_r.norme_min_mg) || n > static_cast<float>(_r.norme_max_mg)) {
        ++_invalides;
        return false;
    }
    ++_valides;
    _brut = angle_de(x, y, z);
    if (!_pret || t_ms - _dernier_ms > _r.trou_ms) {
        _angle = _brut;                 // première mesure, ou après un trou : recalé d'un coup
    } else {
        const float dt = static_cast<float>(t_ms - _dernier_ms) / 1000.0f;
        const float k = _r.tau_s > 0.0f ? 1.0f - std::exp(-dt / _r.tau_s) : 1.0f;
        _angle += (_brut - _angle) * k;
    }
    _pret = true;
    _dernier_ms = t_ms;
    _histo_angle[_histo_i] = _angle;
    _histo_t[_histo_i] = t_ms;
    _histo_i = (_histo_i + 1) % HISTO;
    if (_histo_n < HISTO) ++_histo_n;
    if (_suit) {
        _neutre = _angle;
    } else if (_a_prendre) {
        _neutre = _angle;
        _a_prendre = false;
    }
    return true;
}

void Inclinaison::suivre_neutre()
{
    _suit = true;
    _a_prendre = false;
    if (_pret) {
        _neutre = _angle;
    }
}

void Inclinaison::figer_neutre()
{
    _suit = false;
    if (!_pret || _histo_n == 0) {
        _a_prendre = true;              // pris à la première mesure valide
        return;
    }
    _a_prendre = false;
    // Angle lissé le plus récent qui a au moins retard_neutre_ms ; à défaut, le plus ancien gardé.
    const uint32_t maintenant = _dernier_ms;
    int plus_ancien = (_histo_i - _histo_n + HISTO) % HISTO;
    float choisi = _histo_angle[plus_ancien];
    for (int k = 1; k <= _histo_n; ++k) {
        const int i = (_histo_i - k + HISTO) % HISTO;
        if (maintenant - _histo_t[i] >= _r.retard_neutre_ms) {
            choisi = _histo_angle[i];
            break;
        }
    }
    _neutre = choisi;
}

float Inclinaison::commande() const
{
    if (!_pret || _suit || _a_prendre) {
        return 0.0f;
    }
    const float c = commande_de(_angle - _neutre, _r.course_deg, _r.zone_morte_deg);
    return _r.inverse ? -c : c;
}

} // namespace montre::inclinaison
