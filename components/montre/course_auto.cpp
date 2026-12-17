/*
 * Jeu « Course » (règles). Voir course_auto.hpp.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "course_auto.hpp"

#include <cmath>

namespace montre::course {

namespace {

float borne(float v, float a, float b)
{
    return v < a ? a : (v > b ? b : v);
}

int nb_voies_masque(uint8_t m)
{
    int n = 0;
    for (int v = 0; v < NB_VOIES; ++v) {
        if (m & (1u << v)) ++n;
    }
    return n;
}

constexpr uint8_t TOUTES = (1u << NB_VOIES) - 1;

} // namespace

/* --- Mise en place --- */

void Partie::initialiser(const Params &p, uint32_t graine)
{
    _p = p;
    _hasard.semer(graine);
    _record_battu = false;
    _defilement = 0.0f;
    nouvelle_partie();
}

void Partie::nouvelle_partie()
{
    _etat = Etat::PRET;
    _vitesse = _p.vitesse_depart_kmh;
    _distance_m = 0.0f;
    _x = _cible = centre_voie(NB_VOIES / 2);
    _vx_lisse = 0.0f;
    _temps_etat = 0.0f;
    _temps_jeu = 0.0f;
    _doublees = 0;
    _lignes = 0;
    _prochaine_y = _p.apparition_y;
    _prochaines_voies = 0;
    _dernieres_voies = 0;
    for (Voiture &v : _voitures) v = Voiture{};
}

bool Partie::lancer()
{
    if (_etat == Etat::EN_JEU) {
        return false;
    }
    if (_etat == Etat::PERDU) {
        if (_temps_etat < _p.pause_perdu_s) {
            return false;
        }
        nouvelle_partie();
    }
    _etat = Etat::EN_JEU;
    _temps_etat = 0.0f;
    if (_p.generer) {
        planifier();   // composition de la première ligne (aucune ligne avant elle)
        _prochaine_y = _p.apparition_y - _p.premier_s * vitesse_relative();
    }
    return true;
}

void Partie::viser_commande(float c)
{
    c = borne(c, -1.0f, 1.0f);
    viser_x((x_min() + x_max()) / 2.0f + c * (x_max() - x_min()) / 2.0f);
}

void Partie::viser_x(float x)
{
    _cible = borne(x, x_min(), x_max());
}

/* --- Géométrie --- */

float Partie::largeur_voie() const
{
    return (_p.bord_droit - _p.bord_gauche) / static_cast<float>(NB_VOIES);
}

float Partie::centre_voie(int v) const
{
    return _p.bord_gauche + (static_cast<float>(v) + 0.5f) * largeur_voie();
}

int Partie::voie_de(float x) const
{
    const int v = static_cast<int>(std::floor((x - _p.bord_gauche) / largeur_voie()));
    return v < 0 ? 0 : (v >= NB_VOIES ? NB_VOIES - 1 : v);
}

float Partie::x_min() const
{
    return _p.bord_gauche + _p.voiture_l / 2.0f;
}

float Partie::x_max() const
{
    return _p.bord_droit - _p.voiture_l / 2.0f;
}

float Partie::vitesse_relative_de(float kmh) const
{
    const float r = (kmh - _p.trafic_kmh) * _p.px_par_kmh;
    return r > 0.0f ? r : 0.0f;
}

float Partie::vitesse_relative() const
{
    return vitesse_relative_de(_vitesse);
}

uint32_t Partie::score() const
{
    if (_p.metres_par_point <= 0.0f) {
        return 0;
    }
    return static_cast<uint32_t>(_distance_m / _p.metres_par_point);
}

bool Partie::prendre_record_battu()
{
    const bool b = _record_battu;
    _record_battu = false;
    return b;
}

int Partie::voitures_actives() const
{
    int n = 0;
    for (const Voiture &v : _voitures) {
        if (v.active) ++n;
    }
    return n;
}

int Partie::virage() const
{
    if (_vx_lisse > _p.virage_seuil) return 1;
    if (_vx_lisse < -_p.virage_seuil) return -1;
    return 0;
}

bool Partie::touche(const Voiture &v) const
{
    if (!v.active) {
        return false;
    }
    const float g = _x - _p.voiture_l / 2.0f + _p.marge;
    const float d = _x + _p.voiture_l / 2.0f - _p.marge;
    const float h = _p.joueur_haut + _p.marge;
    const float b = _p.joueur_haut + _p.voiture_h - _p.marge;
    const float vg = v.x - _p.voiture_l / 2.0f;
    const float vd = v.x + _p.voiture_l / 2.0f;
    return g < vd && d > vg && h < v.y + _p.voiture_h && b > v.y;
}

