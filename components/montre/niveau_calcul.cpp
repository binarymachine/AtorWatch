/*
 * Niveau à bulle (calcul seulement, voir niveau_calcul.hpp).
 *
 * Lissage : moyenne glissante exponentielle de la pesanteur (le vecteur, pas les angles : rien ne
 * saute à ±180°), coefficient 1 - exp(-dt / tau) d'après le temps réel entre deux mesures. Une
 * mesure à plus de recalage_deg du vecteur lissé n'est pas mélangée ; si cela dure
 * recalage_mesures de suite (la montre a vraiment été déplacée), le lissage repart de la mesure.
 * Une mesure dont la norme est loin de 1 g (la montre bouge) est ignorée : les angles restent ceux
 * de la dernière position stable.
 *
 * Calibrage par position, méthode du demi-tour (raisonnement dans niveau_calcul.hpp).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "niveau_calcul.hpp"

#include <cmath>

namespace montre::niveau {

namespace {

constexpr float DEG = 57.29577951308232f;   // degrés par radian

float borner(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

float norme(float x, float y, float z)
{
    return std::sqrt(x * x + y * y + z * z);
}

// Angle ramené dans ]-180, 180].
float ramener(float a)
{
    while (a > 180.0f) a -= 360.0f;
    while (a <= -180.0f) a += 360.0f;
    return a;
}

// Roulis du centre de chaque bord (voir roulis()).
float centre_bord(Bord b)
{
    switch (b) {
    case Bord::BAS: return 0.0f;
    case Bord::GAUCHE: return 90.0f;
    case Bord::HAUT: return 180.0f;
    case Bord::DROITE: return -90.0f;
    }
    return 0.0f;
}

} // namespace

Position position_de(Mode m, Bord b)
{
    return m == Mode::PLAT ? Position::PLAT : static_cast<Position>(1 + (static_cast<int>(b) & 3));
}

bool est_plat(Position p)
{
    return p == Position::PLAT;
}

Bord bord_de(Position p)
{
    return p == Position::PLAT ? Bord::BAS : static_cast<Bord>((static_cast<int>(p) - 1) & 3);
}

void direction_bord(Bord b, int &dx, int &dy)
{
    // Bas de l'écran posé : la droite de la personne est 3 h ; la montre tournée d'un quart de
    // tour à chaque bord suivant.
    switch (b) {
    case Bord::BAS: dx = 1; dy = 0; return;
    case Bord::DROITE: dx = 0; dy = 1; return;
    case Bord::HAUT: dx = -1; dy = 0; return;
    case Bord::GAUCHE: dx = 0; dy = -1; return;
    }
    dx = 1;
    dy = 0;
}

float pente_plat_x(float x, float y, float z)
{
    const float n = norme(x, y, z);
    return n > 0.0f ? std::asin(borner(x / n, -1.0f, 1.0f)) * DEG : 0.0f;
}

float pente_plat_y(float x, float y, float z)
{
    const float n = norme(x, y, z);
    return n > 0.0f ? std::asin(borner(y / n, -1.0f, 1.0f)) * DEG : 0.0f;
}

float inclinaison_ecran(float x, float y, float z)
{
    const float n = norme(x, y, z);
    return n > 0.0f ? std::acos(borner(std::fabs(z) / n, 0.0f, 1.0f)) * DEG : 0.0f;
}

float roulis(float x, float y)
{
    return (x == 0.0f && y == 0.0f) ? 0.0f : std::atan2(x, y) * DEG;
}

Bord bord_le_plus_proche(float x, float y)
{
    const float r = roulis(x, y);
    if (r >= -45.0f && r < 45.0f) return Bord::BAS;
    if (r >= 45.0f && r < 135.0f) return Bord::GAUCHE;
    if (r >= -135.0f && r < -45.0f) return Bord::DROITE;
    return Bord::HAUT;
}

float angle_tranche(float x, float y, float z, Bord b)
{
    int dx = 0, dy = 0;
    direction_bord(b, dx, dy);
    const float n = norme(x, y, z);
    return n > 0.0f ? std::asin(borner((dx * x + dy * y) / n, -1.0f, 1.0f)) * DEG : 0.0f;
}

float inclinaison_depuis_pentes(float pente_x, float pente_y)
{
    const float sx = std::sin(pente_x / DEG), sy = std::sin(pente_y / DEG);
    const float s = sx * sx + sy * sy;
    return s >= 1.0f ? 90.0f : std::acos(std::sqrt(1.0f - s)) * DEG;
}

void corriger_plat(const float g[3], float decal_x_deg, float decal_y_deg, float sortie[3])
{
    // m : axe z du boîtier vu par le capteur. Rotation d'axe k = m × z (|k| = sin θ, cos θ = m_z),
    // formule de Rodrigues : v' = v cos θ + k × v + k (k · v) (1 - cos θ) / sin² θ ; m' = z.
    const float sx = std::sin(decal_x_deg / DEG), sy = std::sin(decal_y_deg / DEG);
    const float s2 = sx * sx + sy * sy;
    if (!(s2 > 1e-12f) || s2 >= 1.0f) {
        for (int i = 0; i < 3; ++i) sortie[i] = g[i];
        return;
    }
    const float c = std::sqrt(1.0f - s2);
    const float kx = sy, ky = -sx;                  // m × z = (m_y, -m_x, 0)
    const float kv = kx * g[0] + ky * g[1];
    const float f = kv * (1.0f - c) / s2;
    // k × v = (ky v_z, -kx v_z, kx v_y - ky v_x)
    sortie[0] = g[0] * c + ky * g[2] + kx * f;
    sortie[1] = g[1] * c - kx * g[2] + ky * f;
    sortie[2] = g[2] * c + kx * g[1] - ky * g[0];
}

float decalage_bulle(float angle_deg, float course_px, float a0_deg)
{
    const float a = std::fabs(angle_deg);
    const float d = course_px * a / (a + (a0_deg > 0.0f ? a0_deg : 1.0f));
    return angle_deg < 0.0f ? -d : d;
}

void bulle_plat(float pente_x, float pente_y, float course_px, float &dx, float &dy, float a0_deg)
{
    const float total = std::sqrt(pente_x * pente_x + pente_y * pente_y);
    if (total <= 0.0f) {
        dx = dy = 0.0f;
        return;
    }
    const float r = decalage_bulle(total, course_px, a0_deg);
    dx = r * pente_x / total;
    dy = r * pente_y / total;
}

float angle_entre(const float a[3], const float b[3])
{
    const float cx = a[1] * b[2] - a[2] * b[1];
    const float cy = a[2] * b[0] - a[0] * b[2];
    const float cz = a[0] * b[1] - a[1] * b[0];
    const float produit = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    const float croix = std::sqrt(cx * cx + cy * cy + cz * cz);
    return (croix == 0.0f && produit == 0.0f) ? 0.0f : std::atan2(croix, produit) * DEG;
}

void Niveau::remettre_a_zero()
{
    _pret = false;
    _t_ms = 0;
    _g[0] = _g[1] = _g[2] = 0.0f;
    _loin = 0;
    _invalides_suite = 0;
    _mode = Mode::PLAT;
    _bord = Bord::BAS;
    _de_niveau = false;
    _valides = _invalides = _recalages = 0;
    _rel = false;
    _etape = Etape::AUCUNE;
    _etape_auto = false;
    _refus = Refus::AUCUN;
    _fini = false;
}

bool Niveau::mesure(uint32_t t_ms, int32_t x, int32_t y, int32_t z)
{
    const float v[3] = {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
    const float n = norme(v[0], v[1], v[2]);
    if (n < static_cast<float>(_r.norme_min_mg) || n > static_cast<float>(_r.norme_max_mg)) {
        ++_invalides;
        if (_invalides_suite < 255) ++_invalides_suite;
        suivre_releve(t_ms, v, false);
        return false;
    }
    _invalides_suite = 0;
    ++_valides;
    if (!_pret) {
        for (int i = 0; i < 3; ++i) _g[i] = v[i];
        _pret = true;
        _t_ms = t_ms;
        _loin = 0;
        // Premier choix sans marge.
        _mode = inclinaison_ecran(_g[0], _g[1], _g[2]) < (_r.plat_vers_tranche_deg + _r.tranche_vers_plat_deg) / 2.0f
                    ? Mode::PLAT : Mode::TRANCHE;
        _bord = bord_le_plus_proche(_g[0], _g[1]);
        _de_niveau = false;
        suivre_niveau();
        suivre_releve(t_ms, v, true);
        return true;
    }
    float dt = static_cast<float>(t_ms - _t_ms) / 1000.0f;
    _t_ms = t_ms;
    dt = borner(dt, 0.0f, 0.2f);
    if (angle_entre(v, _g) > _r.recalage_deg) {
        if (++_loin >= _r.recalage_mesures) {
            for (int i = 0; i < 3; ++i) _g[i] = v[i];
            _loin = 0;
            ++_recalages;
        }
    } else {
        _loin = 0;
        const float a = _r.tau_s > 0.0f ? 1.0f - std::exp(-dt / _r.tau_s) : 1.0f;
        for (int i = 0; i < 3; ++i) _g[i] += a * (v[i] - _g[i]);
    }
    choisir_mode();
    suivre_niveau();
    suivre_releve(t_ms, v, true);
    return true;
}

void Niveau::choisir_mode()
{
    const float incl = inclinaison_ecran(_g[0], _g[1], _g[2]);
    if (_mode == Mode::PLAT && incl > _r.plat_vers_tranche_deg) {
        _mode = Mode::TRANCHE;
        _bord = bord_le_plus_proche(_g[0], _g[1]);
        _de_niveau = false;
    } else if (_mode == Mode::TRANCHE && incl < _r.tranche_vers_plat_deg) {
        _mode = Mode::PLAT;
        _de_niveau = false;
    }
    if (_mode == Mode::TRANCHE) {
        const float ecart = ramener(roulis(_g[0], _g[1]) - centre_bord(_bord));
        if (std::fabs(ecart) > _r.bord_change_deg) {
            _bord = bord_le_plus_proche(_g[0], _g[1]);
            _de_niveau = false;
        }
    }
}

void Niveau::suivre_niveau()
{
    const Etat e = etat();
    const float pire = e.mode == Mode::PLAT ? std::fmax(std::fabs(e.pente_x), std::fabs(e.pente_y)) : std::fabs(e.tranche);
    if (_de_niveau) {
        if (pire > _r.niveau_sortie_deg) _de_niveau = false;
    } else if (pire <= _r.niveau_entree_deg) {
        _de_niveau = true;
    }
}

// Le calibrage à plat (inclinaison du capteur par rapport au boîtier) sert aussi sur la tranche : sans
// lui, quand l'écran n'est pas tout à fait vertical, l'inclinaison du capteur mêle ce dévers à l'angle
// du bord (0,08° pour 3° de dévers dans les essais). Le décalage de chaque bord est mesuré, puis
// appliqué, après cette correction ; refaire le calibrage à plat ne le change qu'au second ordre.
void Niveau::corriger_si_plat_calibre(const float g[3], float c[3]) const
{
    const Calibrage &plat = _cal[static_cast<int>(Position::PLAT)];
    if (plat.fait) {
        corriger_plat(g, plat.a, plat.b, c);
    } else {
        for (int i = 0; i < 3; ++i) c[i] = g[i];
    }
}

void Niveau::angles_calibres(const float g[3], float &x, float &y, float &t) const
{
    float c[3];
    corriger_si_plat_calibre(g, c);
    x = pente_plat_x(c[0], c[1], c[2]);
    y = pente_plat_y(c[0], c[1], c[2]);
    t = angle_tranche(c[0], c[1], c[2], _bord);
    const Calibrage &bord = _cal[static_cast<int>(position_de(Mode::TRANCHE, _bord))];
    if (bord.fait) t -= bord.a;
}

Etat Niveau::etat() const
{
    Etat e;
    e.pret = _pret;
    e.bouge = _invalides_suite >= _r.bouge_mesures;
    e.mode = _mode;
    e.bord = _bord;
    e.position = position_de(_mode, _bord);
    e.gx = _g[0];
    e.gy = _g[1];
    e.gz = _g[2];
    e.valides = _valides;
    e.invalides = _invalides;
    e.recalages = _recalages;
    const Calibrage &plat = _cal[static_cast<int>(Position::PLAT)];
    const Calibrage &bord = _cal[static_cast<int>(position_de(Mode::TRANCHE, _bord))];
    e.calibre = _cal[static_cast<int>(e.position)].fait;
    e.decal_x = plat.fait ? plat.a : 0.0f;
    e.decal_y = plat.fait ? plat.b : 0.0f;
    e.decal_t = bord.fait ? bord.a : 0.0f;
    e.relatif = _rel;
    e.relatif_ici = _rel && _rel_pos == e.position;
    e.relatif_position = _rel_pos;
    e.relatif_x = _rel_x;
    e.relatif_y = _rel_y;
    e.relatif_t = _rel_t;
    e.etape = _etape;
    e.etape_auto = _etape_auto;
    e.etape_position = (_etape == Etape::TOURNER || _etape == Etape::RELEVE_2) ? _p1 : e.position;
    e.releve_ms = ((_etape == Etape::RELEVE_1 || _etape == Etape::RELEVE_2) && _fenetre_n > 0) ? _t_ms - _fenetre_debut_ms : 0;
    e.refus = _refus;
    e.evenements = _evenements;
    e.fini = _fini;
    e.fini_position = _fini_pos;
    e.surface_x = _surface_x;
    e.surface_y = _surface_y;
    if (!_pret) {
        return e;
    }
    e.brut_x = pente_plat_x(_g[0], _g[1], _g[2]);
    e.brut_y = pente_plat_y(_g[0], _g[1], _g[2]);
    e.brut_tranche = angle_tranche(_g[0], _g[1], _g[2], _bord);
    angles_calibres(_g, e.pente_x, e.pente_y, e.tranche);
    if (e.relatif_ici) {
        e.pente_x -= _rel_x;
        e.pente_y -= _rel_y;
        e.tranche -= _rel_t;
    }
    e.inclinaison = inclinaison_depuis_pentes(e.pente_x, e.pente_y);
    e.de_niveau = _de_niveau;
    return e;
}

bool Niveau::definir_calibrage(Position p, bool fait, float a, float b)
{
    Calibrage &c = _cal[static_cast<int>(p) % NB_POSITIONS];
    if (!est_plat(p)) b = 0.0f;
    const float m = _r.calibrage_max_deg;
    const bool bon = fait && std::isfinite(a) && std::isfinite(b) && std::fabs(a) <= m && std::fabs(b) <= m &&
                     (!est_plat(p) || inclinaison_depuis_pentes(a, b) <= m);
    c.fait = bon;
    c.a = bon ? a : 0.0f;
    c.b = bon ? b : 0.0f;
    if (_pret) suivre_niveau();
    return bon;
}

Calibrage Niveau::calibrage(Position p) const
{
    return _cal[static_cast<int>(p) % NB_POSITIONS];
}

void Niveau::oublier_calibrages()
{
    for (Calibrage &c : _cal) c = Calibrage();
    if (_pret) suivre_niveau();
}

void Niveau::calibrer_commencer(bool automatique)
{
    _etape = Etape::POSER;
    _etape_auto = automatique;
    _refus = Refus::AUCUN;
    _fenetre_n = 0;
    _rel = false;       // un zéro relatif pris avant le calibrage n'aurait plus de sens après
}

void Niveau::calibrer_annuler()
{
    _etape = Etape::AUCUNE;
    _etape_auto = false;
    _fenetre_n = 0;
}

bool Niveau::calibrer_etape(uint32_t t_ms)
{
    if (_etape != Etape::POSER && _etape != Etape::TOURNER) {
        return false;
    }
    if (!_pret) {
        refuser(Refus::PAS_PRET, _etape);
        return false;
    }
    _etape = _etape == Etape::POSER ? Etape::RELEVE_1 : Etape::RELEVE_2;
    _refus = Refus::AUCUN;
    _releve_debut_ms = t_ms;
    _fenetre_n = 0;
    return true;
}

void Niveau::calibrage_auto()
{
    if (!_pret || _invalides_suite >= _r.bouge_mesures) {
        return;
    }
    const bool calibree = _cal[static_cast<int>(position_de(_mode, _bord))].fait;
    if (_etape == Etape::AUCUNE && !calibree) {
        calibrer_commencer(true);
    } else if (_etape == Etape::POSER && _etape_auto && calibree) {
        calibrer_annuler();
    }
}

void Niveau::refuser(Refus r, Etape retour)
{
    _refus = r;
    _etape = retour;
    _fenetre_n = 0;
    _fini = false;
    ++_evenements;
}

// Relevé en cours : on attend releve_attente_ms après l'appui, puis il faut releve_duree_ms de mesures
// valides, toutes à moins de releve_bouge_deg de leur moyenne, sur la même position. Sinon la fenêtre
// recommence ; au-delà de releve_max_ms après l'appui, refusé (la montre bouge).
void Niveau::suivre_releve(uint32_t t_ms, const float v[3], bool valide)
{
    if (_etape != Etape::RELEVE_1 && _etape != Etape::RELEVE_2) {
        return;
    }
    const uint32_t depuis = t_ms - _releve_debut_ms;
    if (depuis > _r.releve_max_ms) {
        refuser(Refus::BOUGE, _etape == Etape::RELEVE_1 ? Etape::POSER : Etape::TOURNER);
        return;
    }
    if (depuis < _r.releve_attente_ms) {
        return;
    }
    if (!valide) {
        _fenetre_n = 0;
        return;
    }
    const Position p = position_de(_mode, _bord);
    bool recommencer = _fenetre_n == 0 || p != _fenetre_pos;
    if (!recommencer) {
        const float moyenne[3] = {_fenetre_somme[0] / _fenetre_n, _fenetre_somme[1] / _fenetre_n,
                                  _fenetre_somme[2] / _fenetre_n};
        recommencer = angle_entre(v, moyenne) > _r.releve_bouge_deg;
    }
    if (recommencer) {
        _fenetre_debut_ms = t_ms;
        _fenetre_pos = p;
        _fenetre_n = 1;
        for (int i = 0; i < 3; ++i) _fenetre_somme[i] = v[i];
        return;
    }
    for (int i = 0; i < 3; ++i) _fenetre_somme[i] += v[i];
    if (_fenetre_n < 65535) ++_fenetre_n;
    if (_fenetre_n >= _r.releve_min_mesures && t_ms - _fenetre_debut_ms >= _r.releve_duree_ms) {
        fin_releve();
    }
}

void Niveau::fin_releve()
{
    const float r[3] = {_fenetre_somme[0] / _fenetre_n, _fenetre_somme[1] / _fenetre_n, _fenetre_somme[2] / _fenetre_n};
    const Position p = _fenetre_pos;
    _fenetre_n = 0;
    if (_etape == Etape::RELEVE_1) {
        for (int i = 0; i < 3; ++i) _r1[i] = r[i];
        _p1 = p;
        _etape = Etape::TOURNER;
        return;
    }
    // Relevé 2.
    if (p != _p1) {
        refuser(Refus::POSITION_CHANGEE, Etape::TOURNER);
        return;
    }
    Calibrage c;
    c.fait = true;
    float sx = 0.0f, sy = 0.0f;
    if (est_plat(p)) {
        // Moyenne des deux pesanteurs (normées) : axe z du boîtier vu par le capteur.
        const float n1 = norme(_r1[0], _r1[1], _r1[2]), n2 = norme(r[0], r[1], r[2]);
        float m[3];
        for (int i = 0; i < 3; ++i) m[i] = _r1[i] / n1 + r[i] / n2;
        const float nm = norme(m[0], m[1], m[2]);
        if (!(nm > 0.0f) || m[2] <= 0.0f || inclinaison_ecran(m[0], m[1], m[2]) > _r.calibrage_max_deg) {
            refuser(Refus::TROP_DECALE, Etape::POSER);
            return;
        }
        c.a = std::asin(borner(m[0] / nm, -1.0f, 1.0f)) * DEG;
        c.b = std::asin(borner(m[1] / nm, -1.0f, 1.0f)) * DEG;
        // Pente de la surface (dans la position du relevé 1) : relevé 1 corrigé, c'est-à-dire la
        // demi-différence des deux relevés.
        float k[3];
        corriger_plat(_r1, c.a, c.b, k);
        sx = pente_plat_x(k[0], k[1], k[2]);
        sy = pente_plat_y(k[0], k[1], k[2]);
    } else {
        const Bord b = bord_de(p);
        float c1[3], c2[3];
        corriger_si_plat_calibre(_r1, c1);
        corriger_si_plat_calibre(r, c2);
        const float a1 = angle_tranche(c1[0], c1[1], c1[2], b), a2 = angle_tranche(c2[0], c2[1], c2[2], b);
        c.a = (a1 + a2) / 2.0f;
        if (std::fabs(c.a) > _r.calibrage_max_deg) {
            refuser(Refus::TROP_DECALE, Etape::POSER);
            return;
        }
        sx = (a1 - a2) / 2.0f;
    }
    _cal[static_cast<int>(p)] = c;
    _etape = Etape::AUCUNE;
    _etape_auto = false;
    _refus = Refus::AUCUN;
    _fini = true;
    _fini_pos = p;
    _surface_x = sx;
    _surface_y = sy;
    ++_evenements;
    suivre_niveau();
}

Relatif Niveau::basculer_relatif()
{
    if (_rel) {
        _rel = false;
        suivre_niveau();
        return Relatif::ANNULE;
    }
    if (!_pret || _invalides_suite >= _r.bouge_mesures) {
        return Relatif::PAS_PRET;
    }
    angles_calibres(_g, _rel_x, _rel_y, _rel_t);
    _rel_pos = position_de(_mode, _bord);
    _rel = true;
    suivre_niveau();
    return Relatif::PRIS;
}

bool Activite::mesure(uint32_t t_ms, float x, float y, float z, float seuil_deg)
{
    const float v[3] = {x, y, z};
    if (!_ref_ok) {
        for (int i = 0; i < 3; ++i) _ref[i] = v[i];
        _ref_ok = true;
        return false;
    }
    if (angle_entre(v, _ref) > seuil_deg) {
        for (int i = 0; i < 3; ++i) _ref[i] = v[i];
        _t_ms = t_ms;
        return true;
    }
    return false;
}

} // namespace montre::niveau
