/*
 * Essais sur le Mac (sans la montre) de la décision du geste du poignet et du suivi
 * des trames manquées d'AtorSpeed : règle « arriver en position », geste filmé, volant qui vibre.
 *   sh tests/test_geste_trames.sh
 * SPDX-License-Identifier: Apache-2.0
 */
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../components/montre/geste_poignet.hpp"
#include "../components/montre/suivi_trames.hpp"

namespace g = montre::geste;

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

// Gravité vue par l'accéléromètre (repère de l'écran, mg) : haut de l'écran relevé de « tangage »
// degrés, montre penchée sur le côté de « roulis » degrés.
static void position(double tangage, double roulis, int32_t e[3])
{
    const double t = tangage * M_PI / 180.0, r = roulis * M_PI / 180.0;
    e[0] = static_cast<int32_t>(std::lround(1000.0 * std::sin(r) * std::cos(t)));
    e[1] = static_cast<int32_t>(std::lround(1000.0 * std::sin(t)));
    e[2] = static_cast<int32_t>(std::lround(1000.0 * std::cos(r) * std::cos(t)));
}

// Rejoue des mesures toutes les 48 ms (21 Hz) ; f(t) donne la mesure.
template <typename F>
static g::Resultat rejouer(const g::Seuils &s, F f, uint32_t *t_fin = nullptr)
{
    g::Decision d;
    d.commencer(0, s);
    g::Resultat r = g::Resultat::ATTENTE;
    uint32_t t = 0;
    while (d.en_cours() && t < 10000) {
        t += 48;
        int32_t e[3];
        f(t, e);
        r = d.mesure(t, e[0], e[1], e[2]);
    }
    if (t_fin != nullptr) {
        *t_fin = t;
    }
    return r;
}

