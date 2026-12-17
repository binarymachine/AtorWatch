/*
 * Essais sur le Mac (sans la montre) des règles de « Un petit bond » (course à obstacles) et du détecteur du
 * coup de poignet.
 *   sh tests/test_jeu_course.sh
 * SPDX-License-Identifier: Apache-2.0
 */
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "../components/montre/jeu_course.hpp"

namespace j = montre::jeu;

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

// Tailles des images du jeu : personnage 72 × 72, obstacles 36 × 48,
// 48 × 72 et 84 × 48.
static j::Params params_images()
{
    j::Params p;
    p.perso = {72, 72};
    p.obstacles[0] = {36, 48};
    p.obstacles[1] = {48, 72};
    p.obstacles[2] = {84, 48};
    return p;
}

static const char *const NOMS[j::NB_TYPES] = {"petit", "haut", "large"};

/* --- Saut --- */

static void essais_saut()
{
    j::Partie partie;
    const j::Params p = params_images();
    partie.initialiser(p, 1);
    VERIFIER(partie.etat() == j::Etat::ATTENTE, "au départ, la partie attend");
    partie.avancer(0.5f);
    VERIFIER(partie.distance() == 0.0f, "en attente, rien ne défile");

    VERIFIER(partie.sauter(), "un saut en attente commence la partie");
    VERIFIER(partie.etat() == j::Etat::EN_JEU, "la partie est commencée");
    VERIFIER(partie.en_l_air(), "et le personnage saute");
    float h_max = 0.0f, t = 0.0f, t_sol = -1.0f;
    const float dt = 0.010f;
    bool double_saut = false;
    while (t < 2.0f) {
        if (t > 0.2f && t < 0.3f) {
            partie.sauter();   // en l'air : pas de deuxième saut avant l'atterrissage (tampon trop tôt)
            if (partie.sauts() > 1) {
                double_saut = true;
            }
        }
        partie.avancer(dt);
        t += dt;
        if (partie.hauteur() > h_max) {
            h_max = partie.hauteur();
        }
        if (t_sol < 0.0f && !partie.en_l_air()) {
            t_sol = t;
        }
    }
    VERIFIER(!double_saut, "un seul saut à la fois");
    VERIFIER(partie.sauts() == 1, "demande trop tôt (plus de 120 ms avant l'atterrissage) : oubliée");
    std::printf("  saut : sommet %.1f px (calculé %.1f), au sol après %.3f s (calculé %.3f)\n", h_max,
                partie.hauteur_max(), t_sol, partie.duree_saut());
    VERIFIER(std::fabs(h_max - partie.hauteur_max()) < 2.0f, "sommet du saut = impulsion² / 2g");
    VERIFIER(std::fabs(t_sol - partie.duree_saut()) < 0.02f, "durée du saut = 2 × impulsion / g");
    VERIFIER(partie.hauteur() == 0.0f && partie.vitesse_verticale() == 0.0f, "atterrissage : au sol, arrêté");
    float plus_haut = 0.0f;
    for (const j::Taille &o : p.obstacles) {
        plus_haut = o.h > plus_haut ? o.h : plus_haut;
    }
    VERIFIER(partie.hauteur_max() >= plus_haut + 40.0f, "le saut passe le plus haut obstacle avec 40 px de marge");

    // Même saut avec un pas de 33 ms (minuteur de la montre) : même sommet à peu près.
    j::Partie p33;
    p33.initialiser(p, 1);
    p33.sauter();
    float h33 = 0.0f;
    for (int i = 0; i < 40; ++i) {
        p33.avancer(0.033f);
        h33 = p33.hauteur() > h33 ? p33.hauteur() : h33;
    }
    VERIFIER(std::fabs(h33 - partie.hauteur_max()) < 6.0f && !p33.en_l_air(), "pas de 33 ms : même arc, posé");

    // Tampon : demande 80 ms avant l'atterrissage = saut à l'atterrissage.
    j::Partie pt;
    pt.initialiser(p, 1);
    pt.sauter();
    float tt = 0.0f;
    bool demande = false;
    while (tt < 1.2f) {
        if (!demande && tt >= pt.duree_saut() - 0.08f) {
            pt.sauter();
            demande = true;
        }
        pt.avancer(0.01f);
        tt += 0.01f;
    }
    VERIFIER(pt.sauts() == 2, "demande juste avant l'atterrissage : saut à l'atterrissage");
}

