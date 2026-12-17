/*
 * Essais sur le Mac (sans la montre) du calcul du niveau à bulle.
 * Essais du zéro adaptés (le zéro gardé est devenu le calibrage par position, voir
 * essais_zero) ; le calibrage lui-même : tests/test_niveau_calibrage.cpp.
 *   sh tests/test_niveau.sh
 * Les mesures sont construites par la géométrie (rotation de la montre dans l'espace, pesanteur
 * vue dans le repère de l'écran), pas avec les formules du programme.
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

struct V3 {
    double x, y, z;
};

// Rotation de v autour de l'axe unitaire k, d'un angle a (degrés), formule de Rodrigues.
static V3 tourner(V3 v, V3 k, double a)
{
    const double c = std::cos(a * RAD), s = std::sin(a * RAD);
    const double kv = k.x * v.x + k.y * v.y + k.z * v.z;
    const V3 kxv = {k.y * v.z - k.z * v.y, k.z * v.x - k.x * v.z, k.x * v.y - k.y * v.x};
    return {v.x * c + kxv.x * s + k.x * kv * (1 - c), v.y * c + kxv.y * s + k.y * kv * (1 - c),
            v.z * c + kxv.z * s + k.z * kv * (1 - c)};
}

// Montre à plat tournée de a degrés autour de l'axe horizontal k (repère du monde, z vers le haut).
// Rend la pesanteur mesurée dans le repère de l'écran (mg) et l'angle de chaque bord avec l'horizontale.
struct Pose {
    V3 g;           // ce que mesure l'accéléromètre (+1 g vers le haut), repère de l'écran
    double bord_x;  // élévation de l'axe 3 h (degrés)
    double bord_y;  // élévation de l'axe 12 h
    double ecran;   // angle de l'écran avec l'horizontale
};

static Pose poser(V3 k, double a)
{
    const V3 ex = tourner({1, 0, 0}, k, a), ey = tourner({0, 1, 0}, k, a), ez = tourner({0, 0, 1}, k, a);
    Pose p;
    // Le haut du monde (0, 0, 1) vu dans le repère de la montre : ses composantes sur ex, ey, ez.
    p.g = {ex.z * G, ey.z * G, ez.z * G};
    p.bord_x = std::asin(ex.z) / RAD;
    p.bord_y = std::asin(ey.z) / RAD;
    p.ecran = std::acos(std::fabs(ez.z)) / RAD;
    return p;
}

// Plusieurs mesures identiques (100 par seconde) : le lissage a convergé.
static uint32_t s_t = 0;
static void donner(n::Niveau &niv, V3 g, int fois = 200)
{
    for (int i = 0; i < fois; ++i) {
        s_t += 10;
        niv.mesure(s_t, static_cast<int32_t>(std::lround(g.x)), static_cast<int32_t>(std::lround(g.y)),
                   static_cast<int32_t>(std::lround(g.z)));
    }
}

// Bruit reproductible, entier, dans [-a, a].
static uint32_t s_hasard = 12345;
static int bruit(int a)
{
    s_hasard = s_hasard * 1664525u + 1013904223u;
    return static_cast<int>((s_hasard >> 8) % static_cast<uint32_t>(2 * a + 1)) - a;
}

/* --- À plat : angles et signes --- */

