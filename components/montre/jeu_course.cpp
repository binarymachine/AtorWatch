/*
 * « Un petit bond » : jeu de course à obstacles (règles seulement, voir jeu_course.hpp).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "jeu_course.hpp"

#include <cmath>

namespace montre::jeu {

/* --- Hasard --- */

uint32_t Hasard::suivant()
{
    uint32_t x = _x;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    _x = x;
    return x;
}

float Hasard::entre0et1()
{
    return static_cast<float>(suivant() >> 8) / 16777216.0f;
}

uint32_t Hasard::moins_que(uint32_t n)
{
    return n == 0 ? 0 : suivant() % n;
}

/* --- Partie --- */

void Partie::initialiser(const Params &p, uint32_t graine)
{
    _p = p;
    _hasard.semer(graine);
    _etat = Etat::ATTENTE;
    _h = 0.0f;
    _vy = 0.0f;
    _en_l_air = false;
    _tampon = 0.0f;
    _vitesse = _p.vitesse_min;
    _distance = 0.0f;
    _temps_perdu = 0.0f;
    _record_battu = false;
    _sauts = 0;
    for (Obstacle &o : _obs) {
        o.actif = false;
    }
    _prochain_x = _p.largeur_ecran + _p.vitesse_min * _p.premier_s;
}

void Partie::commencer()
{
    _etat = Etat::EN_JEU;
    _h = 0.0f;
    _vy = 0.0f;
    _en_l_air = false;
    _tampon = 0.0f;
    _vitesse = _p.vitesse_min;
    _distance = 0.0f;
    _temps_perdu = 0.0f;
    _sauts = 0;
    for (Obstacle &o : _obs) {
        o.actif = false;
    }
    _prochain_x = _p.largeur_ecran + _p.vitesse_min * _p.premier_s;
}

bool Partie::sauter()
{
    if (_etat == Etat::PERDU && _temps_perdu < _p.pause_perdu_s) {
        return false;
    }
    if (_etat != Etat::EN_JEU) {
        commencer();
    }
    if (_en_l_air) {
        _tampon = _p.tampon_saut_s;
        return true;
    }
    _en_l_air = true;
    _vy = _p.impulsion;
    _tampon = 0.0f;
    ++_sauts;
    return true;
}

uint32_t Partie::score() const
{
    return _p.px_par_point > 0.0f ? static_cast<uint32_t>(_distance / _p.px_par_point) : 0;
}

bool Partie::prendre_record_battu()
{
    const bool b = _record_battu;
    _record_battu = false;
    return b;
}

float Partie::hauteur_max() const
{
    return _p.gravite > 0.0f ? _p.impulsion * _p.impulsion / (2.0f * _p.gravite) : 0.0f;
}

float Partie::duree_saut() const
{
    return _p.gravite > 0.0f ? 2.0f * _p.impulsion / _p.gravite : 0.0f;
}

float Partie::ecart_suivant()
{
    const float temps = duree_saut() + _p.ecart_sol_s + _hasard.entre0et1() * _p.ecart_hasard_s;
    return _vitesse * temps;
}

void Partie::tirer_obstacle()
{
    for (Obstacle &o : _obs) {
        if (!o.actif) {
            o.actif = true;
            o.type = static_cast<uint8_t>(_hasard.moins_que(NB_TYPES));
            o.x = _prochain_x;
            _prochain_x = o.x + _p.obstacles[o.type].l + ecart_suivant();
            return;
        }
    }
    // Plus de place (ne devrait pas arriver avec les écarts tirés) : on attend un peu.
    _prochain_x += _vitesse * 0.1f;
}

bool Partie::placer_obstacle(int type, float x)
{
    if (type < 0 || type >= NB_TYPES) {
        return false;
    }
    for (Obstacle &o : _obs) {
        if (!o.actif) {
            o.actif = true;
            o.type = static_cast<uint8_t>(type);
            o.x = x;
            return true;
        }
    }
    return false;
}

bool Partie::touche(const Obstacle &o) const
{
    if (!o.actif) {
        return false;
    }
    const Taille &t = _p.obstacles[o.type];
    const float m = _p.marge;
    const float p_g = _p.perso_x + m, p_d = _p.perso_x + _p.perso.l - m;
    const float o_g = o.x + m, o_d = o.x + t.l - m;
    if (p_d <= o_g || o_d <= p_g) {
        return false;
    }
    const float pieds = _h + m;           // bas de la boîte du personnage
    const float sommet = t.h - m;         // haut de la boîte de l'obstacle
    return pieds < sommet;
}