/* --- Collisions --- */

static void essais_collisions()
{
    const j::Params p = params_images();
    j::Partie partie;
    partie.initialiser(p, 1);
    partie.commencer();
    const float m = p.marge;
    const float droite_perso = p.perso_x + p.perso.l;

    j::Obstacle o;
    o.actif = true;
    o.type = 0;
    o.x = p.perso_x + 10.0f;
    VERIFIER(partie.touche(o), "obstacle sous le personnage au sol : touché");
    o.x = droite_perso - 2.0f * m + 0.5f;   // images qui se chevauchent de 2 × marge - 0,5 px
    VERIFIER(!partie.touche(o), "chevauchement des images plus petit que les deux marges : pas touché");
    o.x = droite_perso - 2.0f * m - 1.0f;
    VERIFIER(partie.touche(o), "1 px de plus : touché");
    o.x = p.perso_x - p.obstacles[0].l + 2.0f * m - 0.5f;   // derrière le personnage
    VERIFIER(!partie.touche(o), "obstacle déjà passé (chevauchement < marges) : pas touché");

    // Personnage en l'air au-dessus de l'obstacle : on le fait sauter puis on regarde au sommet.
    j::Params sans = p;
    sans.generer = false;
    j::Partie haut;
    haut.initialiser(sans, 1);
    haut.sauter();
    while (haut.vitesse_verticale() > 0.0f) {
        haut.avancer(0.005f);
    }
    j::Obstacle grand;
    grand.actif = true;
    grand.type = 1;
    grand.x = p.perso_x;
    VERIFIER(!haut.touche(grand), "au sommet du saut, au-dessus du plus haut obstacle : pas touché");

    // Pieds à hauteur juste sous / juste sur le haut de la boîte : on cherche le moment exact.
    j::Partie bas;
    bas.initialiser(sans, 1);
    bas.sauter();
    bool vu_touche = false, vu_libre = false;
    j::Obstacle petit;
    petit.actif = true;
    petit.type = 0;
    petit.x = p.perso_x;
    const float limite = p.obstacles[0].h - 2.0f * m;   // pieds (h + m) = haut de la boîte (h - m)
    while (bas.en_l_air() || !vu_libre) {
        bas.avancer(0.001f);
        if (bas.hauteur() < limite - 0.5f && bas.hauteur() > 0.5f) vu_touche |= bas.touche(petit);
        if (bas.hauteur() > limite + 0.5f) vu_libre |= !bas.touche(petit);
        if (!bas.en_l_air()) break;
    }
    VERIFIER(vu_touche && vu_libre, "hauteur des pieds : touché sous le haut de la boîte, libre au-dessus");

    // En jeu, un obstacle qui arrive sans saut fait perdre ; le record est gardé.
    j::Partie perd;
    perd.initialiser(sans, 1);
    perd.definir_record(1000);
    perd.commencer();
    perd.placer_obstacle(1, droite_perso + 200.0f);
    for (int i = 0; i < 300 && perd.etat() == j::Etat::EN_JEU; ++i) {
        perd.avancer(0.01f);
    }
    VERIFIER(perd.etat() == j::Etat::PERDU, "sans saut, l'obstacle fait perdre");
    VERIFIER(perd.record() == 1000 && perd.score() > 0 && !perd.prendre_record_battu(), "score plus petit que le record : record gardé, pas battu");
    VERIFIER(!perd.sauter(), "juste après la chute, un saut ne relance pas (pause)");
    perd.avancer(0.7f);
    VERIFIER(perd.sauter() && perd.etat() == j::Etat::EN_JEU && perd.distance() == 0.0f,
             "après la pause, un saut relance une partie");
}

/* --- Fenêtre de saut pour chaque obstacle --- */

// Partie à vitesse fixe, un seul obstacle posé à 1,5 s ; saut demandé après « delai_s ». Vrai si
// l'obstacle passe sans toucher.
static bool franchi(int type, float vitesse, float delai_s, float dt)
{
    j::Params p = params_images();
    p.generer = false;
    p.vitesse_min = p.vitesse_max = vitesse;
    p.acceleration = 0.0f;
    j::Partie partie;
    partie.initialiser(p, 1);
    partie.commencer();
    partie.placer_obstacle(type, p.perso_x + p.perso.l + vitesse * 1.5f);
    float t = 0.0f;
    bool saute = false;
    while (t < 4.0f) {
        if (!saute && t >= delai_s - 1e-6f) {
            partie.sauter();
            saute = true;
        }
        partie.avancer(dt);
        t += dt;
        if (partie.etat() == j::Etat::PERDU) {
            return false;
        }
        if (!partie.obstacle(0).actif) {
            return true;
        }
    }
    return true;
}