static void essais_plat()
{
    const V3 axe_x = {0, 1, 0};                         // relève le côté droit si a < 0 (voir plus bas)
    {
        n::Niveau niv;
        donner(niv, {0, 0, G});
        const n::Etat e = niv.etat();
        VERIFIER(e.pret && e.mode == n::Mode::PLAT, "à plat : mode PLAT");
        PROCHE(e.pente_x, 0.0f, 0.01f, "à plat : pente gauche-droite nulle");
        PROCHE(e.pente_y, 0.0f, 0.01f, "à plat : pente haut-bas nulle");
        PROCHE(e.inclinaison, 0.0f, 0.01f, "à plat : inclinaison nulle");
        VERIFIER(e.de_niveau, "à plat : de niveau");
    }
    // Côté droit relevé : rotation autour de -y (vers l'avant) ; haut relevé : autour de +x ;
    // diagonale : autour de (1, -1, 0)/√2 (droite et haut relevés).
    const double r2 = std::sqrt(0.5);
    struct Cas {
        const char *nom;
        V3 k;
    };
    const Cas cas[] = {{"axe gauche-droite", {0, -1, 0}}, {"axe haut-bas", {1, 0, 0}},
                       {"diagonale droite-haut", {r2, -r2, 0}}, {"diagonale gauche-haut", {r2, r2, 0}}};
    (void)axe_x;
    char texte[160];
    for (const Cas &c : cas) {
        for (double a : {1.0, -1.0, 5.0, -5.0, 30.0, -30.0}) {
            const Pose p = poser(c.k, a);
            n::Niveau niv;
            donner(niv, p.g);
            const n::Etat e = niv.etat();
            std::snprintf(texte, sizeof(texte), "%s, %+.0f° : pente gauche-droite", c.nom, a);
            PROCHE(e.pente_x, static_cast<float>(p.bord_x), 0.05f, texte);
            std::snprintf(texte, sizeof(texte), "%s, %+.0f° : pente haut-bas", c.nom, a);
            PROCHE(e.pente_y, static_cast<float>(p.bord_y), 0.05f, texte);
            std::snprintf(texte, sizeof(texte), "%s, %+.0f° : inclinaison", c.nom, a);
            PROCHE(e.inclinaison, static_cast<float>(std::fabs(a)), 0.05f, texte);
            std::snprintf(texte, sizeof(texte), "%s, %+.0f° : reste à plat", c.nom, a);
            VERIFIER(e.mode == n::Mode::PLAT, texte);
        }
    }
    // Signes : côté droit plus haut → pente_x > 0 → bulle vers la droite ; haut plus haut → pente_y > 0
    // → bulle vers 12 h.
    {
        const Pose p = poser({0, -1, 0}, 3.0);
        VERIFIER(p.g.x > 0 && p.bord_x > 0, "contrôle de la géométrie : côté droit relevé, x > 0");
        n::Niveau niv;
        donner(niv, p.g);
        const n::Etat e = niv.etat();
        VERIFIER(e.pente_x > 2.9f && std::fabs(e.pente_y) < 0.05f, "côté droit relevé : pente gauche-droite positive");
        float dx = 0, dy = 0;
        n::bulle_plat(e.pente_x, e.pente_y, 120.0f, dx, dy);
        VERIFIER(dx > 10.0f && std::fabs(dy) < 1.0f, "côté droit relevé : bulle vers la droite (le côté haut)");
    }
    {
        const Pose p = poser({1, 0, 0}, 3.0);
        VERIFIER(p.g.y > 0 && p.bord_y > 0, "contrôle de la géométrie : haut relevé, y > 0");
        n::Niveau niv;
        donner(niv, p.g);
        const n::Etat e = niv.etat();
        VERIFIER(e.pente_y > 2.9f && std::fabs(e.pente_x) < 0.05f, "haut relevé : pente haut-bas positive");
        float dx = 0, dy = 0;
        n::bulle_plat(e.pente_x, e.pente_y, 120.0f, dx, dy);
        VERIFIER(dy > 10.0f && std::fabs(dx) < 1.0f, "haut relevé : bulle vers 12 h");
    }
    // Échelle du capteur sans effet (même pose, norme 950 mg).
    {
        const Pose p = poser({r2, -r2, 0}, 5.0);
        n::Niveau niv;
        donner(niv, {p.g.x * 950 / G, p.g.y * 950 / G, p.g.z * 950 / G});
        PROCHE(niv.etat().pente_x, static_cast<float>(p.bord_x), 0.05f, "norme de 950 mg : même pente");
    }
}

/* --- Sur la tranche --- */

// Pesanteur pour la montre debout sur le bord b, ce bord penché de a degrés (son extrémité « droite »
// relevée si a > 0), écran penché en arrière de recul degrés.
static V3 tranche(n::Bord b, double a, double recul = 0.0)
{
    // Bord bas : la droite est 3 h, le haut de l'écran vers le haut.
    const double c = std::cos(recul * RAD);
    V3 g = {std::sin(a * RAD), std::cos(a * RAD) * c, std::cos(a * RAD) * std::sin(recul * RAD)};
    // Les autres bords : la montre tournée d'un quart de tour dans le plan de l'écran.
    for (int i = 0; i < static_cast<int>(b); ++i) {
        g = {-g.y, g.x, g.z};   // un quart de tour : ce qui était vers 12 h va vers 9 h
    }
    return {g.x * G, g.y * G, g.z * G};
}

