/*
 * Jeu de casse-briques (règles seulement, voir casse_briques.hpp).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "casse_briques.hpp"

#include <cmath>

namespace montre::briques {

namespace {

constexpr float RAD = 0.01745329252f;

float borner(float v, float mini, float maxi)
{
    return v < mini ? mini : (v > maxi ? maxi : v);
}

// Dispositions des niveaux (RANGEES × COLONNES), propres à ce jeu.
const char *const D_BANDES[RANGEES] = {
    ".......",
    "#######",
    "#######",
    "#######",
    "#######",
    ".......",
};
const char *const D_TOIT[RANGEES] = {
    "...#...",
    "..###..",
    ".#####.",
    "#######",
    "#######",
    ".......",
};
const char *const D_DAMIER[RANGEES] = {
    "#.#.#.#",
    ".#.#.#.",
    "#.#.#.#",
    ".#.#.#.",
    "#.#.#.#",
    ".#.#.#.",
};
const char *const D_FENETRES[RANGEES] = {
    "#######",
    "#..#..#",
    "#..#..#",
    "#######",
    ".......",
    "#.#.#.#",
};
const char *const D_ENTONNOIR[RANGEES] = {
    "#.....#",
    "##...##",
    "###.###",
    ".#####.",
    "..###..",
    "...#...",
};
const char *const *const DISPOSITIONS[NB_DISPOSITIONS] = {D_BANDES, D_TOIT, D_DAMIER, D_FENETRES, D_ENTONNOIR};

} // namespace

const char *const *disposition(int n)
{
    if (n < 0) n = 0;
    return DISPOSITIONS[n % NB_DISPOSITIONS];
}

int briques_disposition(int n)
{
    const char *const *d = disposition(n);
    int total = 0;
    for (int r = 0; r < RANGEES; ++r) {
        for (int c = 0; c < COLONNES && d[r][c] != '\0'; ++c) {
            if (d[r][c] == '#') ++total;
        }
    }
    return total;
}

/* --- Partie --- */

void Partie::initialiser(const Params &p, uint32_t graine)
{
    _p = p;
    _hasard.semer(graine);
    _record_battu = false;
    nouvelle_partie();
    _temps_etat = 1000.0f;   // première balle : pas de pause avant le premier lancer
}

void Partie::nouvelle_partie()
{
    _score = 0;
    _vies = _p.vies > 0 ? _p.vies : 1;
    _rx = _cible = (raquette_min() + raquette_max()) / 2.0f;
    _contact = Contact::AUCUN;
    _rebonds_raquette = 0;
    _cassees = 0;
    charger_niveau(1);
    preparer_vie();
}

float Partie::vitesse() const
{
    const float v = _p.vitesse_base + _p.vitesse_par_niveau * static_cast<float>(_niveau - 1);
    return v > _p.vitesse_max ? _p.vitesse_max : v;
}

float Partie::raquette_min() const
{
    return _p.gauche + _p.raquette_l / 2.0f;
}

float Partie::raquette_max() const
{
    return _p.droite - _p.raquette_l / 2.0f;
}

float Partie::brique_x(int colonne) const
{
    const float total = COLONNES * _p.brique_l + (COLONNES - 1) * _p.ecart_x;
    const float x0 = (_p.gauche + _p.droite) / 2.0f - total / 2.0f;
    return x0 + static_cast<float>(colonne) * (_p.brique_l + _p.ecart_x);
}

float Partie::brique_y(int rangee) const
{
    return _p.grille_y + static_cast<float>(rangee) * (_p.brique_h + _p.ecart_y);
}

void Partie::charger_niveau(int niveau)
{
    _niveau = niveau < 1 ? 1 : niveau;
    const char *const *d = disposition(_niveau - 1);
    _restantes = 0;
    for (int r = 0; r < RANGEES; ++r) {
        for (int c = 0; c < COLONNES; ++c) {
            Brique &b = _briques[r * COLONNES + c];
            b.x = brique_x(c);
            b.y = brique_y(r);
            b.couleur = static_cast<uint8_t>(r % NB_COULEURS);
            b.vivante = d[r][c] == '#';
            if (b.vivante) ++_restantes;
        }
    }
    if (_etat == Etat::EN_JEU) {
        normaliser();
    }
}

void Partie::preparer_vie()
{
    _etat = Etat::PRET;
    _temps_etat = 0.0f;
    _bx = _rx;
    _by = _p.raquette_y - _p.balle_r - 0.5f;
    _vx = _vy = 0.0f;
}