static void essais_geste()
{
    const g::Seuils s;
    int32_t e[3];
    position(30, 0, e);
    VERIFIER(g::position_lecture(s, e[0], e[1], e[2]), "regardée (30°) : lecture");
    position(60, 10, e);
    VERIFIER(g::position_lecture(s, e[0], e[1], e[2]), "regardée (60°, penchée 10°) : lecture");
    position(0, 0, e);
    VERIFIER(!g::position_lecture(s, e[0], e[1], e[2]), "à plat : pas de lecture");
    position(-30, 0, e);
    VERIFIER(!g::position_lecture(s, e[0], e[1], e[2]), "haut de l'écran vers le bas : pas de lecture");
    position(30, 75, e);
    VERIFIER(!g::position_lecture(s, e[0], e[1], e[2]), "penchée sur le côté 75° : pas de lecture");
    position(30, 45, e);   // 33° au plus (x ≤ 550) ; 53° était accepté avant
    VERIFIER(!g::position_lecture(s, e[0], e[1], e[2]), "penchée sur le côté 45° : pas de lecture");
    position(30, 30, e);
    VERIFIER(g::position_lecture(s, e[0], e[1], e[2]), "penchée sur le côté 30° : lecture");
    VERIFIER(s.x_max_mg == 550 && s.wom_mg == 100 && s.fenetre_ms == 2500 && s.mesures == 4 && s.y_min_mg == 200 &&
             s.z_min_mg == 300 && s.norme_min_mg == 850 && s.norme_max_mg == 1150,
             "défauts (réglés au poignet) : x 550, wom 100, fenêtre 2500, 4 mesures, y 200, z 300, 0,85 à 1,15 g");
    VERIFIER(g::position_lecture(s, 63, 462, 855) && !g::position_lecture(s, -111, 87, 990),
             "trace au poignet : regard (63, 462, 855) en lecture ; montre presque à plat (y 87) non");
    VERIFIER(g::position_lecture(s, 158, 325, 946), "position de lecture mesurée au poignet (158, 325, 946) : lecture");
    position(85, 0, e);
    VERIFIER(!g::position_lecture(s, e[0], e[1], e[2]), "presque verticale : pas de lecture");
    VERIFIER(!g::position_lecture(s, 0, 600, 0), "bras pendant (écran de côté) : pas de lecture");
    VERIFIER(!g::position_lecture(s, 0, 900, 1300), "montre qui bouge (1,6 g) : pas de lecture");
    VERIFIER(!g::position_lecture(s, 0, -1000, 0), "écran vers le sol : pas de lecture");

    // Geste complet : bras qui monte (0,5 s, mesures hors position), puis montre regardée.
    uint32_t t_fin = 0;
    g::Resultat r = rejouer(s, [](uint32_t t, int32_t m[3]) {
        if (t < 500) {
            m[0] = 300; m[1] = -200; m[2] = 1500;       // mouvement
        } else {
            position(35, 5, m);
        }
    }, &t_fin);
    VERIFIER(r == g::Resultat::ACCEPTE, "bras levé puis montre regardée : accepté");
    VERIFIER(t_fin < 700, "accepté en moins de 0,7 s");
    std::printf("Geste accepté à %u ms\n", t_fin);

    r = rejouer(s, [](uint32_t, int32_t m[3]) { position(0, 0, m); });
    VERIFIER(r == g::Resultat::REFUSE, "montre posée à plat : refusé");
    r = rejouer(s, [](uint32_t t, int32_t m[3]) {   // marche : bras qui se balance
        m[0] = static_cast<int32_t>(900 * std::sin(t / 150.0)); m[1] = -300; m[2] = 400;
    });
    VERIFIER(r == g::Resultat::REFUSE, "bras qui se balance : refusé");
    r = rejouer(s, [](uint32_t t, int32_t m[3]) {   // position bonne une mesure sur deux : refusé
        if (t < 200) { m[0] = 300; m[1] = -200; m[2] = 1500; }   // bras qui arrive d'abord
        else if ((t / 48) % 2 == 0) { position(35, 0, m); } else { m[0] = 0; m[1] = 0; m[2] = 1000; }
    });
    VERIFIER(r == g::Resultat::REFUSE, "position bonne une mesure sur deux : refusé");
    g::Seuils lent = s;
    lent.fenetre_ms = 400;
    r = rejouer(lent, [](uint32_t t, int32_t m[3]) {
        if (t < 500) { m[0] = 0; m[1] = 0; m[2] = 1000; } else { position(35, 0, m); }
    });
    VERIFIER(r == g::Resultat::REFUSE, "position atteinte après la fenêtre : refusé");

    g::Decision d;
    d.commencer(1000, s);
    VERIFIER(d.temps(1000 + s.fenetre_ms - 1) == g::Resultat::ATTENTE, "capteur muet : attente dans la fenêtre");
    VERIFIER(d.temps(1000 + s.fenetre_ms) == g::Resultat::REFUSE, "capteur muet : refus à la fin de la fenêtre");
    d.commencer(0xFFFFFF00u, s);   // passage de l'horloge en ms par zéro
    VERIFIER(d.temps(100) == g::Resultat::ATTENTE, "horloge qui repasse par zéro : pas de refus immédiat");

    // Axes
    g::Axes a;
    char t[16];
    g::ecrire_axes(a, t, sizeof(t));
    VERIFIER(std::strcmp(t, "y,x,-z") == 0, "axes par défaut : y,x,-z");
    const int32_t capteur[3] = {100, 200, -900};
    int32_t ecran[3];
    g::vers_ecran(a, capteur, ecran);
    VERIFIER(ecran[0] == 200 && ecran[1] == 100 && ecran[2] == 900, "axes par défaut appliqués");
    VERIFIER(g::lire_axes("-x, z ,y", a) && a.source[0] == 0 && a.signe[0] == -1 && a.source[1] == 2 && a.source[2] == 1,
             "lecture d'axes");
    VERIFIER(!g::lire_axes("x,x,z", a), "axe en double refusé");
    VERIFIER(!g::lire_axes("x,y", a), "deux axes refusés");
    VERIFIER(!g::lire_axes("x,y,z,", a), "texte en trop refusé");
}

// Nombres pseudo-aléatoires reproductibles (mêmes essais à chaque fois).
static uint32_t s_graine = 12345;
static int32_t hasard(int32_t ampleur)   // entre -ampleur et +ampleur
{
    s_graine = s_graine * 1664525u + 1013904223u;
    return static_cast<int32_t>((s_graine >> 8) % static_cast<uint32_t>(2 * ampleur + 1)) - ampleur;
}