static void essais_tranche()
{
    char texte[160];
    const char *const NOMS[] = {"bas", "droite", "haut", "gauche"};
    for (int ib = 0; ib < 4; ++ib) {
        const n::Bord b = static_cast<n::Bord>(ib);
        for (double a : {0.0, 2.0, -2.0, 10.0}) {
            n::Niveau niv;
            donner(niv, tranche(b, a));
            const n::Etat e = niv.etat();
            std::snprintf(texte, sizeof(texte), "tranche, bord %s, %+.0f° : mode et bord", NOMS[ib], a);
            VERIFIER(e.mode == n::Mode::TRANCHE && e.bord == b, texte);
            std::snprintf(texte, sizeof(texte), "tranche, bord %s, %+.0f° : angle", NOMS[ib], a);
            PROCHE(e.tranche, static_cast<float>(a), 0.05f, texte);
        }
    }
    // Contrôle de la géométrie : bord droit (3 h en bas), 12 h relevé de 5° → l'angle est positif et la
    // bulle va vers 12 h.
    {
        const V3 g = tranche(n::Bord::DROITE, 5.0);
        VERIFIER(g.x < -900 && g.y > 0, "contrôle : 3 h en bas, 12 h relevé");
        int dx = 0, dy = 0;
        n::direction_bord(n::Bord::DROITE, dx, dy);
        VERIFIER(dx == 0 && dy == 1, "bord droit : la bulle avance vers 12 h");
    }
    // Écran penché en arrière de 20° : l'angle du bord est le même.
    {
        n::Niveau niv;
        donner(niv, tranche(n::Bord::BAS, 3.0, 20.0));
        PROCHE(niv.etat().tranche, 3.0f, 0.05f, "tranche, écran penché de 20° en arrière : angle du bord");
    }
    // ±45° : atteints en tournant peu à peu depuis 0 (le bord ne change pas avant 50°).
    for (double sens : {1.0, -1.0}) {
        n::Niveau niv;
        int changements = 0;
        n::Bord avant = n::Bord::BAS;
        donner(niv, tranche(n::Bord::BAS, 0));
        for (int a = 0; a <= 45; ++a) {
            donner(niv, tranche(n::Bord::BAS, sens * a), 10);
            if (niv.etat().bord != avant) {
                ++changements;
                avant = niv.etat().bord;
            }
        }
        donner(niv, tranche(n::Bord::BAS, sens * 45));
        // Bruit autour de 45° : le bord ne bascule pas.
        for (int i = 0; i < 1000; ++i) {
            const V3 g = tranche(n::Bord::BAS, sens * 45 + bruit(3));
            s_t += 10;
            niv.mesure(s_t, static_cast<int32_t>(g.x), static_cast<int32_t>(g.y), static_cast<int32_t>(g.z));
            if (niv.etat().bord != avant) {
                ++changements;
                avant = niv.etat().bord;
            }
        }
        donner(niv, tranche(n::Bord::BAS, sens * 45));
        std::snprintf(texte, sizeof(texte), "tranche %+.0f° : angle", sens * 45);
        PROCHE(niv.etat().tranche, static_cast<float>(sens * 45), 0.05f, texte);
        std::snprintf(texte, sizeof(texte), "tranche %+.0f° : toujours sur le bord bas, sans bascule", sens * 45);
        VERIFIER(niv.etat().bord == n::Bord::BAS && changements == 0, texte);
        // Au-delà de 50° : l'autre bord.
        for (int a = 46; a <= 60; ++a) {
            donner(niv, tranche(n::Bord::BAS, sens * a), 10);
        }
        donner(niv, tranche(n::Bord::BAS, sens * 60));
        const n::Bord attendu = sens > 0 ? n::Bord::GAUCHE : n::Bord::DROITE;
        std::snprintf(texte, sizeof(texte), "tranche %+.0f° : bord suivant", sens * 60);
        VERIFIER(niv.etat().bord == attendu, texte);
        std::snprintf(texte, sizeof(texte), "tranche %+.0f° : angle sur le bord suivant", sens * 60);
        PROCHE(niv.etat().tranche, static_cast<float>(-sens * 30), 0.05f, texte);
    }
}