bool Partie::lancer()
{
    if (_etat == Etat::PRET) {
        if (_temps_etat < _p.pause_vie_s) {
            return false;
        }
        const float a = (_p.lancer_min_deg + _hasard.entre0et1() * (_p.lancer_max_deg - _p.lancer_min_deg)) * RAD;
        const float sens = (_hasard.suivant() & 0x100u) ? 1.0f : -1.0f;
        const float v = vitesse();
        _vx = sens * v * std::sin(a);
        _vy = -v * std::cos(a);
        normaliser();
        _etat = Etat::EN_JEU;
        _temps_etat = 0.0f;
        return true;
    }
    if (_etat == Etat::FIN && _temps_etat >= _p.pause_fin_s) {
        nouvelle_partie();
        return true;
    }
    return false;
}

void Partie::viser_commande(float c)
{
    c = borner(c, -1.0f, 1.0f);
    const float mi = raquette_min(), ma = raquette_max();
    _cible = (mi + ma) / 2.0f + c * (ma - mi) / 2.0f;
}

void Partie::viser_x(float x)
{
    _cible = borner(x, raquette_min(), raquette_max());
}

bool Partie::prendre_record_battu()
{
    const bool b = _record_battu;
    _record_battu = false;
    return b;
}

void Partie::normaliser()
{
    const float v = vitesse();
    const float ax = std::fabs(_vx), ay = std::fabs(_vy);
    float theta = (ax == 0.0f && ay == 0.0f) ? 90.0f : std::atan2(ay, ax) / RAD;   // depuis l'horizontale
    theta = borner(theta, _p.angle_min_horizontal_deg, 90.0f - _p.angle_min_vertical_deg);
    float sx = _vx > 0.0f ? 1.0f : (_vx < 0.0f ? -1.0f : 0.0f);
    if (sx == 0.0f) {
        sx = (_hasard.suivant() & 0x100u) ? 1.0f : -1.0f;
    }
    const float sy = _vy > 0.0f ? 1.0f : -1.0f;   // immobile : vers le haut
    _vx = sx * v * std::cos(theta * RAD);
    _vy = sy * v * std::sin(theta * RAD);
}

void Partie::perdre_vie()
{
    _contact = Contact::PERDUE;
    --_vies;
    if (_vies <= 0) {
        _vies = 0;
        _etat = Etat::FIN;
        _temps_etat = 0.0f;
        _vx = _vy = 0.0f;
        if (_score > _record) {
            _record = _score;
            _record_battu = true;
        }
        return;
    }
    preparer_vie();
}

bool Partie::collision_briques()
{
    const float r = _p.balle_r;
    int touchee = -1;
    float profondeur = 0.0f;
    for (int i = 0; i < MAX_BRIQUES; ++i) {
        const Brique &b = _briques[i];
        if (!b.vivante) continue;
        const float cx = borner(_bx, b.x, b.x + _p.brique_l);
        const float cy = borner(_by, b.y, b.y + _p.brique_h);
        const float dx = _bx - cx, dy = _by - cy;
        const float d2 = dx * dx + dy * dy;
        if (d2 >= r * r) continue;
        const float p = r - std::sqrt(d2);
        if (touchee < 0 || p > profondeur) {
            touchee = i;
            profondeur = p;
        }
    }
    if (touchee < 0) {
        return false;
    }
    Brique &b = _briques[touchee];
    const float g = b.x, d = b.x + _p.brique_l, h = b.y, ba = b.y + _p.brique_h;
    const float cx = borner(_bx, g, d), cy = borner(_by, h, ba);
    float dx = _bx - cx, dy = _by - cy;
    if (dx == 0.0f && dy == 0.0f) {
        // Centre dans la brique (ne devrait pas arriver avec les sous-pas) : sortie par le côté le plus proche.
        const float vers_g = _bx - g, vers_d = d - _bx, vers_h = _by - h, vers_b = ba - _by;
        const float m = std::fmin(std::fmin(vers_g, vers_d), std::fmin(vers_h, vers_b));
        if (m == vers_h) { dy = -1.0f; _by = h; }
        else if (m == vers_b) { dy = 1.0f; _by = ba; }
        else if (m == vers_g) { dx = -1.0f; _bx = g; }
        else { dx = 1.0f; _bx = d; }
    }
    if (dx == 0.0f) {
        // Dessus ou dessous.
        const float s = dy < 0.0f ? -1.0f : 1.0f;
        if (_vy * s < 0.0f) _vy = -_vy;
        _by = (s < 0.0f ? h : ba) + s * r;
        _contact = Contact::BRIQUE_FACE;
    } else if (dy == 0.0f) {
        const float s = dx < 0.0f ? -1.0f : 1.0f;
        if (_vx * s < 0.0f) _vx = -_vx;
        _bx = (s < 0.0f ? g : d) + s * r;
        _contact = Contact::BRIQUE_COTE;
    } else {
        // Coin : symétrie autour de la direction coin → centre de la balle.
        const float n = std::sqrt(dx * dx + dy * dy);
        const float nx = dx / n, ny = dy / n;
        const float vn = _vx * nx + _vy * ny;
        if (vn < 0.0f) {
            _vx -= 2.0f * vn * nx;
            _vy -= 2.0f * vn * ny;
        }
        _bx = cx + nx * r;
        _by = cy + ny * r;
        _contact = Contact::BRIQUE_COIN;
    }
    normaliser();
    b.vivante = false;
    --_restantes;
    ++_cassees;
    const int rangee = touchee / COLONNES;
    _score += _p.points_rangee_bas + _p.points_par_rangee * static_cast<uint32_t>(RANGEES - 1 - rangee);
    if (_restantes <= 0) {
        _restantes = 0;
        _score += _p.bonus_niveau * static_cast<uint32_t>(_niveau);
        _etat = Etat::NIVEAU_FINI;
        _temps_etat = 0.0f;
    }
    return true;
}