float Partie::distance_laterale(uint8_t avant, uint8_t apres) const
{
    const uint8_t libres_a = static_cast<uint8_t>(~avant & TOUTES);
    const uint8_t libres_b = static_cast<uint8_t>(~apres & TOUTES);
    int pire = 0;
    for (int a = 0; a < NB_VOIES; ++a) {
        if (!(libres_a & (1u << a))) continue;
        int meilleure = NB_VOIES;
        for (int b = 0; b < NB_VOIES; ++b) {
            if (!(libres_b & (1u << b))) continue;
            const int d = a > b ? a - b : b - a;
            if (d < meilleure) meilleure = d;
        }
        if (meilleure == NB_VOIES) meilleure = NB_VOIES - 1;   // seconde ligne pleine (jamais)
        if (meilleure > pire) pire = meilleure;
    }
    return static_cast<float>(pire) * largeur_voie();
}

float Partie::ecart_minimal(float distance_laterale_px, float vitesse_relative) const
{
    const float vl = _p.vitesse_laterale_max > 1.0f ? _p.vitesse_laterale_max : 1.0f;
    return _p.voiture_h + vitesse_relative * (_p.reaction_s + distance_laterale_px / vl);
}

/* --- Trafic --- */

// Choisit la prochaine ligne (une ou deux voitures) et la place au-dessus de la dernière posée.
void Partie::planifier()
{
    const float plage = _p.vitesse_max_kmh - _p.vitesse_depart_kmh;
    const float f = plage > 0.0f ? borne((_vitesse - _p.vitesse_depart_kmh) / plage, 0.0f, 1.0f) : 1.0f;
    const float p_double = _p.double_depart + (_p.double_max - _p.double_depart) * f;
    uint8_t voies;
    if (_hasard.entre0et1() < p_double) {
        const uint32_t libre = _hasard.moins_que(NB_VOIES);
        voies = static_cast<uint8_t>(TOUTES & ~(1u << libre));
    } else {
        voies = static_cast<uint8_t>(1u << _hasard.moins_que(NB_VOIES));
    }
    _prochaines_voies = voies;
    if (_dernieres_voies == 0) {
        return;    // première ligne : placée par lancer()
    }
    float v_plus_tard = _vitesse + _p.acceleration_kmh_s * _p.horizon_s;
    if (v_plus_tard > _p.vitesse_max_kmh) v_plus_tard = _p.vitesse_max_kmh;
    if (v_plus_tard < _vitesse) v_plus_tard = _vitesse;
    const float ecart = ecart_minimal(distance_laterale(_dernieres_voies, voies), vitesse_relative_de(v_plus_tard)) +
                        vitesse_relative() * _p.ecart_hasard_s * _hasard.entre0et1();
    _prochaine_y = _prochaine_y - _p.voiture_h - ecart;   // _prochaine_y : haut de la ligne qui vient d'être posée
}

void Partie::poser_ligne()
{
    const uint32_t numero = ++_lignes;
    uint32_t couleurs_prises = 0;
    for (int v = 0; v < NB_VOIES; ++v) {
        if (!(_prochaines_voies & (1u << v))) continue;
        for (Voiture &o : _voitures) {
            if (o.active) continue;
            uint32_t c = _hasard.moins_que(NB_COULEURS);
            if (couleurs_prises & (1u << c)) {
                c = (c + 1 + _hasard.moins_que(NB_COULEURS - 1)) % NB_COULEURS;   // deux couleurs différentes
            }
            couleurs_prises |= 1u << c;
            o.active = true;
            o.doublee = false;
            o.voie = static_cast<uint8_t>(v);
            o.couleur = static_cast<uint8_t>(c);
            o.ligne = numero;
            o.x = centre_voie(v);
            o.y = _prochaine_y;
            break;
        }
    }
    _dernieres_voies = _prochaines_voies;
    planifier();
}

bool Partie::placer_voiture(int voie, float y, int couleur)
{
    if (voie < 0 || voie >= NB_VOIES) {
        return false;
    }
    for (Voiture &o : _voitures) {
        if (o.active) continue;
        o.active = true;
        o.doublee = false;
        o.voie = static_cast<uint8_t>(voie);
        o.couleur = static_cast<uint8_t>(couleur >= 0 && couleur < NB_COULEURS ? couleur : 0);
        o.ligne = ++_lignes;
        o.x = centre_voie(voie);
        o.y = y;
        return true;
    }
    return false;
}

void Partie::poser_joueur(float x)
{
    _x = _cible = borne(x, x_min(), x_max());
    _vx_lisse = 0.0f;
}

void Partie::definir_vitesse(float kmh)
{
    _vitesse = borne(kmh, 0.0f, _p.vitesse_max_kmh);
}

/* --- Temps qui passe --- */

void Partie::accident()
{
    _etat = Etat::PERDU;
    _temps_etat = 0.0f;
    if (score() > _record) {
        _record = score();
        _record_battu = true;
    }
}