/* --- Bascule à plat / sur la tranche --- */

static void essais_mode()
{
    const V3 k = {1, 0, 0};   // haut de l'écran relevé
    n::Niveau niv;
    int changements = 0;
    n::Mode avant = n::Mode::PLAT;
    const auto suivre = [&]() {
        if (niv.etat().mode != avant) {
            ++changements;
            avant = niv.etat().mode;
        }
    };
    donner(niv, poser(k, 0).g);
    // Aller de 0 à 90° puis revenir, degré par degré, avec du bruit.
    for (int a = 0; a <= 90; ++a) {
        for (int i = 0; i < 20; ++i) {
            const V3 g = poser(k, a).g;
            s_t += 10;
            niv.mesure(s_t, static_cast<int32_t>(g.x) + bruit(5), static_cast<int32_t>(g.y) + bruit(5),
                       static_cast<int32_t>(g.z) + bruit(5));
            suivre();
        }
    }
    VERIFIER(niv.etat().mode == n::Mode::TRANCHE && niv.etat().bord == n::Bord::BAS, "écran vertical : sur la tranche, bord bas");
    for (int a = 90; a >= 0; --a) {
        for (int i = 0; i < 20; ++i) {
            const V3 g = poser(k, a).g;
            s_t += 10;
            niv.mesure(s_t, static_cast<int32_t>(g.x) + bruit(5), static_cast<int32_t>(g.y) + bruit(5),
                       static_cast<int32_t>(g.z) + bruit(5));
            suivre();
        }
    }
    VERIFIER(niv.etat().mode == n::Mode::PLAT, "revenue à plat");
    VERIFIER(changements == 2, "aller-retour 0-90° : deux bascules seulement");
    // Oscillation autour de 45° (entre les deux seuils) puis autour de 50° : une bascule au plus.
    changements = 0;
    for (int i = 0; i < 3000; ++i) {
        const double a = (i < 1500 ? 45.0 : 50.0) + 4.0 * std::sin(i * 0.05);
        const V3 g = poser(k, a).g;
        s_t += 10;
        niv.mesure(s_t, static_cast<int32_t>(g.x) + bruit(5), static_cast<int32_t>(g.y) + bruit(5),
                   static_cast<int32_t>(g.z) + bruit(5));
        suivre();
    }
    VERIFIER(changements <= 1, "oscillation autour de 45° puis 50° : une bascule au plus");
    // Premier choix : 30° à plat, 60° sur la tranche.
    {
        n::Niveau a, b;
        donner(a, poser(k, 30).g, 1);
        donner(b, poser(k, 60).g, 1);
        VERIFIER(a.etat().mode == n::Mode::PLAT && b.etat().mode == n::Mode::TRANCHE, "premier choix du mode");
    }
}

/* --- Zéro --- */

// Le zéro d'une version d'essai plus ancienne (appui court, gardé en NVS ; appui long, zéro d'usine) n'existe
// plus. Il est remplacé par le calibrage de chaque position (méthode du demi-tour, tests/test_niveau_calibrage.cpp)
// et par le zéro relatif (appui court, pas gardé). Ces essais reprennent ceux du zéro avec un
// calibrage SANS demi-tour (deux relevés au même endroit : c'est un zéro simple) et avec le zéro
// relatif ; les refus « plus de 10° » deviennent « plus de 15° » (calibrage_max_deg).
static void calibrer_sur_place(n::Niveau &niv, V3 g)
{
    donner(niv, g, 100);
    niv.calibrer_commencer(false);
    niv.calibrer_etape(s_t);
    donner(niv, g, 200);
    niv.calibrer_etape(s_t);
    donner(niv, g, 200);
}