// Geste filmé (vidéo) : le bras arrive d'en bas en `duree` ms (montre tournée vers le bas
// et sur le côté au départ), s'arrête net, puis écran presque à plat face à lui (x≈158 y≈325 z≈946),
// tenu. Mouvement : poussée puis freinage (± 350 mg) et à-coup de l'arrêt (−400 mg sur z) à la fin.
// Avant `premiere` ms, les registres sont encore à 0 (mesure pas sortie).
static void geste_video(uint32_t t, uint32_t duree, uint32_t premiere, int32_t m[3])
{
    if (t < premiere) {
        m[0] = 0; m[1] = 0; m[2] = 0;
        return;
    }
    static const double DEPART[3] = {296, -940, 171};   // bras en bas : 12 h vers le sol, écran de côté
    static const double LECTURE[3] = {158, 325, 946};
    if (t >= duree) {
        for (int i = 0; i < 3; ++i) {
            m[i] = static_cast<int32_t>(LECTURE[i]) + hasard(20);
        }
        return;
    }
    const double f = static_cast<double>(t) / duree;
    double v[3], n = 0;
    for (int i = 0; i < 3; ++i) {
        v[i] = DEPART[i] + (LECTURE[i] - DEPART[i]) * f;
        n += v[i] * v[i];
    }
    n = std::sqrt(n);
    const double pousse = 350.0 * std::sin(2 * M_PI * f);
    for (int i = 0; i < 3; ++i) {
        m[i] = static_cast<int32_t>(std::lround(1000.0 * v[i] / n));
    }
    m[1] += static_cast<int32_t>(pousse);
    m[2] += static_cast<int32_t>(pousse);
    if (f > 0.85) {
        m[2] -= 400;   // arrêt net
    }
}

// Montre posée (volant, bureau) dans la position `base`, secouée : bruit de ± bruit mg sur chaque axe et,
// une mesure sur 12 environ, un à-coup de ± 450 mg sur un axe.
static void vibration(const int32_t base[3], int32_t bruit, int32_t m[3])
{
    for (int i = 0; i < 3; ++i) {
        m[i] = base[i] + hasard(bruit);
    }
    if (hasard(1000) > 834) {
        const int axe = (hasard(1000) + 1000) % 3;
        m[axe] += hasard(1) >= 0 ? 450 : -450;
    }
}

// Fenêtres successives (réveils du capteur) sur la même Decision, comme la veille ; renvoie le nombre
// d'acceptations, compte les refus « déjà en position » et les mesures faites.
template <typename F>
static int fenetres(g::Decision &d, const g::Seuils &s, int nombre, F f, int *deja = nullptr, uint32_t *mesures = nullptr)
{
    int acceptes = 0;
    uint32_t t = 100000;
    for (int k = 0; k < nombre; ++k) {
        t += 3000;   // un réveil toutes les 3 s environ (≈ 100 par 5 min, comme mesuré en voiture)
        d.commencer(t, s);
        uint32_t u = 0;
        while (d.en_cours() && u < 10000) {
            u += 48;
            int32_t m[3];
            f(u, m);
            const g::Resultat r = d.mesure(t + u, m[0], m[1], m[2]);
            if (r == g::Resultat::ACCEPTE) {
                ++acceptes;
            } else if (r == g::Resultat::REFUSE && d.deja_en_position() && deja != nullptr) {
                ++*deja;
            }
        }
        if (mesures != nullptr) {
            *mesures += d.mesures_vues();
        }
    }
    return acceptes;
}