// Plus longue suite de délais qui passent (en s), délais essayés tous les « pas » de 0 à 2,5 s.
static float fenetre(int type, float vitesse, float dt, float pas)
{
    float meilleure = 0.0f, debut = -1.0f;
    for (float d = 0.0f; d <= 2.5f; d += pas) {
        if (franchi(type, vitesse, d, dt)) {
            if (debut < 0.0f) debut = d;
            if (d - debut + pas > meilleure) meilleure = d - debut + pas;
        } else {
            debut = -1.0f;
        }
    }
    return meilleure;
}

static void essais_fenetres()
{
    const j::Params p = params_images();
    for (int type = 0; type < j::NB_TYPES; ++type) {
        for (float v : {p.vitesse_min, p.vitesse_max}) {
            const float f5 = fenetre(type, v, 0.005f, 0.005f);
            const float f33 = fenetre(type, v, 0.033f, 0.033f);
            std::printf("  fenêtre de saut, obstacle %-5s à %3.0f px/s : %3.0f ms (pas de 5 ms), %3.0f ms (pas de 33 ms)\n",
                        NOMS[type], v, f5 * 1000.0f, f33 * 1000.0f);
            char texte[120];
            std::snprintf(texte, sizeof(texte), "obstacle %s à %.0f px/s : fenêtre de saut d'au moins 150 ms", NOMS[type], v);
            VERIFIER(f5 >= 0.150f, texte);
            std::snprintf(texte, sizeof(texte), "obstacle %s à %.0f px/s, minuteur de 33 ms : fenêtre d'au moins 150 ms",
                          NOMS[type], v);
            VERIFIER(f33 >= 0.150f - 0.001f, texte);
            std::snprintf(texte, sizeof(texte), "obstacle %s à %.0f px/s : pas franchi sans sauter", NOMS[type], v);
            VERIFIER(!franchi(type, v, 99.0f, 0.005f), texte);
        }
    }
}

/* --- Partie complète avec un joueur automatique --- */

// Le joueur saute pour que le sommet du saut tombe au-dessus du milieu de l'obstacle, décalé de
// « decalage_s » (négatif : en avance). Rend le temps de jeu (s) avant la chute (ou « duree_s »).
static float jouer(uint32_t graine, float decalage_s, float dt, float duree_s, j::Partie &partie, float *v_max_vue = nullptr)
{
    partie.initialiser(params_images(), graine);
    partie.commencer();
    const j::Params &p = partie.params();
    const float centre_perso = p.perso_x + p.perso.l / 2.0f;
    float t = 0.0f, vmax = 0.0f;
    while (t < duree_s && partie.etat() == j::Etat::EN_JEU) {
        if (!partie.en_l_air()) {
            for (int i = 0; i < j::MAX_OBSTACLES; ++i) {
                const j::Obstacle &o = partie.obstacle(i);
                if (!o.actif) continue;
                const float dist = o.x + p.obstacles[o.type].l / 2.0f - centre_perso;
                if (dist > 0.0f && dist / partie.vitesse() - partie.duree_saut() / 2.0f <= decalage_s) {
                    partie.sauter();
                    break;
                }
            }
        }
        partie.avancer(dt);
        t += dt;
        vmax = partie.vitesse() > vmax ? partie.vitesse() : vmax;
    }
    if (v_max_vue != nullptr) *v_max_vue = vmax;
    return t;
}