void Partie::collision_raquette()
{
    const float r = _p.balle_r;
    const float g = _rx - _p.raquette_l / 2.0f, d = _rx + _p.raquette_l / 2.0f;
    const float h = _p.raquette_y, ba = _p.raquette_y + _p.raquette_h;
    const float cx = borner(_bx, g, d), cy = borner(_by, h, ba);
    const float dx = _bx - cx, dy = _by - cy;
    if (dx * dx + dy * dy >= r * r) {
        return;
    }
    if (_by < h) {
        // Dessus (coins du haut compris) : l'angle de sortie dépend de l'endroit touché.
        if (_vy <= 0.0f) {
            return;     // la balle remonte déjà
        }
        const float off = borner((_bx - _rx) / (_p.raquette_l / 2.0f + r), -1.0f, 1.0f);
        float a = off * _p.angle_raquette_max_deg;
        if (std::fabs(a) < _p.angle_min_vertical_deg) {
            const float s = off > 0.0f ? 1.0f : (off < 0.0f ? -1.0f : (_vx >= 0.0f ? 1.0f : -1.0f));
            a = s * _p.angle_min_vertical_deg;
        }
        const float v = vitesse();
        _vx = v * std::sin(a * RAD);
        _vy = -v * std::cos(a * RAD);
        _by = h - r;
        _contact = Contact::RAQUETTE;
        ++_rebonds_raquette;
        normaliser();
        return;
    }
    // Côté (la balle est déjà plus bas que le dessus) : renvoyée sur le côté, elle est perdue.
    const float s = _bx < _rx ? -1.0f : 1.0f;
    _vx = s * std::fabs(_vx);
    _bx = (s < 0.0f ? g : d) + s * r;
    _contact = Contact::RAQUETTE_COTE;
    normaliser();
}

void Partie::pas(float dt)
{
    const float r = _p.balle_r;
    _bx += _vx * dt;
    _by += _vy * dt;
    if (_bx - r < _p.gauche) {
        _bx = _p.gauche + r;
        _vx = std::fabs(_vx);
        _contact = Contact::MUR;
    } else if (_bx + r > _p.droite) {
        _bx = _p.droite - r;
        _vx = -std::fabs(_vx);
        _contact = Contact::MUR;
    }
    if (_by - r < _p.haut) {
        _by = _p.haut + r;
        _vy = std::fabs(_vy);
        _contact = Contact::PLAFOND;
    }
    if (collision_briques()) {
        return;
    }
    collision_raquette();
    if (_by > _p.bas) {
        perdre_vie();
    }
}

void Partie::avancer(float dt_s)
{
    if (dt_s <= 0.0f) {
        return;
    }
    if (dt_s > 0.25f) {
        dt_s = 0.25f;
    }
    _temps_etat += dt_s;
    if (_etat == Etat::NIVEAU_FINI && _temps_etat >= _p.pause_niveau_s) {
        charger_niveau(_niveau + 1);
        preparer_vie();
    }
    // Sous-pas : ni la balle ni la raquette n'avancent de plus de pas_max_px à la fois.
    const float course_raquette = std::fabs(_cible - _rx);
    const float pas_raquette_max = _p.raquette_vitesse_max * dt_s;
    const float deplacement = course_raquette < pas_raquette_max ? course_raquette : pas_raquette_max;
    const float course_balle = _etat == Etat::EN_JEU ? vitesse() * dt_s : 0.0f;
    const float plus_long = deplacement > course_balle ? deplacement : course_balle;
    const float pas_max = _p.pas_max_px > 0.5f ? _p.pas_max_px : 0.5f;
    int n = static_cast<int>(std::ceil(plus_long / pas_max));
    if (n < 1) n = 1;
    if (n > 400) n = 400;
    const float h = dt_s / static_cast<float>(n);
    const float dr = (_cible > _rx ? 1.0f : -1.0f) * deplacement / static_cast<float>(n);
    for (int k = 0; k < n; ++k) {
        _rx = borner(_rx + dr, raquette_min(), raquette_max());
        if (_etat == Etat::PRET) {
            _bx = _rx;
            _by = _p.raquette_y - _p.balle_r - 0.5f;
        } else if (_etat == Etat::EN_JEU) {
            pas(h);
        }
    }
}