static void essais_zero()
{
    // Décalage du capteur : x = -40, y = -40 mg (comme mesuré à plat sur la montre).
    const auto decale = [](V3 g) { return V3{g.x - 40, g.y - 40, g.z}; };
    n::Niveau niv;
    VERIFIER(niv.basculer_relatif() == n::Relatif::PAS_PRET, "zéro relatif sans mesure : refusé");
    donner(niv, decale(poser({0, 0, 1}, 0).g));
    VERIFIER(niv.etat().pente_x < -2.0f && niv.etat().pente_y < -2.0f, "décalage visible avant le calibrage");
    VERIFIER(!niv.etat().de_niveau, "décalage : pas de niveau avant le calibrage");
    VERIFIER(!niv.etat().calibre, "pas calibré au départ");
    calibrer_sur_place(niv, decale(poser({0, 0, 1}, 0).g));
    VERIFIER(niv.etat().calibre, "calibré (sans demi-tour : zéro simple)");
    PROCHE(niv.etat().pente_x, 0.0f, 0.01f, "après le calibrage : pente gauche-droite nulle");
    PROCHE(niv.etat().pente_y, 0.0f, 0.01f, "après le calibrage : pente haut-bas nulle");
    VERIFIER(niv.etat().de_niveau, "après le calibrage : de niveau");
    // Penchée de 1° (côté droit relevé) : le calibrage compense le décalage.
    donner(niv, decale(poser({0, -1, 0}, 1.0).g));
    PROCHE(niv.etat().pente_x, 1.0f, 0.05f, "après le calibrage, 1° à droite");
    PROCHE(niv.etat().pente_y, 0.0f, 0.05f, "après le calibrage, 1° à droite : haut-bas");
    donner(niv, decale(poser({1, 0, 0}, -5.0).g));
    PROCHE(niv.etat().pente_y, -5.0f, 0.05f, "après le calibrage, 5° vers le bas");
    // Calibrage trop penché : refusé, calibrage inchangé.
    const float zx = niv.etat().decal_x;
    calibrer_sur_place(niv, poser({0, -1, 0}, 16.0).g);
    VERIFIER(niv.etat().refus == n::Refus::TROP_DECALE, "calibrage à 16° : refusé");
    PROCHE(niv.etat().decal_x, zx, 0.0001f, "calibrage refusé : calibrage gardé");
    niv.calibrer_annuler();
    calibrer_sur_place(niv, poser({0, -1, 0}, 8.0).g);
    VERIFIER(niv.etat().refus == n::Refus::AUCUN && niv.etat().calibre, "calibrage à 8° : accepté");
    PROCHE(niv.etat().decal_x, 8.0f, 0.05f, "calibrage à 8° : valeur");
    niv.oublier_calibrages();
    PROCHE(niv.etat().pente_x, 8.0f, 0.05f, "calibrages oubliés : angle brut");
    // Calibrage sur la tranche : gardé à part de celui à plat.
    calibrer_sur_place(niv, decale(poser({0, 0, 1}, 0).g));
    const float zx_plat = niv.etat().decal_x;
    donner(niv, tranche(n::Bord::BAS, 1.5));
    VERIFIER(niv.etat().mode == n::Mode::TRANCHE, "sur la tranche");
    VERIFIER(!niv.etat().calibre, "sur la tranche : pas encore calibrée");
    calibrer_sur_place(niv, tranche(n::Bord::BAS, 1.5));
    VERIFIER(niv.etat().calibre, "calibrage sur la tranche");
    PROCHE(niv.etat().tranche, 0.0f, 0.01f, "calibrage sur la tranche : angle nul");
    PROCHE(niv.calibrage(n::Position::PLAT).a, zx_plat, 0.0001f, "calibrage sur la tranche : calibrage à plat inchangé");
    calibrer_sur_place(niv, tranche(n::Bord::BAS, 16.0));
    VERIFIER(niv.etat().refus == n::Refus::TROP_DECALE, "calibrage sur la tranche à 16° : refusé");
    niv.calibrer_annuler();
    // Zéro relatif (appui court) : par-dessus le calibrage, pas gardé.
    donner(niv, tranche(n::Bord::BAS, 3.0));
    VERIFIER(niv.basculer_relatif() == n::Relatif::PRIS, "zéro relatif pris sur la tranche");
    PROCHE(niv.etat().tranche, 0.0f, 0.01f, "zéro relatif : angle nul");
    VERIFIER(niv.basculer_relatif() == n::Relatif::ANNULE, "zéro relatif annulé");
    PROCHE(niv.etat().tranche, 1.5f, 0.05f, "zéro relatif annulé : angle calibré");
    // Calibrages relus (NVS) : refusés au-delà de 15°.
    VERIFIER(!niv.definir_calibrage(n::Position::PLAT, true, 50.0f, -0.3f), "calibrage relu de 50° : refusé");
    VERIFIER(niv.definir_calibrage(n::Position::PLAT, true, 0.5f, -0.3f), "calibrage relu gardé");
    PROCHE(niv.calibrage(n::Position::PLAT).b, -0.3f, 0.0001f, "calibrage relu : valeur");
    VERIFIER(!niv.definir_calibrage(n::Position::BORD_BAS, true, std::nanf("")), "calibrage relu illisible : pas calibré");
}