static void essais_partie()
{
    const j::Params p = params_images();
    j::Partie partie;
    // Vitesse : monte doucement et plafonne.
    j::Params sans = p;
    sans.generer = false;
    partie.initialiser(sans, 1);
    partie.commencer();
    float avant = partie.vitesse();
    bool monte = true;
    for (int i = 0; i < 1000; ++i) {     // 10 s
        partie.avancer(0.01f);
        monte &= partie.vitesse() >= avant;
        avant = partie.vitesse();
    }
    VERIFIER(monte && partie.vitesse() > p.vitesse_min + 20.0f && partie.vitesse() < p.vitesse_min + 30.0f,
             "la vitesse monte doucement (+25 px/s en 10 s)");
    for (int i = 0; i < 20000; ++i) {    // 200 s de plus
        partie.avancer(0.01f);
    }
    VERIFIER(partie.vitesse() == p.vitesse_max, "la vitesse plafonne");
    std::printf("  vitesse : %.0f px/s au départ, %.0f au plafond (atteint en %.0f s)\n", p.vitesse_min, p.vitesse_max,
                (p.vitesse_max - p.vitesse_min) / p.acceleration);

    // Joueur automatique : il doit tenir 150 s (plafond atteint), en avance, à l'heure ou en retard de 75 ms.
    for (float dt : {0.010f, 0.033f}) {
        for (float d : {-0.075f, 0.0f, 0.075f}) {
            for (uint32_t graine : {1u, 2u, 3u, 12345u}) {
                float vmax = 0.0f;
                const float t = jouer(graine, d, dt, 150.0f, partie, &vmax);
                char texte[160];
                std::snprintf(texte, sizeof(texte), "joueur automatique (décalage %+.0f ms, pas %.0f ms, graine %u) : 150 s sans "
                              "tomber (tombé à %.1f s, %.0f px/s, score %u)", d * 1000.0f, dt * 1000.0f, graine, t, partie.vitesse(),
                              partie.score());
                VERIFIER(partie.etat() == j::Etat::EN_JEU && vmax == p.vitesse_max, texte);
            }
        }
    }
    // Décalage de 200 ms : trop tard pour le large à petite vitesse, le joueur doit tomber.
    jouer(1, 0.25f, 0.01f, 150.0f, partie);
    VERIFIER(partie.etat() == j::Etat::PERDU, "saut bien trop tard : on tombe");

    // Même graine = même partie ; autre graine = autre partie.
    j::Partie a, b, c;
    jouer(42, 0.0f, 0.02f, 60.0f, a);
    jouer(42, 0.0f, 0.02f, 60.0f, b);
    jouer(43, 0.0f, 0.02f, 60.0f, c);
    bool pareil = a.score() == b.score() && a.sauts() == b.sauts();
    bool autre = false;
    for (int i = 0; i < j::MAX_OBSTACLES; ++i) {
        pareil &= a.obstacle(i).actif == b.obstacle(i).actif && a.obstacle(i).x == b.obstacle(i).x &&
                  a.obstacle(i).type == b.obstacle(i).type;
        autre |= a.obstacle(i).x != c.obstacle(i).x || a.obstacle(i).type != c.obstacle(i).type;
    }
    VERIFIER(pareil, "même graine : même partie (obstacles, score, sauts)");
    VERIFIER(autre, "autre graine : autre partie");
    j::Hasard h1(7), h2(7);
    bool meme = true;
    int comptes[3] = {0, 0, 0};
    for (int i = 0; i < 3000; ++i) {
        meme &= h1.suivant() == h2.suivant();
        ++comptes[h1.moins_que(3)];
        h2.moins_que(3);
    }
    VERIFIER(meme, "hasard : même graine, même suite");
    VERIFIER(comptes[0] > 800 && comptes[1] > 800 && comptes[2] > 800, "hasard : les trois obstacles sortent");

    // Score et record.
    j::Partie r;
    jouer(5, 0.0f, 0.01f, 30.0f, r);
    const uint32_t score30 = r.score();
    VERIFIER(score30 > 300 && score30 < 600, "score : environ 14 points par seconde au départ");
    r.definir_record(0);
    r.placer_obstacle(1, r.params().perso_x);   // posé sur le personnage : perdu tout de suite
    while (r.en_l_air()) r.avancer(0.01f);
    r.avancer(0.01f);
    VERIFIER(r.etat() == j::Etat::PERDU && r.record() == r.score() && r.prendre_record_battu(), "record battu, signalé");
    VERIFIER(!r.prendre_record_battu(), "record battu signalé une seule fois");
    std::printf("  joueur automatique : score %u après 30 s\n", score30);
}

/* --- Détecteur du coup de poignet --- */

struct Signal {
    double gx, gy, gz;   // gravité (mg, repère de l'écran)
};

// Bruit reproductible de ±amplitude mg.
static int32_t bruit(j::Hasard &h, int amplitude)
{
    return static_cast<int32_t>(h.moins_que(2 * amplitude + 1)) - amplitude;
}

