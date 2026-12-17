/*
 * Essais sur le Mac (sans la montre) du calibrage du niveau à bulle (méthode du
 * demi-tour, un calibrage par position, refus, zéro relatif).
 *   sh tests/test_niveau_calibrage.sh
 *
 * Les mesures sont construites par la géométrie, pas avec les formules du programme :
 *  - le monde : z vers le haut ; la surface penchée ; la montre (son boîtier) posée dessus, à plat
 *    ou sur un bord, tournée sur place d'un angle psi autour de la normale à la surface ;
 *  - la pesanteur vue par le BOÎTIER (u_b) donne la valeur attendue (angle d'un bord du boîtier avec
 *    l'horizontale, conventions de niveau_calcul.hpp) ;
 *  - le capteur est tourné par rapport au boîtier d'une rotation fixe M (le défaut de la montre) : il
 *    mesure M u_b (en mg) ; c'est ce que reçoit le calcul ;
 *  - sur un bord, le bord du boîtier n'est pas d'équerre (rotation beta dans le plan de l'écran,
 *    différente pour chaque bord) : c'est ce qui fait un décalage différent par bord.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

#include "../components/montre/niveau_calcul.hpp"

namespace n = montre::niveau;

static int s_echecs = 0;
static int s_essais = 0;

#define VERIFIER(cond, texte)                                                   \
    do {                                                                        \
        ++s_essais;                                                             \
        if (!(cond)) {                                                          \
            ++s_echecs;                                                         \
            std::printf("ÉCHEC : %s (ligne %d)\n", texte, __LINE__);            \
        }                                                                       \
    } while (0)

#define PROCHE(a, b, tol, texte)                                                \
    do {                                                                        \
        ++s_essais;                                                             \
        if (!(std::fabs((a) - (b)) <= (tol))) {                                 \
            ++s_echecs;                                                         \
            std::printf("ÉCHEC : %s : %.4f au lieu de %.4f (ligne %d)\n", texte, \
                        static_cast<double>(a), static_cast<double>(b), __LINE__); \
        }                                                                       \
    } while (0)

constexpr double PI = 3.14159265358979323846;
constexpr double RAD = PI / 180.0;
constexpr double G = 1052.0;   // norme mesurée à plat sur la montre (mg)
constexpr float TOL = 0.05f;   // demandé : ±0,05°

struct V3 {
    double x, y, z;
};

static V3 plus(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 fois(V3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
static double scal(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 unitaire(V3 a) { return fois(a, 1.0 / std::sqrt(scal(a, a))); }
static V3 croix(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static double deg_asin(double v) { return std::asin(v) / RAD; }

// Rotation de v autour de l'axe unitaire k, d'un angle a (degrés), formule de Rodrigues.
static V3 tourner(V3 v, V3 k, double a)
{
    const double c = std::cos(a * RAD), s = std::sin(a * RAD);
    const double kv = scal(k, v);
    const V3 kxv = croix(k, v);
    return {v.x * c + kxv.x * s + k.x * kv * (1 - c), v.y * c + kxv.y * s + k.y * kv * (1 - c),
            v.z * c + kxv.z * s + k.z * kv * (1 - c)};
}

// Défaut de la montre : le capteur voit M u_b. M = (rotation de lacet dans le plan de l'écran, puis
// rotation la plus courte qui amène z sur (sin dx, sin dy, …)) : sur une surface de niveau, à plat,
// le capteur lit exactement dx et dy.
struct Defaut {
    double dx = 0, dy = 0;     // décalage à plat (degrés)
    double lacet = 0;          // rotation dans le plan de l'écran (degrés)
    V3 appliquer(V3 u) const
    {
        V3 v = tourner(u, {0, 0, 1}, lacet);
        const V3 m = {std::sin(dx * RAD), std::sin(dy * RAD),
                      std::sqrt(1 - std::sin(dx * RAD) * std::sin(dx * RAD) - std::sin(dy * RAD) * std::sin(dy * RAD))};
        const V3 k = croix({0, 0, 1}, m);
        const double s = std::sqrt(scal(k, k));
        if (s < 1e-15) return v;
        return tourner(v, fois(k, 1 / s), std::atan2(s, m.z) / RAD);
    }
};

// Ce que reçoit le calcul : mg arrondis à l'entier, comme le capteur.
struct Mesure {
    int32_t x, y, z;
};
static Mesure mesurer(const Defaut &d, V3 u_boitier, int bruit_mg = 0);

// Bruit reproductible, entier, dans [-a, a].
static uint32_t s_hasard = 12345;
static int bruit(int a)
{
    if (a <= 0) return 0;
    s_hasard = s_hasard * 1664525u + 1013904223u;
    return static_cast<int>((s_hasard >> 8) % static_cast<uint32_t>(2 * a + 1)) - a;
}

static Mesure mesurer(const Defaut &d, V3 u_boitier, int bruit_mg)
{
    const V3 g = fois(d.appliquer(unitaire(u_boitier)), G);
    return {static_cast<int32_t>(std::lround(g.x)) + bruit(bruit_mg), static_cast<int32_t>(std::lround(g.y)) + bruit(bruit_mg),
            static_cast<int32_t>(std::lround(g.z)) + bruit(bruit_mg)};
}

/* --- Poses --- */

// À plat sur une surface penchée. La surface : rotation de pente_x autour de -y puis de pente_y
// autour de +x (sa normale). La montre tournée sur place de psi degrés autour de cette normale.
// Rend la pesanteur vue par le boîtier et les angles attendus de ses bords 3 h et 12 h.
struct Pose {
    V3 u;           // pesanteur (vers le haut, unitaire), repère du boîtier
    double x, y;    // angle attendu du bord 3 h, du bord 12 h (degrés)
};