/* --- Lissage --- */

static void essais_lissage()
{
    const V3 k = {0, -1, 0};
    // Petit pas (1,5°, sous le seuil du recalage) : moins d'une seconde, sans dépassement.
    {
        n::Niveau niv;
        donner(niv, poser(k, 0).g);
        const V3 g = poser(k, 1.5).g;
        float precedent = niv.etat().pente_x, max = -100.0f;
        bool monotone = true;
        float a_1s = 0.0f;
        for (int i = 1; i <= 300; ++i) {
            s_t += 10;
            niv.mesure(s_t, static_cast<int32_t>(std::lround(g.x)), static_cast<int32_t>(std::lround(g.y)),
                       static_cast<int32_t>(std::lround(g.z)));
            const float p = niv.etat().pente_x;
            if (p < precedent - 1e-5f) monotone = false;
            if (p > max) max = p;
            precedent = p;
            if (i == 100) a_1s = p;
        }
        PROCHE(a_1s, 1.5f, 0.1f, "pas de 1,5° : à 0,1° près en 1 s");
        VERIFIER(monotone, "pas de 1,5° : la valeur ne revient jamais en arrière");
        VERIFIER(max <= 1.5f + 0.03f, "pas de 1,5° : pas de dépassement");
        VERIFIER(niv.etat().recalages == 0, "pas de 1,5° : pas de recalage");
    }
    // Grand pas (20°) : recalé en quelques mesures.
    {
        n::Niveau niv;
        donner(niv, poser(k, 0).g);
        donner(niv, poser(k, 20).g, 5);
        PROCHE(niv.etat().pente_x, 20.0f, 0.05f, "pas de 20° : recalé en 50 ms");
        VERIFIER(niv.etat().recalages == 1, "pas de 20° : un recalage");
    }
    // Une seule mesure aberrante (10° plus loin) : ignorée.
    {
        n::Niveau niv;
        donner(niv, poser(k, 2).g);
        const float avant = niv.etat().pente_x;
        donner(niv, poser(k, 12).g, 1);
        donner(niv, poser(k, 2).g, 1);
        PROCHE(niv.etat().pente_x, avant, 0.001f, "mesure isolée à 10° : ignorée");
        VERIFIER(niv.etat().recalages == 0, "mesure isolée : pas de recalage");
    }
    // Bruit de ±3 mg sur chaque axe : moins de 0,1° une fois le lissage établi.
    for (double a : {0.0, 3.0, 25.0}) {
        n::Niveau niv;
        const V3 g = poser({std::sqrt(0.5), -std::sqrt(0.5), 0}, a).g;
        const Pose p = poser({std::sqrt(0.5), -std::sqrt(0.5), 0}, a);
        float pire = 0.0f, pire_brut = 0.0f;
        for (int i = 0; i < 1000; ++i) {
            s_t += 10;
            const int bx = bruit(3), by = bruit(3), bz = bruit(3);
            niv.mesure(s_t, static_cast<int32_t>(std::lround(g.x)) + bx, static_cast<int32_t>(std::lround(g.y)) + by,
                       static_cast<int32_t>(std::lround(g.z)) + bz);
            const float brut = n::pente_plat_x(static_cast<float>(g.x + bx), static_cast<float>(g.y + by),
                                               static_cast<float>(g.z + bz));
            if (i >= 100) {
                const n::Etat e = niv.etat();
                pire = std::fmax(pire, std::fabs(e.pente_x - static_cast<float>(p.bord_x)));
                pire = std::fmax(pire, std::fabs(e.pente_y - static_cast<float>(p.bord_y)));
                pire_brut = std::fmax(pire_brut, std::fabs(brut - static_cast<float>(p.bord_x)));
            }
        }
        char texte[120];
        std::snprintf(texte, sizeof(texte), "bruit ±3 mg à %.0f° : écart lissé %.3f° (brut %.3f°) sous 0,1°", a, pire, pire_brut);
        VERIFIER(pire < 0.1f, texte);
        std::printf("  %s\n", texte);
        VERIFIER(niv.etat().recalages == 0, "bruit ±3 mg : aucun recalage");
    }
}