/* --- Essais --- */

void Partie::poser_balle(float x, float y, float vx, float vy)
{
    _bx = x;
    _by = y;
    _vx = vx;
    _vy = vy;
    _etat = Etat::EN_JEU;
    _temps_etat = 0.0f;
}

void Partie::vider_briques()
{
    for (Brique &b : _briques) {
        b.vivante = false;
    }
    _restantes = 0;
}

void Partie::poser_brique(int colonne, int rangee)
{
    if (colonne < 0 || colonne >= COLONNES || rangee < 0 || rangee >= RANGEES) {
        return;
    }
    Brique &b = _briques[rangee * COLONNES + colonne];
    b.x = brique_x(colonne);
    b.y = brique_y(rangee);
    b.couleur = static_cast<uint8_t>(rangee % NB_COULEURS);
    if (!b.vivante) {
        b.vivante = true;
        ++_restantes;
    }
}

void Partie::poser_raquette(float x)
{
    _rx = _cible = borner(x, raquette_min(), raquette_max());
}

/* --- Joueur de démonstration --- */

float cible_demo(const Partie &p)
{
    const Params &q = p.params();
    const float milieu = (p.raquette_min() + p.raquette_max()) / 2.0f;
    if (p.etat() != Etat::EN_JEU) {
        return p.etat() == Etat::PRET ? milieu : p.raquette_x();
    }
    const float r = q.balle_r;
    if (p.balle_vy() <= 0.0f) {
        return p.balle_x();          // la balle monte : la raquette la suit
    }
    // Point d'arrivée sur la raquette (rebonds sur les murs compris).
    const float y_arrivee = q.raquette_y - r;
    const float t = (y_arrivee - p.balle_y()) / p.balle_vy();
    float x = p.balle_x() + p.balle_vx() * (t > 0.0f ? t : 0.0f);
    const float mi = q.gauche + r, ma = q.droite - r, l = ma - mi;
    if (l > 0.0f) {
        float u = std::fmod(x - mi, 2.0f * l);
        if (u < 0.0f) u += 2.0f * l;
        x = mi + (u <= l ? u : 2.0f * l - u);
    }
    // Brique visée : une brique découverte par-dessous (aucune brique vivante plus bas dans sa colonne),
    // atteignable en ligne droite avec un angle que la raquette sait donner (14° à 50° de la verticale) ;
    // la plus basse, puis la plus proche. Sinon, celle dont l'angle est le moins hors de ces bornes.
    int vise = -1;
    float meilleur = 0.0f, a_vise = 0.0f;
    for (int i = 0; i < MAX_BRIQUES; ++i) {
        const Brique &b = p.brique(i);
        if (!b.vivante) continue;
        bool decouverte = true;
        for (int r = i / COLONNES + 1; r < RANGEES; ++r) {
            if (p.brique(r * COLONNES + i % COLONNES).vivante) decouverte = false;
        }
        if (!decouverte) continue;
        const float tx = b.x + q.brique_l / 2.0f, ty = b.y + q.brique_h;
        const float a = std::atan2(tx - x, y_arrivee - ty) / RAD;    // depuis la verticale
        const float aa = std::fabs(a);
        const float hors = aa < 14.0f ? 14.0f - aa : (aa > 50.0f ? aa - 50.0f : 0.0f);
        const float note = -hors * 100000.0f + b.y * 100.0f - std::fabs(tx - x);
        if (vise < 0 || note > meilleur) {
            vise = i;
            meilleur = note;
            a_vise = a;
        }
    }
    float off = 0.0f;
    if (vise >= 0) {
        // Petit écart qui change à chaque renvoi : la démonstration ne tourne jamais en rond.
        const float variation = static_cast<float>(static_cast<int>((p.rebonds_raquette() * 37u) % 11u) - 5) * 0.012f;
        off = borner(a_vise / q.angle_raquette_max_deg + variation, -0.85f, 0.85f);
    }
    return borner(x - off * (q.raquette_l / 2.0f + r), p.raquette_min(), p.raquette_max());
}

} // namespace montre::briques