void Partie::avancer(float dt_s)
{
    if (dt_s <= 0.0f) {
        return;
    }
    if (_etat == Etat::PERDU) {
        _temps_perdu += dt_s;
        return;
    }
    if (_etat != Etat::EN_JEU) {
        return;
    }
    _vitesse += _p.acceleration * dt_s;
    if (_vitesse > _p.vitesse_max) {
        _vitesse = _p.vitesse_max;
    }
    const float dx = _vitesse * dt_s;
    _distance += dx;

    // Saut : mouvement exact sous gravité constante (indépendant du pas de temps).
    if (_en_l_air) {
        _h += _vy * dt_s - 0.5f * _p.gravite * dt_s * dt_s;
        _vy -= _p.gravite * dt_s;
        if (_h <= 0.0f) {
            _h = 0.0f;
            _vy = 0.0f;
            _en_l_air = false;
            if (_tampon > 0.0f) {
                _en_l_air = true;
                _vy = _p.impulsion;
                ++_sauts;
            }
            _tampon = 0.0f;
        }
    }
    if (_tampon > 0.0f) {
        _tampon -= dt_s;
    }

    // Obstacles.
    for (Obstacle &o : _obs) {
        if (o.actif) {
            o.x -= dx;
            if (o.x + _p.obstacles[o.type].l < 0.0f) {
                o.actif = false;
            }
        }
    }
    if (_p.generer) {
        _prochain_x -= dx;
        if (_prochain_x <= _p.largeur_ecran) {
            tirer_obstacle();
        }
    }

    for (const Obstacle &o : _obs) {
        if (touche(o)) {
            _etat = Etat::PERDU;
            _temps_perdu = 0.0f;
            _tampon = 0.0f;
            if (score() > _record) {
                _record = score();
                _record_battu = true;
            }
            return;
        }
    }
}

/* --- Détecteur du coup de poignet --- */

void DetecteurCoup::regler(int seuil_mg, uint32_t refractaire_ms)
{
    if (seuil_mg < SEUIL_MIN_MG) seuil_mg = SEUIL_MIN_MG;
    if (seuil_mg > SEUIL_MAX_MG) seuil_mg = SEUIL_MAX_MG;
    _seuil = seuil_mg;
    _refractaire_ms = refractaire_ms;
}

void DetecteurCoup::remettre_a_zero()
{
    _n = 0;
    _ecart = 0;
    _arme = true;
}

bool DetecteurCoup::mesure(uint32_t t_ms, int32_t x, int32_t y, int32_t z)
{
    const float fx = static_cast<float>(x), fy = static_cast<float>(y), fz = static_cast<float>(z);
    const int32_t norme = static_cast<int32_t>(std::lround(std::sqrt(fx * fx + fy * fy + fz * fz)));
    if (_n == 0) {
        // Première mesure : point de départ de la gravité (bornée : une mesure folle ne la fausse pas).
        _gravite = norme < 700 ? 700.0f : (norme > 1300 ? 1300.0f : static_cast<float>(norme));
    }
    _normes[0] = _normes[1];
    _normes[1] = _normes[2];
    _normes[2] = norme;
    if (_n < 3) {
        ++_n;
        if (_n < 3) {
            return false;
        }
    }
    // Médiane des 3 dernières normes : une mesure isolée (bruit, lecture ratée) ne compte pas.
    const int32_t a = _normes[0], b = _normes[1], c = _normes[2];
    const int32_t med = a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b));
    _ecart = static_cast<int>(std::lround(static_cast<float>(med) - _gravite));
    if (_ecart > _pic_max) {
        _pic_max = _ecart;
    }
    // Gravité suivie lentement (≈ 0,6 s à 100 mesures par seconde), seulement hors des coups.
    if (_ecart < _seuil / 2 && _ecart > -_seuil / 2) {
        _gravite += (static_cast<float>(med) - _gravite) / 64.0f;
    }
    if (!_arme) {
        if (t_ms - _dernier_ms >= _refractaire_ms && _ecart < _seuil / 2) {
            _arme = true;
        }
        return false;
    }
    if (_ecart >= _seuil) {
        _arme = false;
        _dernier_ms = t_ms;
        ++_coups;
        return true;
    }
    return false;
}

} // namespace montre::jeu