static void essais_arriver_en_position()
{
    const g::Seuils s;
    uint32_t t_fin = 0;

    // Geste de la vidéo : bras qui bouge ≈ 0,8 s hors position puis position tenue : accepté, en moins de 2,5 s.
    g::Resultat r = rejouer(s, [](uint32_t t, int32_t m[3]) { geste_video(t, 800, 0, m); }, &t_fin);
    VERIFIER(r == g::Resultat::ACCEPTE, "geste de la vidéo (0,8 s) : accepté");
    VERIFIER(t_fin >= 800 && t_fin < 2500, "geste de la vidéo : accepté après l'arrivée et en moins de 2,5 s");
    std::printf("geste de la vidéo accepté à %u ms\n", t_fin);
    r = rejouer(s, [](uint32_t t, int32_t m[3]) { geste_video(t, 500, 0, m); }, &t_fin);
    VERIFIER(r == g::Resultat::ACCEPTE && t_fin < 2500, "geste rapide (0,5 s) : accepté");
    r = rejouer(s, [](uint32_t t, int32_t m[3]) { geste_video(t, 1000, 0, m); }, &t_fin);
    VERIFIER(r == g::Resultat::ACCEPTE && t_fin < 2500, "geste lent (1 s) : accepté");
    // Premières mesures en retard (registres à 0 pendant 300 ms) : elles ne comptent pas, le début est
    // jugé sur les mesures suivantes (bras encore en mouvement) : accepté.
    r = rejouer(s, [](uint32_t t, int32_t m[3]) { geste_video(t, 800, 300, m); }, &t_fin);
    VERIFIER(r == g::Resultat::ACCEPTE && t_fin < 2500, "geste de la vidéo, 1re mesure à 300 ms : accepté");
    // Montre à plat (clavier, table) relevée pour lire en 0,6 s : pas de marge sur y, accepté.
    r = rejouer(s, [](uint32_t t, int32_t m[3]) {
        const double f = t >= 600 ? 1.0 : t / 600.0;
        m[0] = static_cast<int32_t>(158 * f); m[1] = static_cast<int32_t>(325 * f); m[2] = 1000 - static_cast<int32_t>(54 * f);
    }, &t_fin);
    VERIFIER(r == g::Resultat::ACCEPTE, "montre à plat relevée pour lire (0,6 s) : accepté");

    // Déjà en position au début : refus tout de suite (3 mesures), noté « déjà en position ».
    g::Decision d;
    d.commencer(0, s);
    d.mesure(48, 158, 325, 946);
    d.mesure(96, 160, 330, 940);
    r = d.mesure(144, 150, 320, 950);
    VERIFIER(r == g::Resultat::REFUSE && d.deja_en_position() && !d.en_cours(), "déjà en position aux 3 premières mesures : refus");
    d.commencer(500, s);
    d.mesure(548, 158, 325, 946);
    VERIFIER(d.en_cours(), "en position à la 1re mesure seulement : on attend les suivantes");
    d.commencer(1000, s);
    d.mesure(1048, 300, -700, 600);
    d.mesure(1096, 300, -700, 600);
    r = d.mesure(1144, 158, 325, 946);
    VERIFIER(r == g::Resultat::ATTENTE && !d.deja_en_position(), "bras qui arrive, en position à la 3e mesure : pas « déjà là »");
    d.commencer(2000, s);
    d.mesure(2048, 0, 0, 0);   // registres à 0 : ne compte pas
    d.mesure(2096, 158, 325, 946);
    d.mesure(2144, 158, 325, 946);
    r = d.mesure(2192, 158, 325, 946);
    VERIFIER(r == g::Resultat::REFUSE && d.deja_en_position(), "mesure à 0 puis 3 en position : refusé (déjà là)");
    d.commencer(3000, s);
    VERIFIER(!d.deja_en_position(), "nouvelle fenêtre : « déjà » remis à zéro");
    d.mesure(3048, 158, 325, 1400);   // norme 1,5 g (à-coup) mais angles de lecture : déjà là quand même
    d.mesure(3096, 158, 325, 946);
    d.mesure(3144, 158, 325, 946);
    VERIFIER(!d.en_cours() && d.deja_en_position(), "à-coup au début, angles de lecture : déjà là");
    d.commencer(4000, s);
    d.mesure(4048, 620, 325, 800);   // x 620 : hors lecture (550) mais dans la marge du début (650)
    d.mesure(4096, 620, 325, 800);
    r = d.mesure(4144, 620, 325, 800);
    VERIFIER(r == g::Resultat::REFUSE && d.deja_en_position(), "près de la limite sur le côté (x 620) : compte comme déjà là");
    d.commencer(5000, s);
    r = d.mesure(5048, 0, 50, 1000);   // à plat (y 50 < 100) : pas « déjà là »
    VERIFIER(r == g::Resultat::ATTENTE && !d.deja_en_position(), "à plat au début : pas « déjà là »");

    // Volant qui vibre : déjà en position, petites variations et à-coups, 300 réveils : jamais accepté.
    int32_t volant[3];
    position(35, 25, volant);
    int deja = 0;
    uint32_t mesures = 0;
    int acc = fenetres(d, s, 300, [&volant](uint32_t, int32_t m[3]) { vibration(volant, 120, m); }, &deja, &mesures);
    VERIFIER(acc <= 15, "volant qui vibre (300 réveils) : 5 % acceptés au plus");
    VERIFIER(deja >= 280, "volant qui vibre : refusés « déjà en position » presque tous");
    VERIFIER(mesures <= 300 * 5, "volant qui vibre : 5 mesures au plus par réveil en moyenne (au lieu de 52)");
    std::printf("volant qui vibre, %d acceptés, %d « déjà en position » sur 300, %.1f mesures par réveil\n",
                acc, deja, mesures / 300.0);
    // Volant près de la limite sur le côté (x ≈ 500) : jamais accepté non plus.
    position(35, 38, volant);
    deja = 0;
    acc = fenetres(d, s, 300, [&volant](uint32_t, int32_t m[3]) { vibration(volant, 120, m); }, &deja);
    VERIFIER(acc <= 30, "volant près de la limite (x ≈ 500) qui vibre : 10 % acceptés au plus");
    std::printf("volant près de la limite, %d acceptés, %d « déjà en position » sur 300\n", acc, deja);
    // Avec l'ancien réglage x ≤ 800 et sans la règle, chaque réveil pouvait rallumer : ici, la
    // règle seule suffit aussi avec x ≤ 800.
    g::Seuils s800 = s;
    s800.x_max_mg = 800;
    s800.wom_mg = 100;
    position(35, 45, volant);
    acc = fenetres(d, s800, 300, [&volant](uint32_t, int32_t m[3]) { vibration(volant, 120, m); });
    VERIFIER(acc <= 30, "ancien réglage x 800, volant penché 45° qui vibre : 10 % acceptés au plus");

    // Mains posées une fois sur le volant (le bras arrive), puis vibrations : un rallumage au plus.
    position(35, 25, volant);
    int total = fenetres(d, s, 1, [&volant](uint32_t t, int32_t m[3]) {
        if (t < 500) { m[0] = 296; m[1] = -940; m[2] = 171; m[1] += static_cast<int32_t>(t); }   // bras qui monte
        else { vibration(volant, 60, m); }
    });
    total += fenetres(d, s, 300, [&volant](uint32_t, int32_t m[3]) { vibration(volant, 120, m); });
    VERIFIER(total <= 30, "mains posées une fois puis 300 vibrations : 30 rallumages au plus (10 %)");
    std::printf("mains posées puis 300 réveils de vibrations : %d rallumage(s)\n", total);
    // … et ensuite un vrai geste (le bras quitte le volant, redescend, puis revient lire) : accepté.
    acc = fenetres(d, s, 1, [](uint32_t t, int32_t m[3]) { geste_video(t, 800, 0, m); });
    VERIFIER(acc == 1, "après le volant, vrai geste : accepté");
}