// Rejoue des mesures toutes les 10 ms pendant duree_ms ; f(t_ms, e) donne la mesure (mg).
template <typename F>
static uint32_t coups(j::DetecteurCoup &d, uint32_t duree_ms, F f, uint32_t t0 = 1000)
{
    const uint32_t avant = d.coups();
    for (uint32_t t = 0; t < duree_ms; t += 10) {
        double e[3];
        f(t, e);
        d.mesure(t0 + t, static_cast<int32_t>(std::lround(e[0])), static_cast<int32_t>(std::lround(e[1])),
                 static_cast<int32_t>(std::lround(e[2])));
    }
    return d.coups() - avant;
}

// Bosse triangulaire de la norme : de 0 à « haut » mg en « monte » ms, puis retour en autant.
static double bosse(double t, double debut, double haut, double monte = 60.0)
{
    const double x = t - debut;
    if (x < 0 || x > 2 * monte) return 0.0;
    return x <= monte ? haut * x / monte : haut * (2 * monte - x) / monte;
}

static void essais_detecteur()
{
    j::Hasard h(99);
    // Montre immobile dans 6 orientations (gravité sur ±x, ±y, ±z), bruit de ±20 mg, 5 s chacune.
    const double orient[6][3] = {{1000, 0, 0}, {-1000, 0, 0}, {0, 1000, 0}, {0, -1000, 0}, {0, 0, 1000}, {0, 0, -1000}};
    for (int k = 0; k < 6; ++k) {
        j::DetecteurCoup d;
        const uint32_t n = coups(d, 5000, [&](uint32_t, double e[3]) {
            for (int i = 0; i < 3; ++i) e[i] = orient[k][i] + bruit(h, 20);
        });
        char texte[80];
        std::snprintf(texte, sizeof(texte), "montre immobile, orientation %d : aucun saut", k + 1);
        VERIFIER(n == 0, texte);
    }
    // Immobile avec un capteur un peu faux (norme 1080 mg) : aucun saut.
    {
        j::DetecteurCoup d;
        VERIFIER(coups(d, 5000, [&](uint32_t, double e[3]) { e[0] = 300; e[1] = 0; e[2] = 1037 + bruit(h, 20); }) == 0,
                 "immobile, norme de 1080 mg (capteur décalé) : aucun saut");
    }

    // Coup sec : norme de 1000 à 1800 mg en 60 ms (montre à plat), puis retour.
    {
        j::DetecteurCoup d;
        const uint32_t n = coups(d, 2000, [&](uint32_t t, double e[3]) {
            e[0] = bruit(h, 10); e[1] = bruit(h, 10); e[2] = 1000 + bosse(t, 1000, 800) + bruit(h, 10);
        });
        VERIFIER(n == 1, "coup sec (1000 → 1800 mg en 60 ms) : un saut");
        std::printf("  coup sec : pic vu %d mg au-dessus de 1 g (seuil %d)\n", d.pic_max_mg(), d.seuil_mg());
        VERIFIER(d.pic_max_mg() > 600 && d.pic_max_mg() <= 820, "pic maximal gardé (≈ 800 mg)");
        d.oublier_pic();
        VERIFIER(d.pic_max_mg() == 0, "pic maximal oublié sur demande");
    }
    // Même coup, montre tenue sur la tranche (gravité sur x) et poussée en biais.
    {
        j::DetecteurCoup d;
        const uint32_t n = coups(d, 2000, [&](uint32_t t, double e[3]) {
            const double b = bosse(t, 1000, 900);
            e[0] = 1000 + 0.6 * b + bruit(h, 10); e[1] = 0.8 * b + bruit(h, 10); e[2] = bruit(h, 10);
        });
        VERIFIER(n == 1, "coup sec, montre sur la tranche : un saut");
    }
    // Deux coups à 500 ms : deux sauts.
    {
        j::DetecteurCoup d;
        const uint32_t n = coups(d, 2500, [&](uint32_t t, double e[3]) {
            e[0] = bruit(h, 10); e[1] = bruit(h, 10); e[2] = 1000 + bosse(t, 1000, 800) + bosse(t, 1500, 800) + bruit(h, 10);
        });
        VERIFIER(n == 2, "deux coups à 500 ms : deux sauts");
    }
    // Deux pics à 150 ms (un coup qui rebondit) : un seul saut.
    {
        j::DetecteurCoup d;
        const uint32_t n = coups(d, 2500, [&](uint32_t t, double e[3]) {
            e[0] = bruit(h, 10); e[1] = bruit(h, 10); e[2] = 1000 + bosse(t, 1000, 800) + bosse(t, 1150, 800) + bruit(h, 10);
        });
        VERIFIER(n == 1, "deux pics à 150 ms : un seul saut");
    }
    // Un coup long (norme au-dessus du seuil 400 ms) : un seul saut.
    {
        j::DetecteurCoup d;
        const uint32_t n = coups(d, 2500, [&](uint32_t t, double e[3]) {
            e[0] = 0; e[1] = 0; e[2] = 1000 + ((t >= 1000 && t < 1400) ? 900 : 0) + bruit(h, 10);
        });
        VERIFIER(n == 1, "poussée longue (400 ms au-dessus du seuil) : un seul saut");
    }
    // Une mesure isolée folle (lecture ratée) : pas de saut.
    {
        j::DetecteurCoup d;
        const uint32_t n = coups(d, 2000, [&](uint32_t t, double e[3]) {
            e[0] = 0; e[1] = 0; e[2] = (t == 1000) ? 3900 : 1000 + bruit(h, 10);
        });
        VERIFIER(n == 0, "une seule mesure folle : pas de saut (médiane)");
    }
    // Marche : oscillation de ±200 mg à 2 Hz (bras qui balance, orientation qui bouge), 10 s.
    {
        j::DetecteurCoup d;
        const uint32_t n = coups(d, 10000, [&](uint32_t t, double e[3]) {
            const double s = t / 1000.0;
            const double a = 0.5 * std::sin(2 * M_PI * 1.0 * s);           // balancier de ±29°
            const double osc = 200 * std::sin(2 * M_PI * 2.0 * s);
            e[0] = (1000 + osc) * std::sin(a) + bruit(h, 15);
            e[1] = bruit(h, 15);
            e[2] = (1000 + osc) * std::cos(a) + bruit(h, 15);
        });
        VERIFIER(n == 0, "marche (±200 mg à 2 Hz) : aucun saut");
        std::printf("  marche : pic vu %d mg\n", d.pic_max_mg());
    }
    // Mouvement lent du bras : montre tournée de l'horizontale à la verticale en 1,5 s et retour,
    // avec une accélération douce de 200 mg.
    {
        j::DetecteurCoup d;
        const uint32_t n = coups(d, 6000, [&](uint32_t t, double e[3]) {
            const double s = t / 1000.0;
            const double a = (M_PI / 2) * 0.5 * (1 - std::cos(2 * M_PI * s / 3.0));
            const double pousse = 200 * std::sin(M_PI * s / 1.5);
            e[0] = bruit(h, 15);
            e[1] = (1000 + pousse) * std::sin(a) + bruit(h, 15);
            e[2] = (1000 + pousse) * std::cos(a) + bruit(h, 15);
        });
        VERIFIER(n == 0, "mouvement lent du bras : aucun saut");
    }
    // Réglage du seuil : borné de 150 à 3000 mg ; seuil haut = coup ignoré.
    {
        j::DetecteurCoup d;
        d.regler(50);
        VERIFIER(d.seuil_mg() == j::SEUIL_MIN_MG, "seuil borné à 150 mg");
        d.regler(5000);
        VERIFIER(d.seuil_mg() == j::SEUIL_MAX_MG, "seuil borné à 3000 mg");
        d.regler(1000);
        const uint32_t n = coups(d, 2000, [&](uint32_t t, double e[3]) {
            e[0] = 0; e[1] = 0; e[2] = 1000 + bosse(t, 1000, 800) + bruit(h, 10);
        });
        VERIFIER(n == 0, "seuil de 1000 mg : un coup de 800 mg ne fait pas sauter");
        d.regler(j::SEUIL_DEFAUT_MG);
        const uint32_t n2 = coups(d, 2000, [&](uint32_t t, double e[3]) {
            e[0] = 0; e[1] = 0; e[2] = 1000 + bosse(t, 1000, 800) + bruit(h, 10);
        }, 5000);
        VERIFIER(n2 == 1, "seuil remis à 500 mg : le même coup fait sauter");
    }
}

int main()
{
    essais_saut();
    essais_collisions();
    essais_fenetres();
    essais_partie();
    essais_detecteur();
    std::printf("Un petit bond (course à obstacles) : %d essais, %d échec(s)\n", s_essais, s_echecs);
    return s_echecs == 0 ? 0 : 1;
}