static Pose a_plat(double surf_x, double surf_y, double psi)
{
    // Axes du boîtier dans le monde.
    V3 ax[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (V3 &a : ax) {
        a = tourner(a, {0, 0, 1}, psi);          // tournée sur place (surface encore de niveau)
        a = tourner(a, {0, -1, 0}, surf_x);      // puis la surface penchée (côté +x relevé)
        a = tourner(a, {1, 0, 0}, surf_y);       // (côté +y relevé)
    }
    const V3 haut = {0, 0, 1};
    Pose p;
    p.u = {scal(haut, ax[0]), scal(haut, ax[1]), scal(haut, ax[2])};
    p.x = deg_asin(p.u.x);
    p.y = deg_asin(p.u.y);
    return p;
}

// Sur le bord b : la surface penchée de pente degrés le long du bord (son extrémité « droite »
// relevée) et de devers degrés en travers ; le bord du boîtier pas d'équerre de beta degrés ; la
// montre tournée sur place d'un demi-tour si demi_tour. Rend la pesanteur vue par le boîtier et
// l'angle attendu du bord posé.
struct PoseBord {
    V3 u;
    double angle;
};

static PoseBord sur_bord(n::Bord b, double pente, double beta, bool demi_tour, double devers = 0.0)
{
    // Repère du boîtier : n = perpendiculaire à la face posée, d = « droite » du bord, z = écran.
    // Bord bas : n = 12 h, d = 3 h ; chaque bord suivant : un quart de tour dans le plan de l'écran
    // (ce qui était vers 12 h va vers 9 h), comme tests/test_niveau.cpp.
    V3 nn = {0, 1, 0}, d = {1, 0, 0};
    for (int i = 0; i < static_cast<int>(b); ++i) {
        nn = {-nn.y, nn.x, 0};
        d = {-d.y, d.x, 0};
    }
    // Bord pas d'équerre : la face posée est tournée de -beta dans le plan de l'écran (sur une surface
    // de niveau, le capteur lit alors +beta sur ce bord).
    nn = tourner(nn, {0, 0, 1}, -beta);
    d = tourner(d, {0, 0, 1}, -beta);
    const V3 z = {0, 0, 1};
    // Pesanteur : la verticale de la surface (n) penchée de pente le long du bord et de devers en travers.
    V3 u = unitaire(plus(plus(fois(nn, std::cos(pente * RAD) * std::cos(devers * RAD)), fois(d, std::sin(pente * RAD))),
                         fois(z, std::cos(pente * RAD) * std::sin(devers * RAD))));
    if (demi_tour) {
        // Rotation de 180° autour de la verticale de la surface (n) : u → 2 (n·u) n − u.
        u = plus(fois(nn, 2 * scal(nn, u)), fois(u, -1));
    }
    PoseBord p;
    p.u = u;
    p.angle = deg_asin(scal(u, d));
    return p;
}

/* --- Conduite du calcul --- */

static uint32_t s_t = 0;
static void donner(n::Niveau &niv, const Defaut &d, V3 u, int fois_ = 200, int bruit_mg = 0)
{
    for (int i = 0; i < fois_; ++i) {
        s_t += 10;
        const Mesure m = mesurer(d, u, bruit_mg);
        niv.mesure(s_t, m.x, m.y, m.z);
    }
}

// Calibrage complet : relevé 1 sur u1, demi-tour, relevé 2 sur u2. Rend l'état à la fin.
static n::Etat calibrer(n::Niveau &niv, const Defaut &d, V3 u1, V3 u2, int bruit_mg = 0)
{
    donner(niv, d, u1, 100, bruit_mg);
    niv.calibrer_commencer(false);
    niv.calibrer_etape(s_t);
    donner(niv, d, u1, 200, bruit_mg);           // 0,5 s d'attente + 1 s de relevé, et de la marge
    donner(niv, d, u2, 100, bruit_mg);           // demi-tour fait, posée
    niv.calibrer_etape(s_t);
    donner(niv, d, u2, 200, bruit_mg);
    return niv.etat();
}

static char s_texte[200];
static float s_pire_plat = 0.0f, s_pire_bord = 0.0f;   // plus grand écart (degrés) des essais principaux
#define T(...) (std::snprintf(s_texte, sizeof(s_texte), __VA_ARGS__), s_texte)

/* --- À plat : méthode du demi-tour --- */

static void essais_plat()
{
    struct Cas {
        double sx, sy;      // pente de la surface
        double dx, dy;      // décalage de la montre
    };
    const Cas cas[] = {{1.0, -0.5, -0.8, -3.2}, {1.0, -0.5, 4.0, 3.0}, {0.0, 0.0, -0.8, -3.2}, {0.0, 0.0, 4.0, 3.0},
                       {-2.0, 1.5, 4.0, 3.0}};
    for (const Cas &c : cas) {
        Defaut d;
        d.dx = c.dx;
        d.dy = c.dy;
        n::Niveau niv;
        // Sans calibrage : le décalage de la montre fausse la mesure.
        donner(niv, d, a_plat(c.sx, c.sy, 0).u);
        const n::Etat avant = niv.etat();
        VERIFIER(!avant.calibre, T("plat (surface %+.1f %+.1f, montre %+.1f %+.1f) : pas calibré au départ", c.sx, c.sy, c.dx, c.dy));
        VERIFIER(std::fabs(avant.pente_x - c.sx) > 0.5f || std::fabs(avant.pente_y - c.sy) > 0.5f,
                 T("plat (montre %+.1f %+.1f) : faux sans calibrage", c.dx, c.dy));
        const n::Etat e = calibrer(niv, d, a_plat(c.sx, c.sy, 0).u, a_plat(c.sx, c.sy, 180).u);
        VERIFIER(e.etape == n::Etape::AUCUNE && e.fini && e.refus == n::Refus::AUCUN && e.calibre,
                 T("plat (surface %+.1f %+.1f, montre %+.1f %+.1f) : calibré", c.sx, c.sy, c.dx, c.dy));
        PROCHE(e.decal_x, static_cast<float>(c.dx), TOL, T("plat (surface %+.1f %+.1f) : décalage gauche-droite trouvé", c.sx, c.sy));
        PROCHE(e.decal_y, static_cast<float>(c.dy), TOL, T("plat (surface %+.1f %+.1f) : décalage haut-bas trouvé", c.sx, c.sy));
        const Pose p0 = a_plat(c.sx, c.sy, 0);
        PROCHE(e.surface_x, static_cast<float>(p0.x), TOL, T("plat (surface %+.1f %+.1f) : pente de la surface trouvée (gauche-droite)", c.sx, c.sy));
        PROCHE(e.surface_y, static_cast<float>(p0.y), TOL, T("plat (surface %+.1f %+.1f) : pente de la surface trouvée (haut-bas)", c.sx, c.sy));
        // Ensuite, la montre tournée sur la surface : la mesure suit la pente vraie de ses bords.
        for (double psi : {0.0, 90.0, 180.0, 270.0, 37.0}) {
            const Pose p = a_plat(c.sx, c.sy, psi);
            donner(niv, d, p.u);
            const n::Etat f = niv.etat();
            s_pire_plat = std::fmax(s_pire_plat, std::fmax(std::fabs(f.pente_x - static_cast<float>(p.x)),
                                                           std::fabs(f.pente_y - static_cast<float>(p.y))));
            PROCHE(f.pente_x, static_cast<float>(p.x), TOL,
                   T("plat (surface %+.1f %+.1f, montre %+.1f %+.1f), tournée de %.0f° : gauche-droite", c.sx, c.sy, c.dx, c.dy, psi));
            PROCHE(f.pente_y, static_cast<float>(p.y), TOL,
                   T("plat (surface %+.1f %+.1f, montre %+.1f %+.1f), tournée de %.0f° : haut-bas", c.sx, c.sy, c.dx, c.dy, psi));
            if (c.sx == 0.0 && c.sy == 0.0) {
                PROCHE(f.pente_x, 0.0f, TOL, T("surface de niveau, tournée de %.0f° : 0,0° gauche-droite", psi));
                PROCHE(f.pente_y, 0.0f, TOL, T("surface de niveau, tournée de %.0f° : 0,0° haut-bas", psi));
                VERIFIER(f.de_niveau, T("surface de niveau, tournée de %.0f° : « de niveau »", psi));
            }
        }
    }
    // Contrôle de la géométrie de l'essai : à 0°, les bords suivent la pente de la surface ; à 180°,
    // le signe change (c'est ce qui rend la méthode juste).
    {
        const Pose p0 = a_plat(1.0, -0.5, 0), p180 = a_plat(1.0, -0.5, 180), p90 = a_plat(1.0, -0.5, 90);
        PROCHE(static_cast<float>(p0.x), 1.0f, 0.01f, "géométrie : surface 1,0° gauche-droite");
        PROCHE(static_cast<float>(p0.y), -0.5f, 0.01f, "géométrie : surface -0,5° haut-bas");
        PROCHE(static_cast<float>(p180.x), -1.0f, 0.01f, "géométrie : demi-tour, gauche-droite de signe opposé");
        PROCHE(static_cast<float>(p180.y), 0.5f, 0.01f, "géométrie : demi-tour, haut-bas de signe opposé");
        PROCHE(static_cast<float>(p90.x), -0.5f, 0.02f, "géométrie : quart de tour, gauche-droite = ancien haut-bas");
        PROCHE(static_cast<float>(p90.y), -1.0f, 0.02f, "géométrie : quart de tour, haut-bas = -ancien gauche-droite");
        // Le capteur décalé de -0,8° et -3,2° lit ces valeurs sur une surface de niveau.
        Defaut d;
        d.dx = -0.8;
        d.dy = -3.2;
        const V3 g = d.appliquer({0, 0, 1});
        PROCHE(static_cast<float>(deg_asin(g.x)), -0.8f, 1e-4f, "géométrie : défaut du capteur, x");
        PROCHE(static_cast<float>(deg_asin(g.y)), -3.2f, 1e-4f, "géométrie : défaut du capteur, y");
    }
    // Avec du bruit de ±5 mg sur chaque axe (moyenne sur 1 s) : toujours à 0,05° près.
    {
        Defaut d;
        d.dx = 4.0;
        d.dy = 3.0;
        n::Niveau niv;
        const n::Etat e = calibrer(niv, d, a_plat(1.0, -0.5, 0).u, a_plat(1.0, -0.5, 180).u, 5);
        VERIFIER(e.calibre, "plat, bruit ±5 mg : calibré");
        float pire = 0.0f;
        for (double psi : {0.0, 90.0, 180.0, 270.0}) {
            const Pose p = a_plat(1.0, -0.5, psi);
            donner(niv, d, p.u, 300);
            pire = std::fmax(pire, std::fabs(niv.etat().pente_x - static_cast<float>(p.x)));
            pire = std::fmax(pire, std::fabs(niv.etat().pente_y - static_cast<float>(p.y)));
        }
        VERIFIER(pire <= TOL, T("plat, bruit ±5 mg au calibrage : écart %.3f° (0,05° au plus)", pire));
        std::printf("  plat, bruit de ±5 mg pendant le calibrage : écart %.3f°\n", pire);
    }
    // Lacet du capteur (tourné de 2° dans le plan de l'écran) : pas vu à plat, erreur ≤ pente × lacet.
    {
        Defaut d;
        d.dx = -0.8;
        d.dy = -3.2;
        d.lacet = 2.0;
        n::Niveau niv;
        calibrer(niv, d, a_plat(1.0, -0.5, 0).u, a_plat(1.0, -0.5, 180).u);
        float pire = 0.0f;
        for (double psi : {0.0, 90.0, 180.0, 270.0}) {
            const Pose p = a_plat(1.0, -0.5, psi);
            donner(niv, d, p.u);
            pire = std::fmax(pire, std::fabs(niv.etat().pente_x - static_cast<float>(p.x)));
            pire = std::fmax(pire, std::fabs(niv.etat().pente_y - static_cast<float>(p.y)));
        }
        const float borne = static_cast<float>(std::sqrt(1.0 + 0.25) * 2.0 * RAD) + 0.01f;
        VERIFIER(pire <= borne, T("plat, lacet de 2° : écart %.3f° ≤ pente × lacet (%.3f°)", pire, borne));
        std::printf("  plat, capteur tourné de 2° dans le plan de l'écran : écart %.3f° (borne %.3f°)\n", pire, borne);
    }
}

/* --- Sur la tranche --- */

static void essais_tranche()
{
    const char *const NOMS[] = {"bas", "droite", "haut", "gauche"};
    // Décalage différent par bord (montre essayée : +5,2° sur un bord, +3° sur le flanc gauche).
    const double beta[4] = {5.2, -1.0, 2.0, 3.0};
    for (const Defaut &d : {Defaut{}, Defaut{-0.8, -3.2, 0.0}, Defaut{4.0, 3.0, 1.5}}) {
        n::Niveau niv;
        // À plat d'abord (calibrage à plat), pour vérifier que les bords ne le changent pas.
        calibrer(niv, d, a_plat(1.0, -0.5, 0).u, a_plat(1.0, -0.5, 180).u);
        const n::Calibrage plat = niv.calibrage(n::Position::PLAT);
        VERIFIER(plat.fait, "tranche : calibrage à plat fait d'abord");
        for (int ib = 0; ib < 4; ++ib) {
            const n::Bord b = static_cast<n::Bord>(ib);
            const n::Position pos = n::position_de(n::Mode::TRANCHE, b);
            n::Calibrage avant[n::NB_POSITIONS];
            for (int i = 0; i < n::NB_POSITIONS; ++i) avant[i] = niv.calibrage(static_cast<n::Position>(i));
            // Sans calibrage du bord : faux du décalage.
            donner(niv, d, sur_bord(b, 0.0, beta[ib], false).u);
            VERIFIER(niv.etat().mode == n::Mode::TRANCHE && niv.etat().bord == b && !niv.etat().calibre,
                     T("bord %s (lacet %.1f) : sur ce bord, pas calibré", NOMS[ib], d.lacet));
            const double pente = 1.0;   // surface penchée de 1° le long du bord
            const n::Etat e = calibrer(niv, d, sur_bord(b, pente, beta[ib], false).u, sur_bord(b, pente, beta[ib], true).u);
            VERIFIER(e.calibre && e.fini && e.fini_position == pos,
                     T("bord %s (défaut %+.1f %+.1f, lacet %.1f) : calibré", NOMS[ib], d.dx, d.dy, d.lacet));
            PROCHE(e.surface_x, static_cast<float>(pente), TOL, T("bord %s (lacet %.1f) : pente de la surface trouvée", NOMS[ib], d.lacet));
            for (bool demi : {false, true}) {
                for (double s : {pente, 0.0, -2.0}) {
                    const PoseBord p = sur_bord(b, s, beta[ib], demi);
                    donner(niv, d, p.u);
                    s_pire_bord = std::fmax(s_pire_bord, std::fabs(niv.etat().tranche - static_cast<float>(p.angle)));
                    PROCHE(niv.etat().tranche, static_cast<float>(p.angle), TOL,
                           T("bord %s (bord %+.1f°, défaut %+.1f %+.1f, lacet %.1f), surface %+.1f°%s", NOMS[ib], beta[ib], d.dx,
                             d.dy, d.lacet, s, demi ? ", demi-tour" : ""));
                }
            }
            // Contrôle de la géométrie : le demi-tour change le signe de l'angle du bord.
            PROCHE(static_cast<float>(sur_bord(b, 1.0, beta[ib], true).angle), -1.0f, 1e-4f,
                   T("géométrie : bord %s, demi-tour = signe opposé", NOMS[ib]));
            // Calibrer ce bord ne change ni les autres ni le calibrage à plat.
            bool autres = true;
            for (int i = 0; i < n::NB_POSITIONS; ++i) {
                if (i == static_cast<int>(pos)) continue;
                const n::Calibrage c = niv.calibrage(static_cast<n::Position>(i));
                if (c.fait != avant[i].fait || c.a != avant[i].a || c.b != avant[i].b) autres = false;
            }
            VERIFIER(autres, T("bord %s : les autres positions et le calibrage à plat inchangés", NOMS[ib]));
        }
        // Décalages de chaque bord : différents (c'est le défaut de chaque bord).
        const float d_bas = niv.calibrage(n::Position::BORD_BAS).a, d_gauche = niv.calibrage(n::Position::BORD_GAUCHE).a;
        VERIFIER(std::fabs(d_bas - d_gauche) > 1.5f, T("décalages des bords différents (bas %+.2f°, gauche %+.2f°)", d_bas, d_gauche));
        if (d.lacet == 0.0 && d.dx == 0.0) {
            std::printf("  bords pas d'équerre (+5,2 -1,0 +2,0 +3,0°) : décalages trouvés bas %+.2f droite %+.2f haut %+.2f gauche %+.2f\n",
                        niv.calibrage(n::Position::BORD_BAS).a, niv.calibrage(n::Position::BORD_DROITE).a,
                        niv.calibrage(n::Position::BORD_HAUT).a, niv.calibrage(n::Position::BORD_GAUCHE).a);
        }
        // Retour à plat : le calibrage à plat sert toujours.
        const Pose p = a_plat(1.0, -0.5, 90);
        donner(niv, d, p.u);
        PROCHE(niv.etat().pente_x, static_cast<float>(p.x), TOL, "retour à plat après les bords : gauche-droite");
        PROCHE(niv.etat().pente_y, static_cast<float>(p.y), TOL, "retour à plat après les bords : haut-bas");
    }
    // Écran pas tout à fait vertical (surface penchée de 3° en travers) : toujours juste (grâce au
    // calibrage à plat appliqué d'abord : sans lui, le défaut du capteur mêlerait le dévers à l'angle).
    // Calibrage à plat d'abord, comme au premier lancement.
    {
        Defaut d{-0.8, -3.2, 1.0};
        n::Niveau niv;
        calibrer(niv, d, a_plat(1.0, -0.5, 0).u, a_plat(1.0, -0.5, 180).u);
        calibrer(niv, d, sur_bord(n::Bord::BAS, 1.0, 5.2, false, 3.0).u, sur_bord(n::Bord::BAS, 1.0, 5.2, true, 3.0).u);
        float pire = 0.0f;
        for (bool demi : {false, true}) {
            for (double s : {1.0, 0.0, -2.0}) {
                const PoseBord p = sur_bord(n::Bord::BAS, s, 5.2, demi, 3.0);
                donner(niv, d, p.u);
                pire = std::fmax(pire, std::fabs(niv.etat().tranche - static_cast<float>(p.angle)));
            }
        }
        VERIFIER(pire <= TOL, T("bord bas, surface penchée de 3° en travers : écart %.3f°", pire));
        std::printf("  bord bas, écran penché de 3° (dévers) : écart %.3f°\n", pire);
    }
}

/* --- Sans demi-tour, refus --- */

static void essais_sans_demi_tour_et_refus()
{
    Defaut d{-0.8, -3.2, 0.0};
    // Sans demi-tour (deux relevés identiques) : un zéro simple. Juste sur une surface de niveau…
    {
        n::Niveau niv;
        const n::Etat e = calibrer(niv, d, a_plat(0, 0, 0).u, a_plat(0, 0, 0).u);
        VERIFIER(e.calibre, "sans demi-tour, surface de niveau : calibré");
        PROCHE(e.decal_x, -0.8f, TOL, "sans demi-tour, surface de niveau : décalage juste (x)");
        PROCHE(e.decal_y, -3.2f, TOL, "sans demi-tour, surface de niveau : décalage juste (y)");
        PROCHE(e.surface_x, 0.0f, 0.01f, "sans demi-tour : surface trouvée nulle");
    }
    // … sur une surface penchée, la mesure vaut 0 là où il a été pris (comme un zéro simple).
    {
        n::Niveau niv;
        const n::Etat e = calibrer(niv, d, a_plat(1.0, -0.5, 0).u, a_plat(1.0, -0.5, 0).u);
        VERIFIER(e.calibre, "sans demi-tour, surface penchée : calibré (rien ne permet de le voir)");
        PROCHE(e.pente_x, 0.0f, 0.01f, "sans demi-tour : 0 là où il a été pris (x)");
        PROCHE(e.pente_y, 0.0f, 0.01f, "sans demi-tour : 0 là où il a été pris (y)");
        PROCHE(e.surface_x, 0.0f, 0.01f, "sans demi-tour : surface trouvée nulle");
    }
    // Sur la tranche aussi.
    {
        n::Niveau niv;
        const n::Etat e = calibrer(niv, d, sur_bord(n::Bord::GAUCHE, 1.0, 3.0, false).u, sur_bord(n::Bord::GAUCHE, 1.0, 3.0, false).u);
        VERIFIER(e.calibre, "sans demi-tour, bord gauche : calibré");
        PROCHE(e.tranche, 0.0f, 0.01f, "sans demi-tour, bord gauche : 0 là où il a été pris");
    }
    // Refus : la montre bouge pendant tout le relevé (oscillation de ±3°).
    {
        n::Niveau niv;
        donner(niv, d, a_plat(0, 0, 0).u);
        niv.calibrer_commencer(false);
        VERIFIER(niv.etat().etape == n::Etape::POSER, "calibrage : étape 1");
        VERIFIER(niv.calibrer_etape(s_t), "appui : relevé 1");
        VERIFIER(niv.etat().etape == n::Etape::RELEVE_1, "relevé 1 en cours");
        const uint32_t ev = niv.etat().evenements;
        for (int i = 0; i < 700; ++i) {
            donner(niv, d, a_plat(3.0 * std::sin(i * 0.3), 0, 0).u, 1);
        }
        const n::Etat e = niv.etat();
        VERIFIER(e.refus == n::Refus::BOUGE && e.etape == n::Etape::POSER && e.evenements == ev + 1 && !e.calibre,
                 "montre qui bouge pendant le relevé 1 : refusé, retour à l'étape 1");
        VERIFIER(niv.calibrer_etape(s_t) && niv.etat().etape == n::Etape::RELEVE_1, "on peut recommencer l'étape");
        VERIFIER(niv.etat().refus == n::Refus::AUCUN, "refus effacé au relevé suivant");
    }
    // Refus : mesures invalides (secousses, norme loin de 1 g) pendant le relevé 2.
    {
        n::Niveau niv;
        donner(niv, d, a_plat(0, 0, 0).u);
        niv.calibrer_commencer(false);
        niv.calibrer_etape(s_t);
        donner(niv, d, a_plat(0, 0, 0).u, 200);
        VERIFIER(niv.etat().etape == n::Etape::TOURNER, "relevé 1 fait : étape 2");
        niv.calibrer_etape(s_t);
        for (int i = 0; i < 600; ++i) {
            s_t += 10;
            niv.mesure(s_t, 300, 200, (i % 2) ? 1500 : 600);
        }
        const n::Etat e = niv.etat();
        VERIFIER(e.refus == n::Refus::BOUGE && e.etape == n::Etape::TOURNER && !e.calibre,
                 "secousses pendant le relevé 2 : refusé, retour à l'étape 2");
    }
    // Un petit mouvement au début (l'appui), puis immobile : accepté (la fenêtre recommence).
    {
        n::Niveau niv;
        donner(niv, d, a_plat(0, 0, 0).u);
        niv.calibrer_commencer(false);
        niv.calibrer_etape(s_t);
        for (int i = 0; i < 80; ++i) {
            donner(niv, d, a_plat(3.0 * std::sin(i * 0.5), 0, 0).u, 1);   // 0,8 s de secousses
        }
        donner(niv, d, a_plat(0, 0, 0).u, 150);
        VERIFIER(niv.etat().etape == n::Etape::TOURNER && niv.etat().refus == n::Refus::AUCUN,
                 "secousse brève après l'appui puis immobile : relevé accepté");
    }
    // Pas de relevé avant 0,5 s ni avant 1 s de mesures immobiles.
    {
        n::Niveau niv;
        donner(niv, d, a_plat(0, 0, 0).u);
        niv.calibrer_commencer(false);
        niv.calibrer_etape(s_t);
        donner(niv, d, a_plat(0, 0, 0).u, 140);
        VERIFIER(niv.etat().etape == n::Etape::RELEVE_1, "1,4 s après l'appui : relevé encore en cours");
        VERIFIER(niv.etat().releve_ms > 800 && niv.etat().releve_ms < 1000, "durée du relevé en cours");
        donner(niv, d, a_plat(0, 0, 0).u, 12);
        VERIFIER(niv.etat().etape == n::Etape::TOURNER, "1,5 s après l'appui : relevé fait");
        VERIFIER(niv.calibrer_etape(s_t) && niv.etat().etape == n::Etape::RELEVE_2, "appui à l'étape 2 : relevé 2");
        VERIFIER(!niv.calibrer_etape(s_t), "appui pendant un relevé : sans effet");
    }
    // Refus : position changée entre les deux relevés (à plat puis sur un bord).
    {
        n::Niveau niv;
        const n::Etat e = calibrer(niv, d, a_plat(0, 0, 0).u, sur_bord(n::Bord::BAS, 0, 0, false).u);
        VERIFIER(e.refus == n::Refus::POSITION_CHANGEE && e.etape == n::Etape::TOURNER && !niv.calibrage(n::Position::PLAT).fait &&
                     !niv.calibrage(n::Position::BORD_BAS).fait,
                 "à plat puis sur un bord : refusé (position changée), retour à l'étape 2, rien de gardé");
        // Remise à plat, l'étape 2 recommencée : calibré.
        donner(niv, d, a_plat(0, 0, 180).u);
        niv.calibrer_etape(s_t);
        donner(niv, d, a_plat(0, 0, 180).u, 200);
        VERIFIER(niv.etat().calibre && niv.etat().etape == n::Etape::AUCUNE, "étape 2 refaite à plat : calibré");
    }
    {
        n::Niveau niv;
        const n::Etat e = calibrer(niv, d, sur_bord(n::Bord::BAS, 0, 0, false).u, sur_bord(n::Bord::GAUCHE, 0, 0, true).u);
        VERIFIER(e.refus == n::Refus::POSITION_CHANGEE && !niv.calibrage(n::Position::BORD_BAS).fait,
                 "bord bas puis bord gauche : refusé (position changée)");
    }
    // Refus : décalage de plus de 15° (montre pas posée comme annoncé).
    {
        n::Niveau niv;
        const n::Etat e = calibrer(niv, Defaut{}, a_plat(16, 0, 0).u, a_plat(16, 0, 0).u);
        VERIFIER(e.refus == n::Refus::TROP_DECALE && e.etape == n::Etape::POSER && !e.calibre,
                 "à plat, 16° sans demi-tour : refusé (plus de 15°), retour à l'étape 1");
        const n::Etat f = calibrer(niv, Defaut{}, a_plat(14, 0, 0).u, a_plat(14, 0, 0).u);
        VERIFIER(f.calibre && f.refus == n::Refus::AUCUN, "à plat, 14° : accepté");
    }
    {
        n::Niveau niv;
        const n::Etat e = calibrer(niv, Defaut{}, sur_bord(n::Bord::DROITE, 0, 17, false).u, sur_bord(n::Bord::DROITE, 0, 17, true).u);
        VERIFIER(e.refus == n::Refus::TROP_DECALE && !e.calibre, "bord droit pas d'équerre de 17° : refusé (plus de 15°)");
        // Une grande pente de la surface (12°), bien demi-tournée, n'est pas un décalage : acceptée.
        const n::Etat f = calibrer(niv, Defaut{}, sur_bord(n::Bord::DROITE, 12, 2, false).u, sur_bord(n::Bord::DROITE, 12, 2, true).u);
        VERIFIER(f.calibre, "surface penchée de 12° le long du bord, demi-tour fait : accepté");
        PROCHE(f.surface_x, 12.0f, TOL, "surface penchée de 12° : trouvée");
        PROCHE(niv.calibrage(n::Position::BORD_DROITE).a, 2.0f, TOL, "bord droit pas d'équerre de 2° : trouvé");
    }
    // Aucune mesure : refusé.
    {
        n::Niveau niv;
        niv.calibrer_commencer(false);
        VERIFIER(!niv.calibrer_etape(s_t) && niv.etat().refus == n::Refus::PAS_PRET && niv.etat().etape == n::Etape::POSER,
                 "appui sans mesure : refusé");
    }
    // Annulé (bouton retour) : rien de gardé.
    {
        n::Niveau niv;
        donner(niv, d, a_plat(0, 0, 0).u);
        niv.calibrer_commencer(false);
        niv.calibrer_etape(s_t);
        donner(niv, d, a_plat(0, 0, 0).u, 200);
        niv.calibrer_annuler();
        donner(niv, d, a_plat(0, 0, 180).u, 300);
        VERIFIER(niv.etat().etape == n::Etape::AUCUNE && !niv.etat().calibre, "annulé entre les deux relevés : rien de gardé");
    }
}

/* --- Pas calibré, zéro relatif, proposition automatique --- */

static void essais_etat()
{
    Defaut d{-0.8, -3.2, 0.0};
    {
        n::Niveau niv;
        donner(niv, Defaut{}, a_plat(0, 0, 0).u);
        VERIFIER(!niv.etat().calibre && !niv.calibrage(n::Position::PLAT).fait, "au départ : pas calibré");
        VERIFIER(niv.definir_calibrage(n::Position::PLAT, true, 0.0f, 0.0f), "décalage de 0,00° : accepté");
        VERIFIER(niv.etat().calibre && niv.calibrage(n::Position::PLAT).fait, "décalage de 0,00° : calibré (pas « pas calibré »)");
        VERIFIER(!niv.definir_calibrage(n::Position::BORD_BAS, false, 0.0f), "pas calibré : refusé");
        VERIFIER(!niv.calibrage(n::Position::BORD_BAS).fait, "bord bas : pas calibré");
        VERIFIER(!niv.definir_calibrage(n::Position::BORD_HAUT, true, 15.5f), "décalage relu de 15,5° : pas calibré");
        VERIFIER(!niv.definir_calibrage(n::Position::BORD_HAUT, true, std::nanf("")), "décalage relu illisible : pas calibré");
        VERIFIER(niv.definir_calibrage(n::Position::BORD_HAUT, true, -14.0f), "décalage relu de -14° : calibré");
        VERIFIER(!niv.definir_calibrage(n::Position::PLAT, true, 11.0f, 11.0f), "à plat, 11° et 11° (15,5° en tout) : pas calibré");
        VERIFIER(!niv.calibrage(n::Position::PLAT).fait, "relu invalide : la position n'est plus calibrée");
        niv.definir_calibrage(n::Position::PLAT, true, 1.0f, 2.0f);
        niv.oublier_calibrages();
        bool aucun = true;
        for (int i = 0; i < n::NB_POSITIONS; ++i) aucun = aucun && !niv.calibrage(static_cast<n::Position>(i)).fait;
        VERIFIER(aucun && !niv.etat().calibre, "tout oublié : aucune position calibrée");
    }
    // Zéro relatif : par-dessus le calibrage, ne le change pas, s'annule.
    {
        n::Niveau niv;
        calibrer(niv, d, a_plat(0, 0, 0).u, a_plat(0, 0, 180).u);
        const n::Calibrage c = niv.calibrage(n::Position::PLAT);
        VERIFIER(niv.basculer_relatif() == n::Relatif::PRIS, "zéro relatif pris");
        donner(niv, d, a_plat(2.0, 1.0, 0).u);
        const Pose p = a_plat(2.0, 1.0, 0);
        n::Etat e = niv.etat();
        VERIFIER(e.relatif && e.relatif_ici, "zéro relatif actif ici");
        PROCHE(e.relatif_x, 0.0f, TOL, "zéro relatif pris de niveau : référence 0 (calibrée)");
        // Pris de niveau : la mesure relative vaut la mesure absolue.
        PROCHE(e.pente_x, static_cast<float>(p.x), TOL, "zéro relatif pris de niveau : même mesure");
        VERIFIER(niv.basculer_relatif() == n::Relatif::ANNULE, "nouvel appui : mesure absolue");
        VERIFIER(niv.basculer_relatif() == n::Relatif::PRIS, "zéro relatif pris sur la surface penchée");
        e = niv.etat();
        PROCHE(e.pente_x, 0.0f, 0.01f, "zéro relatif : 0 sur la surface de référence (x)");
        PROCHE(e.pente_y, 0.0f, 0.01f, "zéro relatif : 0 sur la surface de référence (y)");
        PROCHE(e.relatif_x, static_cast<float>(p.x), TOL, "zéro relatif : référence = mesure calibrée");
        const Pose q = a_plat(3.0, 1.0, 0);
        donner(niv, d, q.u);
        PROCHE(niv.etat().pente_x, static_cast<float>(q.x - p.x), TOL, "zéro relatif : écart à la référence");
        const n::Calibrage c2 = niv.calibrage(n::Position::PLAT);
        VERIFIER(c2.fait && c2.a == c.a && c2.b == c.b, "zéro relatif : calibrage inchangé");
        // Sur un bord : pas appliqué (autre position), il revient à plat.
        niv.definir_calibrage(n::Position::BORD_BAS, true, 0.0f);
        donner(niv, d, sur_bord(n::Bord::BAS, 1.0, 0, false).u);
        VERIFIER(niv.etat().relatif && !niv.etat().relatif_ici, "zéro relatif : pas appliqué sur un bord");
        donner(niv, d, q.u);
        VERIFIER(niv.etat().relatif_ici, "zéro relatif : appliqué de nouveau à plat");
        VERIFIER(niv.basculer_relatif() == n::Relatif::ANNULE, "zéro relatif annulé");
        PROCHE(niv.etat().pente_x, static_cast<float>(q.x), TOL, "zéro relatif annulé : mesure absolue");
        // Un calibrage efface le zéro relatif ; la remise à zéro (fermeture) aussi.
        niv.basculer_relatif();
        niv.calibrer_commencer(false);
        VERIFIER(!niv.etat().relatif, "calibrage commencé : zéro relatif effacé");
        niv.calibrer_annuler();
        niv.basculer_relatif();
        niv.remettre_a_zero();
        VERIFIER(!niv.etat().relatif && niv.calibrage(n::Position::PLAT).fait, "fermeture : zéro relatif oublié, calibrage gardé");
        n::Niveau vide;
        VERIFIER(vide.basculer_relatif() == n::Relatif::PAS_PRET, "zéro relatif sans mesure : refusé");
    }
    // Proposition automatique : position pas calibrée → étape 1 ; retour sur une position calibrée
    // avant le relevé → retirée ; demandée (appui long) → gardée.
    {
        n::Niveau niv;
        donner(niv, d, a_plat(0, 0, 0).u);
        niv.calibrage_auto();
        VERIFIER(niv.etat().etape == n::Etape::POSER && niv.etat().etape_auto && niv.etat().etape_position == n::Position::PLAT,
                 "premier lancement à plat : calibrage proposé");
        niv.calibrer_etape(s_t);
        donner(niv, d, a_plat(0, 0, 0).u, 200);
        donner(niv, d, a_plat(0, 0, 180).u, 100);
        niv.calibrer_etape(s_t);
        donner(niv, d, a_plat(0, 0, 180).u, 200);
        niv.calibrage_auto();
        VERIFIER(niv.etat().etape == n::Etape::AUCUNE && niv.etat().calibre, "calibré à plat : niveau normal");
        donner(niv, d, sur_bord(n::Bord::DROITE, 0, 0, false).u);
        niv.calibrage_auto();
        VERIFIER(niv.etat().etape == n::Etape::POSER && niv.etat().etape_position == n::Position::BORD_DROITE,
                 "sur le bord droit jamais calibré : calibrage de ce bord proposé");
        donner(niv, d, a_plat(0, 0, 0).u);
        niv.calibrage_auto();
        VERIFIER(niv.etat().etape == n::Etape::AUCUNE, "revenue à plat (calibré) : proposition retirée");
        niv.calibrer_commencer(false);
        niv.calibrage_auto();
        VERIFIER(niv.etat().etape == n::Etape::POSER && !niv.etat().etape_auto, "appui long : calibrage gardé même à plat calibré");
        // Pendant le demi-tour, la montre passe par d'autres positions : rien ne change.
        niv.calibrer_etape(s_t);
        donner(niv, d, a_plat(0, 0, 0).u, 200);
        donner(niv, d, sur_bord(n::Bord::DROITE, 0, 0, false).u, 50);
        niv.calibrage_auto();
        VERIFIER(niv.etat().etape == n::Etape::TOURNER && niv.etat().etape_position == n::Position::PLAT,
                 "étape 2, montre soulevée : toujours l'étape 2 à plat");
        niv.calibrer_annuler();
        // Montre qui bouge : rien n'est proposé.
        n::Niveau b;
        donner(b, d, a_plat(0, 0, 0).u, 1);
        for (int i = 0; i < 20; ++i) {
            s_t += 10;
            b.mesure(s_t, 0, 0, 2000);
        }
        b.calibrage_auto();
        VERIFIER(b.etat().etape == n::Etape::AUCUNE, "montre qui bouge : rien n'est proposé");
    }
    // correction à plat : sans décalage, rien ne change ; la norme est gardée.
    {
        const float g[3] = {100.0f, -50.0f, 1040.0f};
        float s[3];
        n::corriger_plat(g, 0.0f, 0.0f, s);
        VERIFIER(s[0] == g[0] && s[1] == g[1] && s[2] == g[2], "corriger_plat sans décalage : inchangé");
        n::corriger_plat(g, 3.0f, -2.0f, s);
        PROCHE(std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]), std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]), 0.01f,
               "corriger_plat : norme gardée");
    }
}

int main()
{
    essais_plat();
    essais_tranche();
    essais_sans_demi_tour_et_refus();
    essais_etat();
    std::printf("  plus grand écart après calibrage : %.3f° à plat (5 cas × 5 orientations), %.3f° sur les bords (3 défauts × 4 bords × 6 poses)\n",
                s_pire_plat, s_pire_bord);
    std::printf("Calibrage du niveau : %d essais, %d échec(s)\n", s_essais, s_echecs);
    return s_echecs == 0 ? 0 : 1;
}