/* --- De niveau --- */

static void essais_de_niveau()
{
    const V3 k = {0, -1, 0};
    {
        n::Niveau niv;
        donner(niv, poser(k, 0.3).g);
        VERIFIER(niv.etat().de_niveau, "0,3° : de niveau");
        donner(niv, poser(k, 0.7).g);
        VERIFIER(!niv.etat().de_niveau, "0,7° : pas de niveau");
        donner(niv, poser({std::sqrt(0.5), -std::sqrt(0.5), 0}, 0.45).g);
        VERIFIER(niv.etat().de_niveau, "0,45° en diagonale (0,32° par axe) : de niveau");
        donner(niv, poser({1, 0, 0}, 0.7).g);
        VERIFIER(!niv.etat().de_niveau, "0,7° sur l'axe haut-bas : pas de niveau");
    }
    // Angle qui hésite autour de 0,5° ou de 0,4° (oscillation de ±0,04° et bruit) : un changement au plus.
    for (double centre : {0.5, 0.4})
    for (double depart : {0.0, 1.0}) {
        n::Niveau niv;
        donner(niv, poser(k, depart).g);
        bool avant = niv.etat().de_niveau;
        int changements = 0;
        for (int i = 0; i < 2000; ++i) {
            const double a = centre + 0.04 * std::sin(i * 0.02);
            const V3 g = poser(k, a).g;
            s_t += 10;
            niv.mesure(s_t, static_cast<int32_t>(std::lround(g.x)) + bruit(3), static_cast<int32_t>(std::lround(g.y)) + bruit(3),
                       static_cast<int32_t>(std::lround(g.z)) + bruit(3));
            if (niv.etat().de_niveau != avant) {
                ++changements;
                avant = niv.etat().de_niveau;
            }
        }
        char texte[120];
        std::snprintf(texte, sizeof(texte), "autour de %.1f° (depuis %.0f°) : %d changement(s), 1 au plus", centre, depart,
                      changements);
        VERIFIER(changements <= 1, texte);
    }
    // Jamais « de niveau » au-delà de 0,5°.
    {
        n::Niveau niv;
        bool faux = false;
        for (int i = 0; i < 3000; ++i) {
            const double a = 0.8 * std::sin(i * 0.004);
            const V3 g = poser(k, a).g;
            s_t += 10;
            niv.mesure(s_t, static_cast<int32_t>(std::lround(g.x)), static_cast<int32_t>(std::lround(g.y)),
                       static_cast<int32_t>(std::lround(g.z)));
            const n::Etat e = niv.etat();
            if (e.de_niveau && std::fabs(e.pente_x) > 0.5f) faux = true;
        }
        VERIFIER(!faux, "« de niveau » jamais affiché au-delà de 0,5°");
    }
    // Sur la tranche aussi.
    {
        n::Niveau niv;
        donner(niv, tranche(n::Bord::BAS, -0.3));
        VERIFIER(niv.etat().de_niveau, "tranche -0,3° : de niveau");
        donner(niv, tranche(n::Bord::BAS, 0.8));
        VERIFIER(!niv.etat().de_niveau, "tranche 0,8° : pas de niveau");
    }
}

/* --- Mesures invalides --- */