static void essais_trames()
{
    namespace t = montre::trames;
    bool sm = false;
    VERIFIER(t::classer("NODATA", sm) == t::Trame::NO_DATA && sm, "NO DATA");
    VERIFIER(t::classer("SEARCHING...NODATA", sm) == t::Trame::NO_DATA && sm, "SEARCHING puis NO DATA");
    VERIFIER(t::classer("STOPPED", sm) == t::Trame::STOPPED && sm, "STOPPED");
    VERIFIER(t::classer("CANERROR", sm) == t::Trame::ERREUR && sm, "CAN ERROR");
    VERIFIER(t::classer("?", sm) == t::Trame::AUTRE && sm, "?");
    VERIFIER(t::classer("", sm) == t::Trame::AUTRE && sm, "réponse vide");
    VERIFIER(t::classer("41OC1A", sm) == t::Trame::AUTRE && !sm, "réponse illisible : autre, pas « sans moteur »");

    const int64_t MS = 1000;
    t::Suivi s;
    s.connexion();
    t::Decision d = s.mauvaise(t::Trame::NO_DATA, true, 0);
    VERIFIER(d.contact_coupe && d.relancer_protocole, "avant le 1er régime : contact coupé tout de suite (comme avant)");
    d = s.mauvaise(t::Trame::NO_DATA, true, 100 * MS);
    VERIFIER(!d.contact_coupe && d.pause && d.relancer_protocole, "contact déjà coupé : pause d'1 s (comme avant)");

    // Lecture à 10 par seconde, une trame manquée : rien ne bouge.
    s.regime(1000 * MS);
    d = s.mauvaise(t::Trame::NO_DATA, true, 1100 * MS);
    VERIFIER(!d.contact_coupe && !d.relancer_protocole && !d.pause, "1 NO DATA : valeur gardée, pas de recherche");
    s.regime(1200 * MS);
    VERIFIER(s.compteurs().plus_long_trou_ms == 200, "trou d'une trame : 200 ms");
    // 2 mauvaises puis un régime : rien.
    d = s.mauvaise(t::Trame::STOPPED, true, 1300 * MS);
    d = s.mauvaise(t::Trame::ERREUR, true, 1400 * MS);
    VERIFIER(!d.contact_coupe, "2 mauvaises de suite : valeur gardée");
    s.regime(1500 * MS);
    // 3 mauvaises de suite : contact coupé à la 3e.
    d = s.mauvaise(t::Trame::NO_DATA, true, 1600 * MS);
    VERIFIER(!d.contact_coupe, "1re de 3");
    d = s.mauvaise(t::Trame::NO_DATA, true, 1700 * MS);
    VERIFIER(!d.contact_coupe, "2e de 3");
    d = s.mauvaise(t::Trame::NO_DATA, true, 1800 * MS);
    VERIFIER(d.contact_coupe && d.relancer_protocole && !d.pause, "3e mauvaise de suite : contact coupé, recherche");
    VERIFIER(s.compteurs().plus_long_trou_ms == 300, "trou jusqu'au contact coupé : 300 ms");
    d = s.mauvaise(t::Trame::NO_DATA, true, 2800 * MS);
    VERIFIER(d.pause, "contact coupé : pause ensuite");
    VERIFIER(s.compteurs().plus_long_trou_ms == 300, "le temps contact coupé ne compte pas comme un trou");
    s.regime(5000 * MS);
    VERIFIER(s.compteurs().plus_long_trou_ms == 300, "retour du régime après contact coupé : pas de trou de 3 s");

    // Module lent (ligne K) : réponses illisibles pendant 2 s : contact coupé au bout de 2 s.
    d = s.mauvaise(t::Trame::AUTRE, false, 5500 * MS);
    VERIFIER(!d.contact_coupe, "illisible à 0,5 s : rien");
    d = s.mauvaise(t::Trame::AUTRE, false, 6900 * MS);
    VERIFIER(!d.contact_coupe, "illisible à 1,9 s : rien");
    d = s.mauvaise(t::Trame::AUTRE, false, 7000 * MS);
    VERIFIER(d.contact_coupe, "2 s sans régime : contact coupé");
    VERIFIER(s.compteurs().plus_long_trou_ms == 2000, "plus long trou : 2000 ms");

    // Pas de réponse (délai) : compté, puis NO DATA plus de 2 s après le dernier régime : contact coupé.
    s.regime(10000 * MS);
    s.pas_de_reponse();
    d = s.mauvaise(t::Trame::NO_DATA, true, 14000 * MS);
    VERIFIER(d.contact_coupe, "NO DATA 4 s après le dernier régime (après un délai) : contact coupé");

    // Nouvelle liaison : comme au départ.
    s.connexion();
    d = s.mauvaise(t::Trame::NO_DATA, true, 20000 * MS);
    VERIFIER(d.contact_coupe, "nouvelle liaison : contact coupé dès la 1re mauvaise réponse");

    const t::Compteurs &c = s.compteurs();
    VERIFIER(c.regimes == 5 && c.no_data == 9 && c.stopped == 1 && c.erreur == 1 && c.autre == 3 &&
             c.pas_de_reponse == 1 && c.contact_coupe == 5 && c.manquees() == 15, "compteurs");
    std::printf("Trames : %u régimes, %u manquées, contact coupé %u fois, plus long trou %u ms\n", c.regimes,
                c.manquees(), c.contact_coupe, c.plus_long_trou_ms);
}

int main()
{
    essais_geste();
    essais_arriver_en_position();
    essais_trames();
    std::printf("%d essais, %d échec(s)\n", s_essais, s_echecs);
    return s_echecs == 0 ? 0 : 1;
}