void Partie::avancer(float dt_s)
{
    if (!(dt_s > 0.0f)) {
        return;
    }
    if (_etat != Etat::EN_JEU) {
        _temps_etat += dt_s;
        _vx_lisse = 0.0f;
        return;
    }
    const float pas_max = _p.pas_max_s > 0.0005f ? _p.pas_max_s : 0.0005f;
    int n = static_cast<int>(std::ceil(dt_s / pas_max));
    if (n < 1) n = 1;
    const float h = dt_s / static_cast<float>(n);
    for (int i = 0; i < n; ++i) {
        pas(h);
        if (_etat != Etat::EN_JEU) {
            _temps_etat += h * static_cast<float>(n - 1 - i);
            break;
        }
    }
}

void Partie::pas(float h)
{
    _temps_etat += h;
    _temps_jeu += h;
    _vitesse += (_vitesse < _p.vitesse_palier_kmh ? _p.acceleration_kmh_s : _p.acceleration_haute_kmh_s) * h;   // deux allures
    if (_vitesse > _p.vitesse_max_kmh) _vitesse = _p.vitesse_max_kmh;
    const float rel = vitesse_relative();
    _defilement += _vitesse * _p.px_par_kmh * h;
    _distance_m += _vitesse / 3.6f * h;

    // Trafic : descend à la vitesse relative ; doublé sous la Clio ; parti sous l'écran.
    const float bas_joueur = _p.joueur_haut + _p.voiture_h;
    int libres = 0;
    for (Voiture &o : _voitures) {
        if (!o.active) {
            ++libres;
            continue;
        }
        o.y += rel * h;
        if (!o.doublee && o.y > bas_joueur) {
            o.doublee = true;
            ++_doublees;
        }
        if (o.y > _p.bas_ecran) {
            o.active = false;
            ++libres;
        }
    }
    if (_p.generer && _prochaines_voies != 0) {
        _prochaine_y += rel * h;
        if (_prochaine_y >= _p.apparition_y) {
            if (libres >= nb_voies_masque(_prochaines_voies)) {
                poser_ligne();
            } else {
                _prochaine_y = _p.apparition_y;   // attend de la place : l'écart ne fait que grandir
            }
        }
    }

    // Clio : vers la cible, vitesse latérale bornée, bloquée aux bords.
    const float pas_max = _p.vitesse_laterale_max * h;
    const float dx = borne(_cible - _x, -pas_max, pas_max);
    _x = borne(_x + dx, x_min(), x_max());
    const float vx = dx / h;
    _vx_lisse += (vx - _vx_lisse) * (h / (_p.virage_tau_s + h));

    for (const Voiture &o : _voitures) {
        if (touche(o)) {
            accident();
            return;
        }
    }
}

/* --- Pilote automatique --- */

float cible_pilote(const Partie &p)
{
    const Params &q = p.params();
    if (p.etat() != Etat::EN_JEU) {
        return p.centre_voie(NB_VOIES / 2);
    }
    constexpr float LOIN = 100000.0f;
    // Pour chaque voie : espace libre devant la Clio (bas de la voiture la plus proche → haut de la
    // Clio, px ; négatif : déjà à sa hauteur). Les voitures déjà passées sous la Clio ne comptent plus.
    float libre[NB_VOIES];
    for (float &l : libre) l = LOIN;
    const float haut = q.joueur_haut + q.marge;
    const float bas = q.joueur_haut + q.voiture_h - q.marge;
    for (int i = 0; i < MAX_VOITURES; ++i) {
        const Voiture &o = p.voiture(i);
        if (!o.active || o.y >= bas) continue;
        const float d = haut - (o.y + q.voiture_h);
        if (d < libre[o.voie]) libre[o.voie] = d;
    }
    const float x = p.joueur_x();
    const float rel = p.vitesse_relative();
    const float vl = q.vitesse_laterale_max > 1.0f ? q.vitesse_laterale_max : 1.0f;
    const int ici = p.voie_de(x);
    int meilleure = ici;
    float meilleur_libre = libre[ici];
    float meilleure_dist = std::fabs(p.centre_voie(ici) - x);
    for (int v = 0; v < NB_VOIES; ++v) {
        if (v == ici) continue;
        // Chaque voie traversée (et celle d'arrivée) doit rester libre le temps d'y passer.
        bool possible = true;
        const int sens = v > ici ? 1 : -1;
        for (int k = ici + sens; possible; k += sens) {
            const float t = (std::fabs(p.centre_voie(k) - x) + p.largeur_voie() / 2.0f) / vl;
            if (libre[k] <= rel * t + 4.0f) possible = false;
            if (k == v) break;
        }
        if (!possible) continue;
        const float dist = std::fabs(p.centre_voie(v) - x);
        if (libre[v] > meilleur_libre + 1.0f || (libre[v] > meilleur_libre - 1.0f && dist < meilleure_dist)) {
            meilleure = v;
            meilleur_libre = libre[v];
            meilleure_dist = dist;
        }
    }
    return p.centre_voie(meilleure);
}

} // namespace montre::course