static void essais_invalides()
{
    n::Niveau niv;
    donner(niv, poser({0, -1, 0}, 2).g);
    const n::Etat avant = niv.etat();
    const V3 g = poser({0, -1, 0}, 30).g;
    s_t += 10;
    VERIFIER(!niv.mesure(s_t, static_cast<int32_t>(g.x * 1.5), static_cast<int32_t>(g.y * 1.5),
                         static_cast<int32_t>(g.z * 1.5)), "norme de 1,58 g : invalide");
    s_t += 10;
    VERIFIER(!niv.mesure(s_t, 0, 0, 300), "norme de 0,3 g : invalide");
    PROCHE(niv.etat().pente_x, avant.pente_x, 0.0001f, "mesure invalide : angle gardé");
    VERIFIER(niv.etat().invalides == avant.invalides + 2, "mesures invalides comptées");
    VERIFIER(!niv.etat().bouge, "deux mesures invalides : pas encore « bouge »");
    for (int i = 0; i < 10; ++i) {
        s_t += 10;
        niv.mesure(s_t, 1500, 200, 900);
    }
    VERIFIER(niv.etat().bouge, "dix mesures invalides de suite : la montre bouge");
    PROCHE(niv.etat().pente_x, avant.pente_x, 0.0001f, "la montre bouge : dernière valeur stable gardée");
    VERIFIER(niv.basculer_relatif() == n::Relatif::PAS_PRET, "zéro relatif refusé pendant le mouvement");
    donner(niv, poser({0, -1, 0}, 2).g, 1);
    VERIFIER(!niv.etat().bouge, "mesure valide : ne bouge plus");
    // Une longue pause entre deux mesures ne fait pas sauter le lissage.
    s_t += 60000;
    const V3 g2 = poser({0, -1, 0}, 3.5).g;
    niv.mesure(s_t, static_cast<int32_t>(std::lround(g2.x)), static_cast<int32_t>(std::lround(g2.y)),
               static_cast<int32_t>(std::lround(g2.z)));
    VERIFIER(niv.etat().pente_x < 3.0f, "après une pause d'une minute : pas de saut d'un coup");
}

/* --- Bulle et activité --- */

static void essais_bulle_activite()
{
    VERIFIER(n::decalage_bulle(0.0f, 120.0f) == 0.0f, "bulle au centre à 0°");
    VERIFIER(n::decalage_bulle(0.5f, 120.0f) >= 10.0f, "0,5° : bulle déplacée d'au moins 10 px (course 120 px)");
    float avant = 0.0f;
    bool monotone = true;
    for (int i = 1; i <= 900; ++i) {
        const float d = n::decalage_bulle(i * 0.1f, 120.0f);
        if (d <= avant || d >= 120.0f) monotone = false;
        avant = d;
    }
    VERIFIER(monotone, "bulle : croissante et toujours dans le cercle (0 à 90°)");
    VERIFIER(n::decalage_bulle(-3.0f, 120.0f) == -n::decalage_bulle(3.0f, 120.0f), "bulle : symétrique");
    float dx = 0, dy = 0;
    n::bulle_plat(30.0f, -40.0f, 120.0f, dx, dy);
    VERIFIER(std::sqrt(dx * dx + dy * dy) < 120.0f && dx > 0 && dy < 0 && std::fabs(dx / dy + 0.75f) < 1e-4f,
             "bulle à plat : direction des pentes, bornée au cercle");

    n::Activite act;
    act.commencer(0);
    uint32_t t = 0;
    bool vu = false;
    for (int i = 0; i < 1800; ++i) {   // 3 min, une mesure toutes les 100 ms, bruit de 0,2°
        t += 100;
        const double a = 0.2 * std::sin(i * 0.3);
        vu = act.mesure(t, static_cast<float>(std::sin(a * RAD) * G), 0.0f, static_cast<float>(std::cos(a * RAD) * G)) || vu;
    }
    VERIFIER(!vu && act.inactif(t, 180000), "3 min sans mouvement de plus de 1° : inactif");
    t += 100;
    VERIFIER(act.mesure(t, static_cast<float>(std::sin(1.5 * RAD) * G), 0.0f, static_cast<float>(std::cos(1.5 * RAD) * G)),
             "1,5° : mouvement");
    VERIFIER(!act.inactif(t + 1000, 180000), "après un mouvement : actif");
    act.appui(t + 179000);
    VERIFIER(!act.inactif(t + 181000, 180000), "après un appui : actif");
    VERIFIER(act.inactif(t + 359000, 180000), "3 min après l'appui : inactif");
}

int main()
{
    essais_plat();
    essais_tranche();
    essais_mode();
    essais_zero();
    essais_lissage();
    essais_de_niveau();
    essais_invalides();
    essais_bulle_activite();
    std::printf("Niveau à bulle : %d essais, %d échec(s)\n", s_essais, s_echecs);
    return s_echecs == 0 ? 0 : 1;
}
