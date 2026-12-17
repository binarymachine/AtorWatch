/*
 * Essais sur le Mac (sans la montre) du casse-briques (règles) et de la commande par
 * l'inclinaison du poignet.
 *   sh tests/test_casse_briques.sh
 * SPDX-License-Identifier: Apache-2.0
 */
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "../components/montre/casse_briques.hpp"
#include "../components/montre/inclinaison_jeu.hpp"

namespace b = montre::briques;
namespace inc = montre::inclinaison;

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

static constexpr float RAD = 0.01745329252f;

/* ===================== Inclinaison ===================== */

// Mesure (mg, repère de l'écran) pour une montre penchée de roulis_deg vers la droite (3 h plus bas)
// et tangage_deg (0 : à plat ; 60 : écran tourné vers le visage), norme g_mg.
static void mesure_pour(float roulis_deg, float tangage_deg, float g_mg, int32_t &x, int32_t &y, int32_t &z)
{
    const float r = roulis_deg * RAD, t = tangage_deg * RAD;
    x = static_cast<int32_t>(std::lround(-g_mg * std::sin(r)));
    const float reste = g_mg * std::cos(r);
    y = static_cast<int32_t>(std::lround(reste * std::sin(t)));
    z = static_cast<int32_t>(std::lround(reste * std::cos(t)));
}

// n mesures toutes les 10 ms à partir de t (ms), même position.
static uint32_t nourrir(inc::Inclinaison &i, uint32_t t, int n, float roulis, float tangage = 0.0f, float g = 1000.0f)
{
    for (int k = 0; k < n; ++k) {
        int32_t x, y, z;
        mesure_pour(roulis, tangage, g, x, y, z);
        i.mesure(t, x, y, z);
        t += 10;
    }
    return t;
}

// Bruit pseudo-aléatoire reproductible (−1 … +1).
static float bruit(uint32_t &etat)
{
    etat = etat * 1664525u + 1013904223u;
    return static_cast<float>((etat >> 8) & 0xFFFF) / 32767.5f - 1.0f;
}

static void essais_inclinaison()
{
    // Sens.
    VERIFIER(inc::angle_de(-500, 0, 866) > 29.0f && inc::angle_de(-500, 0, 866) < 31.0f, "3 h plus bas : angle positif (30°)");
    VERIFIER(inc::angle_de(500, 0, 866) < -29.0f, "3 h plus haut : angle négatif");
    VERIFIER(inc::angle_de(0, 0, 0) == 0.0f, "mesure nulle : 0");
    {
        int32_t x1, y1, z1, x2, y2, z2;
        mesure_pour(10.0f, 0.0f, 1000.0f, x1, y1, z1);
        mesure_pour(10.0f, 70.0f, 1000.0f, x2, y2, z2);
        VERIFIER(std::fabs(inc::angle_de(x1, y1, z1) - inc::angle_de(x2, y2, z2)) < 0.1f,
                 "même roulis à plat et écran tourné vers le visage : même angle");
    }

    // Commande pure : zone morte, proportion, saturation.
    VERIFIER(inc::commande_de(0.8f, 18.0f, 1.0f) == 0.0f, "zone morte : 0,8° donne 0");
    VERIFIER(inc::commande_de(-1.0f, 18.0f, 1.0f) == 0.0f, "zone morte : -1° donne 0");
    VERIFIER(inc::commande_de(1.5f, 18.0f, 1.0f) > 0.0f && inc::commande_de(1.5f, 18.0f, 1.0f) < 0.05f,
             "juste après la zone morte : petite commande, sans saut");
    VERIFIER(std::fabs(inc::commande_de(9.5f, 18.0f, 1.0f) - 0.5f) < 0.01f, "à mi-course : 0,5");
    VERIFIER(inc::commande_de(18.0f, 18.0f, 1.0f) == 1.0f, "à la course : 1");
    VERIFIER(inc::commande_de(25.0f, 18.0f, 1.0f) == 1.0f, "au-delà : saturée à 1");
    VERIFIER(inc::commande_de(-40.0f, 18.0f, 1.0f) == -1.0f, "au-delà à gauche : -1");
    {
        float avant = -2.0f;
        bool monotone = true;
        for (float e = -30.0f; e <= 30.0f; e += 0.25f) {
            const float c = inc::commande_de(e, 18.0f, 1.0f);
            if (c < avant - 1e-6f || c < -1.0f || c > 1.0f) monotone = false;
            avant = c;
        }
        VERIFIER(monotone, "commande croissante et bornée à ±1");
    }

    // Neutre pris à 0° et à 9° : même commande ensuite pour le même écart.
    for (float base : {0.0f, 9.0f, -7.0f}) {
        inc::Inclinaison i;
        i.regler(inc::Reglages());
        i.suivre_neutre();
        uint32_t t = nourrir(i, 0, 50, base, 40.0f);
        VERIFIER(i.commande() == 0.0f, "neutre qui suit : commande 0");
        VERIFIER(std::fabs(i.neutre() - base) < 0.1f, "neutre qui suit : égal à l'angle");
        i.figer_neutre();
        VERIFIER(std::fabs(i.neutre() - base) < 0.1f, "neutre figé à l'angle du poignet");
        t = nourrir(i, t, 50, base);
        VERIFIER(std::fabs(i.commande()) < 1e-4f, "au neutre : commande 0 (quel que soit l'angle de départ)");
        t = nourrir(i, t, 50, base + 9.0f);
        const float attendu = (9.0f - 1.0f) / (18.0f - 1.0f);
        char texte[96];
        std::snprintf(texte, sizeof(texte), "neutre %+.0f° puis 9° à droite : commande %.3f (attendu %.3f)", base,
                      i.commande(), attendu);
        VERIFIER(std::fabs(i.commande() - attendu) < 0.01f, texte);
        t = nourrir(i, t, 50, base - 9.0f);
        VERIFIER(std::fabs(i.commande() + attendu) < 0.01f, "9° à gauche : commande opposée");
        t = nourrir(i, t, 50, base + 30.0f);
        VERIFIER(i.commande() == 1.0f, "30° à droite : saturée");
        t = nourrir(i, t, 50, base + 0.5f);
        VERIFIER(i.commande() == 0.0f, "0,5° du neutre : zone morte");
    }

    // Nouvelle vie : le neutre est repris.
    {
        inc::Inclinaison i;
        i.suivre_neutre();
        uint32_t t = nourrir(i, 0, 30, 0.0f);
        i.figer_neutre();
        t = nourrir(i, t, 30, 12.0f);
        VERIFIER(i.commande() > 0.5f, "penché de 12° : commande forte");
        i.suivre_neutre();
        t = nourrir(i, t, 30, 12.0f);
        i.figer_neutre();
        t = nourrir(i, t, 30, 12.0f);
        VERIFIER(std::fabs(i.commande()) < 1e-4f, "neutre repris à 12° : commande 0");
    }

    // Lissage : réponse en moins de 0,25 s, mais pas instantanée.
    {
        inc::Inclinaison i;
        i.suivre_neutre();
        uint32_t t = nourrir(i, 0, 50, 0.0f);
        i.figer_neutre();
        t = nourrir(i, t, 3, 10.0f);
        VERIFIER(i.angle() > 1.0f && i.angle() < 9.0f, "après 30 ms : en route, pas encore arrivé (lissé)");
        int k = 3;
        while (i.angle() < 9.0f && k < 100) {
            t = nourrir(i, t, 1, 10.0f);
            ++k;
        }
        char texte[96];
        std::snprintf(texte, sizeof(texte), "90 %% d'un saut de 10° en %d ms (moins de 250 ms)", k * 10);
        VERIFIER(k * 10 < 250, texte);
    }

    // Bruit de ±3 mg réduit.
    {
        inc::Inclinaison i;
        i.suivre_neutre();
        uint32_t t = 0, graine = 12345;
        double s_brut = 0, s2_brut = 0, s_lisse = 0, s2_lisse = 0;
        int n = 0;
        for (int k = 0; k < 600; ++k, t += 10) {
            int32_t x, y, z;
            mesure_pour(5.0f, 30.0f, 1000.0f, x, y, z);
            x += static_cast<int32_t>(std::lround(3.0f * bruit(graine)));
            y += static_cast<int32_t>(std::lround(3.0f * bruit(graine)));
            z += static_cast<int32_t>(std::lround(3.0f * bruit(graine)));
            i.mesure(t, x, y, z);
            if (k >= 100) {
                s_brut += i.angle_brut();
                s2_brut += i.angle_brut() * i.angle_brut();
                s_lisse += i.angle();
                s2_lisse += i.angle() * i.angle();
                ++n;
            }
        }
        const double e_brut = std::sqrt(s2_brut / n - (s_brut / n) * (s_brut / n));
        const double e_lisse = std::sqrt(s2_lisse / n - (s_lisse / n) * (s_lisse / n));
        char texte[128];
        std::snprintf(texte, sizeof(texte), "bruit ±3 mg : écart type %.3f° brut, %.3f° lissé (au moins 2 fois moins)", e_brut, e_lisse);
        VERIFIER(e_lisse < e_brut / 2.0, texte);
        VERIFIER(std::fabs(s_lisse / n - 5.0) < 0.1, "bruit : moyenne juste (5°)");
    }

    // Inversion.
    {
        inc::Inclinaison i;
        inc::Reglages r;
        r.inverse = true;
        i.regler(r);
        i.suivre_neutre();
        uint32_t t = nourrir(i, 0, 30, 0.0f);
        i.figer_neutre();
        t = nourrir(i, t, 50, 9.0f);
        VERIFIER(i.commande() < -0.4f, "inversé : penché à droite = commande à gauche");
        i.definir_inverse(false);
        VERIFIER(i.commande() > 0.4f, "inversion retirée : à droite");
        (void)t;
    }

    // Course réglable et bornée.
    {
        inc::Inclinaison i;
        i.definir_course(100.0f);
        VERIFIER(i.reglages().course_deg == inc::COURSE_MAX_DEG, "course bornée en haut");
        i.definir_course(1.0f);
        VERIFIER(i.reglages().course_deg == inc::COURSE_MIN_DEG, "course bornée en bas");
        i.definir_course(10.0f);
        i.suivre_neutre();
        uint32_t t = nourrir(i, 0, 30, 3.0f);
        i.figer_neutre();
        t = nourrir(i, t, 50, 13.0f);
        VERIFIER(i.commande() == 1.0f, "course de 10° : 10° d'écart donnent 1");
        (void)t;
    }

    // Mesure invalide ignorée.
    {
        inc::Inclinaison i;
        i.suivre_neutre();
        uint32_t t = nourrir(i, 0, 30, 0.0f);
        i.figer_neutre();
        t = nourrir(i, t, 30, 6.0f);
        const float avant = i.angle();
        const uint32_t inv = i.invalides();
        int32_t x, y, z;
        mesure_pour(40.0f, 0.0f, 2000.0f, x, y, z);   // secousse : 2 g
        VERIFIER(!i.mesure(t, x, y, z), "secousse de 2 g : mesure refusée");
        mesure_pour(-40.0f, 0.0f, 300.0f, x, y, z);   // 0,3 g
        VERIFIER(!i.mesure(t + 10, x, y, z), "0,3 g : mesure refusée");
        VERIFIER(i.angle() == avant, "mesure invalide : angle inchangé");
        VERIFIER(i.invalides() == inv + 2, "mesures invalides comptées");
        VERIFIER(i.mesure(t + 20, 0, 0, 1052), "norme de 1 052 mg (montre essayée, à plat) : acceptée");
    }

    // Neutre figé : pris 150 ms avant (le coup de poignet n'y entre pas).
    {
        inc::Inclinaison i;
        i.suivre_neutre();
        uint32_t t = nourrir(i, 0, 50, 4.0f);
        t = nourrir(i, t, 5, 20.0f);      // 50 ms de coup de poignet (mesures valides)
        i.figer_neutre();
        char texte[96];
        std::snprintf(texte, sizeof(texte), "neutre figé = angle d'avant le coup (%.2f°, attendu 4°)", i.neutre());
        VERIFIER(std::fabs(i.neutre() - 4.0f) < 0.3f, texte);
        (void)t;
    }

    // Figé avant toute mesure : pris à la première mesure valide.
    {
        inc::Inclinaison i;
        i.figer_neutre();
        VERIFIER(i.commande() == 0.0f && !i.pret(), "sans mesure : commande 0");
        uint32_t t = nourrir(i, 0, 1, 7.0f);
        VERIFIER(std::fabs(i.neutre() - 7.0f) < 0.1f, "neutre pris à la première mesure");
        t = nourrir(i, t, 50, 7.0f);
        VERIFIER(std::fabs(i.commande()) < 1e-4f, "puis commande 0 au neutre");
    }

    // Trou de mesures : recalé d'un coup.
    {
        inc::Inclinaison i;
        uint32_t t = nourrir(i, 0, 30, 0.0f);
        t = nourrir(i, t + 500, 1, 15.0f);
        VERIFIER(std::fabs(i.angle() - 15.0f) < 0.1f, "après 0,5 s sans mesure : recalé");
        i.remettre_a_zero();
        VERIFIER(!i.pret() && i.neutre_suit(), "remise à zéro : plus prêt, le neutre suit");
    }
}

/* ===================== Casse-briques ===================== */

static b::Partie partie_vide(int niveau = 1)
{
    b::Partie p;
    p.initialiser(b::Params(), 7);
    p.charger_niveau(niveau);
    p.vider_briques();
    return p;
}

// Le temps passe par tours de 50 ms (avancer borne un tour à 0,25 s).
static void attendre(b::Partie &p, float s)
{
    for (float t = 0.0f; t < s; t += 0.05f) p.avancer(0.05f);
}

static float angle_horizontal(const b::Partie &p)
{
    return std::atan2(std::fabs(p.balle_vy()), std::fabs(p.balle_vx())) / RAD;
}

static void essais_murs()
{
    const b::Params q;
    {
        b::Partie p = partie_vide();
        p.poser_raquette(200);
        p.poser_balle(q.gauche + 20, 300, -200, -100);
        for (int k = 0; k < 10; ++k) p.avancer(0.01f);
        VERIFIER(p.balle_vx() > 0.0f, "mur gauche : renvoyée vers la droite");
        VERIFIER(p.balle_vy() < 0.0f, "mur gauche : continue de monter");
        VERIFIER(p.balle_x() >= q.gauche + q.balle_r, "mur gauche : reste dans le terrain");
    }
    {
        b::Partie p = partie_vide();
        p.poser_balle(q.droite - 20, 300, 200, -100);
        for (int k = 0; k < 10; ++k) p.avancer(0.01f);
        VERIFIER(p.balle_vx() < 0.0f, "mur droit : renvoyée vers la gauche");
        VERIFIER(p.balle_x() <= q.droite - q.balle_r, "mur droit : reste dans le terrain");
    }
    {
        b::Partie p = partie_vide();
        p.poser_balle(200, q.haut + 20, 80, -200);
        for (int k = 0; k < 10; ++k) p.avancer(0.01f);
        VERIFIER(p.balle_vy() > 0.0f, "plafond : renvoyée vers le bas");
        VERIFIER(p.balle_vx() > 0.0f, "plafond : garde son sens horizontal");
        VERIFIER(p.dernier_contact() == b::Contact::PLAFOND || p.balle_y() > q.haut + q.balle_r, "plafond touché");
    }
}

static void essais_raquette()
{
    const b::Params q;
    const float v = 240.0f;
    float angles[5];
    const float decalages[5] = {-40.0f, -20.0f, 0.0f, 20.0f, 40.0f};
    for (int k = 0; k < 5; ++k) {
        b::Partie p = partie_vide();
        p.poser_raquette(200);
        p.poser_balle(200 + decalages[k], q.raquette_y - 30, 0.0f, v);
        p.avancer(0.2f);
        VERIFIER(p.balle_vy() < 0.0f, "raquette : la balle remonte");
        VERIFIER(p.dernier_contact() == b::Contact::RAQUETTE || p.rebonds_raquette() == 1, "raquette touchée");
        VERIFIER(p.balle_y() < q.raquette_y, "raquette : la balle reste au-dessus");
        angles[k] = std::atan2(p.balle_vx(), -p.balle_vy()) / RAD;   // depuis la verticale, > 0 : à droite
        const float vit = std::hypot(p.balle_vx(), p.balle_vy());
        VERIFIER(std::fabs(vit - v) < 0.5f, "raquette : vitesse du niveau gardée");
    }
    VERIFIER(angles[0] < angles[1] && angles[1] < angles[3] && angles[3] < angles[4],
             "raquette : plus on touche loin du centre, plus la balle part de biais");
    VERIFIER(angles[0] < -30.0f && angles[4] > 30.0f, "raquette : bord gauche vers la gauche, bord droit vers la droite");
    VERIFIER(std::fabs(angles[2]) >= q.angle_min_vertical_deg - 0.01f && std::fabs(angles[2]) < 15.0f,
             "raquette : au centre, presque verticale mais pas tout à fait (12°)");
    VERIFIER(std::fabs(angles[4]) <= q.angle_raquette_max_deg + 0.01f, "raquette : jamais plus de 60° de la verticale");
    {
        // Balle qui arrive de biais au centre : sens gardé pour le petit angle.
        b::Partie p = partie_vide();
        p.poser_raquette(200);
        p.poser_balle(195, q.raquette_y - 30, -120, 200);
        p.avancer(0.2f);
        VERIFIER(p.balle_vy() < 0.0f, "raquette, de biais : remonte");
    }
    {
        // Côté de la raquette : la balle est déjà trop bas, renvoyée sur le côté.
        b::Partie p = partie_vide();
        p.poser_raquette(200);
        p.poser_balle(200 - 38 - 10, q.raquette_y + 6, 220, 100);
        p.avancer(0.05f);
        VERIFIER(p.balle_vx() < 0.0f && p.dernier_contact() == b::Contact::RAQUETTE_COTE,
                 "côté de la raquette : renvoyée vers l'extérieur");
    }
    {
        // Raquette : vitesse maximale et bornes.
        b::Partie p = partie_vide();
        p.poser_raquette(205);
        p.viser_commande(1.0f);
        p.avancer(0.1f);
        VERIFIER(p.raquette_x() - 205 <= q.raquette_vitesse_max * 0.1f + 0.01f && p.raquette_x() > 205 + 80,
                 "raquette : avance vers la cible à 900 px/s au plus");
        for (int k = 0; k < 20; ++k) p.avancer(0.03f);
        VERIFIER(std::fabs(p.raquette_x() - p.raquette_max()) < 0.01f, "commande +1 : raquette tout à droite");
        VERIFIER(p.raquette_x() + q.raquette_l / 2 <= q.droite + 0.01f, "raquette dans le terrain");
        p.viser_commande(-5.0f);
        for (int k = 0; k < 30; ++k) p.avancer(0.03f);
        VERIFIER(std::fabs(p.raquette_x() - p.raquette_min()) < 0.01f, "commande -5 : bornée tout à gauche");
        p.viser_commande(0.0f);
        for (int k = 0; k < 30; ++k) p.avancer(0.03f);
        VERIFIER(std::fabs(p.raquette_x() - (q.gauche + q.droite) / 2) < 0.01f, "commande 0 : au milieu");
        p.viser_x(1000);
        for (int k = 0; k < 30; ++k) p.avancer(0.03f);
        VERIFIER(std::fabs(p.raquette_x() - p.raquette_max()) < 0.01f, "doigt hors du terrain : borné");
    }
}

static void essais_briques_cotes()
{
    const b::Params q;
    // Brique en colonne 3, rangée 2.
    const int c = 3, r = 2, idx = r * b::COLONNES + c;
    {
        b::Partie p = partie_vide();
        p.poser_brique(c, r);
        const float x = p.brique_x(c) + q.brique_l / 2, y = p.brique_y(r) + q.brique_h + 30;
        p.poser_balle(x, y, 60, -230);
        for (int k = 0; k < 20 && p.brique(idx).vivante; ++k) p.avancer(0.01f);
        VERIFIER(!p.brique(idx).vivante, "brique par dessous : cassée");
        VERIFIER(p.dernier_contact() == b::Contact::BRIQUE_FACE, "brique par dessous : face");
        VERIFIER(p.balle_vy() > 0.0f, "brique par dessous : redescend");
        VERIFIER(p.balle_vx() > 0.0f, "brique par dessous : garde son sens horizontal");
        VERIFIER(p.balle_y() >= p.brique_y(r) + q.brique_h + q.balle_r - 0.01f, "brique par dessous : sortie sous la brique");
        VERIFIER(p.score() == q.points_rangee_bas + q.points_par_rangee * (b::RANGEES - 1 - r) + q.bonus_niveau, "points de la rangée et bonus du niveau");
        VERIFIER(p.etat() == b::Etat::NIVEAU_FINI, "dernière brique : niveau fini");
    }
    {
        b::Partie p = partie_vide();
        p.poser_brique(c, r);
        p.poser_brique(0, 5);   // une autre, pour que le niveau continue
        const float x = p.brique_x(c) + q.brique_l / 2, y = p.brique_y(r) - 30;
        p.poser_balle(x, y, -60, 230);
        for (int k = 0; k < 20 && p.brique(idx).vivante; ++k) p.avancer(0.01f);
        VERIFIER(!p.brique(idx).vivante, "brique par dessus : cassée");
        VERIFIER(p.balle_vy() < 0.0f, "brique par dessus : remonte");
        VERIFIER(p.etat() == b::Etat::EN_JEU, "il reste une brique : on continue");
    }
    {
        b::Partie p = partie_vide();
        p.poser_brique(c, r);
        const float x = p.brique_x(c) - 30, y = p.brique_y(r) + q.brique_h / 2;
        p.poser_balle(x, y, 230, -60);
        for (int k = 0; k < 20 && p.brique(idx).vivante; ++k) p.avancer(0.01f);
        VERIFIER(!p.brique(idx).vivante, "brique par la gauche : cassée");
        VERIFIER(p.dernier_contact() == b::Contact::BRIQUE_COTE, "brique par la gauche : côté");
        VERIFIER(p.balle_vx() < 0.0f, "brique par la gauche : repart à gauche");
        VERIFIER(p.balle_vy() < 0.0f, "brique par la gauche : garde son sens vertical");
    }
    {
        b::Partie p = partie_vide();
        p.poser_brique(c, r);
        const float x = p.brique_x(c) + q.brique_l + 30, y = p.brique_y(r) + q.brique_h / 2;
        p.poser_balle(x, y, -230, 60);
        for (int k = 0; k < 20 && p.brique(idx).vivante; ++k) p.avancer(0.01f);
        VERIFIER(!p.brique(idx).vivante, "brique par la droite : cassée");
        VERIFIER(p.dernier_contact() == b::Contact::BRIQUE_COTE, "brique par la droite : côté");
        VERIFIER(p.balle_vx() > 0.0f, "brique par la droite : repart à droite");
    }
    {
        // Coin bas gauche, en diagonale (45°) : la balle repart d'où elle vient.
        b::Partie p = partie_vide();
        p.poser_brique(c, r);
        const float cx = p.brique_x(c), cy = p.brique_y(r) + q.brique_h;
        const float d = 30.0f;
        p.poser_balle(cx - d, cy + d, 170, -170);
        for (int k = 0; k < 30 && p.brique(idx).vivante; ++k) p.avancer(0.01f);
        VERIFIER(!p.brique(idx).vivante, "coin : cassée");
        VERIFIER(p.dernier_contact() == b::Contact::BRIQUE_COIN, "coin : vu comme un coin");
        VERIFIER(p.balle_vx() < 0.0f && p.balle_vy() > 0.0f, "coin en diagonale : repart en arrière");
    }
    {
        // Coin haut droit, en biais.
        b::Partie p = partie_vide();
        p.poser_brique(c, r);
        const float cx = p.brique_x(c) + q.brique_l, cy = p.brique_y(r);
        p.poser_balle(cx + 25, cy - 18, -200, 120);
        for (int k = 0; k < 30 && p.brique(idx).vivante; ++k) p.avancer(0.01f);
        VERIFIER(!p.brique(idx).vivante, "coin haut droit : cassée");
        VERIFIER(p.balle_vx() > 0.0f || p.balle_vy() < 0.0f, "coin haut droit : renvoyée vers l'extérieur");
    }
    {
        // Deux briques côte à côte touchées sous la jointure : un seul rebond (pas de double retournement).
        b::Partie p = partie_vide();
        p.poser_brique(2, 3);
        p.poser_brique(3, 3);
        p.poser_brique(0, 0);
        const float x = p.brique_x(3) - q.ecart_x / 2, y = p.brique_y(3) + q.brique_h + 25;
        p.poser_balle(x, y, 100, -230);
        const int avant = p.briques_restantes();
        for (int k = 0; k < 20 && p.briques_restantes() == avant; ++k) p.avancer(0.01f);
        VERIFIER(p.briques_restantes() == avant - 1, "jointure : une brique cassée");
        VERIFIER(p.balle_vy() > 0.0f, "jointure : la balle redescend");
    }
}

static void essais_traversee()
{
    const b::Params q;
    for (float dt : {0.033f, 0.1f}) {
        // Brique : balle à la vitesse maximale, la brique au milieu d'un tour.
        for (int essai = 0; essai < 20; ++essai) {
            b::Partie p = partie_vide(12);
            VERIFIER(p.vitesse() == q.vitesse_max, "niveau 12 : vitesse maximale");
            const int c = essai % b::COLONNES, r = 2, idx = r * b::COLONNES + c;
            p.poser_brique(c, r);
            p.poser_brique((c + 3) % b::COLONNES, 0);   // pour que le niveau continue (jamais touchée ici)
            p.poser_raquette(q.gauche + 40);
            const float a = (12.0f + 3.0f * (essai % 7)) * RAD;   // depuis la verticale
            const float vx = q.vitesse_max * std::sin(a) * ((essai & 1) ? 1.0f : -1.0f);
            const float vy = -q.vitesse_max * std::cos(a);
            const float bx = p.brique_x(c) + q.brique_l / 2, by_cible = p.brique_y(r) + q.brique_h;
            // Départ choisi pour que la balle atteigne la brique à 40 % du tour.
            const float t_arrivee = dt * (1.0f + 0.4f);
            const float x0 = bx - vx * t_arrivee, y0 = by_cible + q.balle_r - vy * t_arrivee;
            if (x0 < q.gauche + 10 || x0 > q.droite - 10) continue;
            p.poser_balle(x0, y0, vx, vy);
            p.avancer(dt);
            p.avancer(dt);
            p.avancer(dt);
            VERIFIER(!p.brique(idx).vivante, "vitesse maximale : la brique est touchée");
            VERIFIER(p.balle_vy() > 0.0f, "vitesse maximale : la balle repart vers le bas");
            VERIFIER(p.balle_y() > p.brique_y(r) + q.brique_h, "vitesse maximale : la balle n'a pas traversé");
        }
        // Raquette : à la vitesse maximale, à 20 px au-dessus, un tour entier.
        for (float dx : {-35.0f, 0.0f, 30.0f}) {
            b::Partie p = partie_vide(12);
            p.poser_brique(0, 0);
            p.poser_raquette(200);
            p.poser_balle(200 + dx, q.raquette_y - q.balle_r - 8, 0.3f * q.vitesse_max, 0.95f * q.vitesse_max);
            p.avancer(dt);
            char texte[96];
            std::snprintf(texte, sizeof(texte), "raquette à la vitesse maximale, tour de %.0f ms : renvoyée", dt * 1000);
            VERIFIER(p.balle_vy() < 0.0f && p.vies() == q.vies && p.balle_y() < q.raquette_y, texte);
        }
        // Raquette qui va vite vers la balle : pas traversée non plus.
        {
            b::Partie p = partie_vide(12);
            p.poser_brique(0, 0);
            p.poser_raquette(100);
            p.viser_x(250);
            p.poser_balle(160, q.raquette_y - q.balle_r - 3, 0.0f, 0.0f);
            p.poser_balle(160, q.raquette_y - q.balle_r - 3, 120.0f, q.vitesse_max * 0.9f);
            p.avancer(dt);
            VERIFIER(p.vies() == q.vies, "raquette rapide sous la balle : pas de balle perdue");
        }
    }
}

static void essais_vies()
{
    const b::Params q;
    b::Partie p;
    p.initialiser(q, 3);
    VERIFIER(p.etat() == b::Etat::PRET && p.vies() == 3 && p.niveau() == 1, "départ : prêt, 3 vies, niveau 1");
    VERIFIER(p.briques_restantes() == b::briques_disposition(0), "niveau 1 : toutes les briques");
    p.viser_commande(0.5f);
    p.avancer(0.2f);
    VERIFIER(std::fabs(p.balle_x() - p.raquette_x()) < 0.01f, "prêt : la balle suit la raquette");
    VERIFIER(p.balle_y() < q.raquette_y, "prêt : posée dessus");
    VERIFIER(p.lancer(), "premier lancer : tout de suite");
    VERIFIER(p.etat() == b::Etat::EN_JEU && p.balle_vy() < 0.0f, "la balle part vers le haut");
    for (int vie = 3; vie >= 1; --vie) {
        // Balle posée juste au-dessus du bas, loin de la raquette.
        p.poser_raquette(p.raquette_max());
        p.viser_x(p.raquette_max());
        p.poser_balle(q.gauche + 20, q.bas - 20, 0.0f, 300.0f);
        p.poser_balle(q.gauche + 20, q.bas - 20, -100.0f, 300.0f);
        p.avancer(0.1f);
        VERIFIER(p.vies() == vie - 1, "balle perdue : une vie de moins");
        if (vie > 1) {
            VERIFIER(p.etat() == b::Etat::PRET, "vie perdue : balle reposée sur la raquette");
            VERIFIER(!p.lancer(), "juste après : lancer ignoré (pause)");
            attendre(p, 0.7f);
            VERIFIER(p.lancer(), "après la pause : lancer pris");
        }
    }
    VERIFIER(p.etat() == b::Etat::FIN, "trois balles perdues : fin");
    const uint32_t score = p.score();
    VERIFIER(p.record() == score && p.prendre_record_battu() == (score > 0), "record mis à jour à la fin");
    VERIFIER(!p.lancer(), "fin : lancer ignoré pendant la pause");
    attendre(p, 1.1f);
    VERIFIER(p.lancer(), "fin, après la pause : nouvelle partie");
    VERIFIER(p.etat() == b::Etat::PRET && p.vies() == 3 && p.score() == 0 && p.niveau() == 1, "nouvelle partie : tout remis");
    VERIFIER(!p.lancer(), "nouvelle partie : pas lancée par le même geste");
}

static void essais_niveaux()
{
    const b::Params q;
    for (int n = 0; n < b::NB_DISPOSITIONS; ++n) {
        const char *const *d = b::disposition(n);
        bool ok = true;
        for (int r = 0; r < b::RANGEES; ++r) {
            if (std::strlen(d[r]) != static_cast<size_t>(b::COLONNES)) ok = false;
        }
        VERIFIER(ok, "disposition : 6 rangées de 7");
        VERIFIER(b::briques_disposition(n) >= 15, "disposition : au moins 15 briques");
    }
    VERIFIER(b::NB_DISPOSITIONS >= 4, "au moins 4 dispositions");
    b::Partie p;
    p.initialiser(q, 5);
    const float v1 = p.vitesse();
    p.lancer();
    p.vider_briques();
    p.poser_brique(3, 4);
    const uint32_t avant = p.score();
    p.poser_balle(p.brique_x(3) + 20, p.brique_y(4) + q.brique_h + 20, 0.0f, -230.0f);
    p.poser_balle(p.brique_x(3) + 20, p.brique_y(4) + q.brique_h + 20, 50.0f, -230.0f);
    for (int k = 0; k < 20 && p.etat() == b::Etat::EN_JEU; ++k) p.avancer(0.01f);
    VERIFIER(p.etat() == b::Etat::NIVEAU_FINI, "plus de briques : niveau fini");
    VERIFIER(p.score() == avant + 15 + q.bonus_niveau, "niveau fini : points de la brique et bonus");
    attendre(p, 1.0f);
    VERIFIER(p.etat() == b::Etat::NIVEAU_FINI, "pause du niveau fini");
    attendre(p, 0.6f);
    VERIFIER(p.etat() == b::Etat::PRET && p.niveau() == 2, "puis niveau 2, balle posée");
    VERIFIER(p.briques_restantes() == b::briques_disposition(1), "niveau 2 : sa disposition");
    VERIFIER(p.vitesse() > v1, "niveau 2 : balle plus rapide");
    VERIFIER(p.vies() == 3, "niveau 2 : vies gardées");
    float avant_v = 0.0f;
    bool croissant = true;
    for (int n = 1; n <= 15; ++n) {
        p.charger_niveau(n);
        if (p.vitesse() < avant_v || p.vitesse() > q.vitesse_max) croissant = false;
        avant_v = p.vitesse();
    }
    VERIFIER(croissant, "vitesse croissante d'un niveau à l'autre, jamais au-dessus du plafond");
    p.charger_niveau(7);
    VERIFIER(p.vitesse() == q.vitesse_max, "plafond atteint au niveau 7");
    p.charger_niveau(30);
    VERIFIER(p.vitesse() == q.vitesse_max, "plafond gardé au niveau 30");
    p.charger_niveau(6);
    VERIFIER(p.briques_restantes() == b::briques_disposition(0), "niveau 6 : retour à la première disposition");
}

// Partie jouée par la démonstration pendant duree_s ; vérifie l'angle à chaque tour.
struct Bilan {
    int niveau_max = 1;
    bool fin = false;
    float t_niveau2 = -1.0f;
    bool angle_ok = true;
    bool vitesse_ok = true;
    uint32_t score = 0;
    float x = 0, y = 0;
    uint32_t briques = 0;
};

static Bilan jouer_demo(uint32_t graine, float duree_s, float dt)
{
    const b::Params q;
    b::Partie p;
    p.initialiser(q, graine);
    Bilan bl;
    for (float t = 0.0f; t < duree_s; t += dt) {
        if (p.etat() == b::Etat::PRET || p.etat() == b::Etat::FIN) p.lancer();
        p.viser_x(b::cible_demo(p));
        p.avancer(dt);
        if (p.etat() == b::Etat::EN_JEU) {
            const float a = angle_horizontal(p);
            if (a < q.angle_min_horizontal_deg - 0.01f || a > 90.0f - q.angle_min_vertical_deg + 0.01f) bl.angle_ok = false;
            if (std::fabs(std::hypot(p.balle_vx(), p.balle_vy()) - p.vitesse()) > 0.5f) bl.vitesse_ok = false;
        }
        if (p.niveau() >= 2 && bl.t_niveau2 < 0.0f) bl.t_niveau2 = t;
        if (p.niveau() > bl.niveau_max) bl.niveau_max = p.niveau();
        if (p.etat() == b::Etat::FIN) bl.fin = true;
    }
    bl.score = p.score();
    bl.x = p.balle_x();
    bl.y = p.balle_y();
    bl.briques = p.briques_cassees();
    return bl;
}

static void essais_demo_et_hasard()
{
    for (float dt : {0.033f, 0.1f}) {
        for (uint32_t graine : {1u, 2u, 99u}) {
            const Bilan bl = jouer_demo(graine, 150.0f, dt);
            char texte[160];
            std::snprintf(texte, sizeof(texte), "démonstration (graine %u, tours de %.0f ms) : niveau 1 fini en %.1f s, niveau %d atteint, score %u",
                          graine, dt * 1000, bl.t_niveau2, bl.niveau_max, bl.score);
            VERIFIER(bl.niveau_max >= 2, texte);
            std::printf("  %s%s\n", texte, bl.fin ? " (partie finie)" : "");
            VERIFIER(!bl.fin, "démonstration : tient 150 s sans perdre la partie");
            VERIFIER(bl.angle_ok, "jamais trop plat (22°) ni trop vertical (12°)");
            VERIFIER(bl.vitesse_ok, "vitesse de la balle toujours celle du niveau");
        }
    }
    const Bilan a = jouer_demo(42, 30.0f, 0.033f), c = jouer_demo(42, 30.0f, 0.033f), d = jouer_demo(43, 30.0f, 0.033f);
    VERIFIER(a.score == c.score && a.x == c.x && a.y == c.y && a.briques == c.briques, "même graine : même partie");
    VERIFIER(a.x != d.x || a.y != d.y || a.score != d.score, "autre graine : autre partie");
}

// Le joueur ne bouge pas (raquette au milieu) : la balle finit perdue, jamais coincée sans fin.
static void essais_sans_joueur()
{
    const b::Params q;
    b::Partie p;
    p.initialiser(q, 11);
    p.viser_commande(0.0f);
    float t = 0.0f;
    for (; t < 600.0f && p.etat() != b::Etat::FIN; t += 0.033f) {
        if (p.etat() == b::Etat::PRET) p.lancer();
        p.avancer(0.033f);
    }
    VERIFIER(p.etat() == b::Etat::FIN, "sans joueur : la partie finit (pas de balle coincée sans fin)");
}

int main()
{
    essais_inclinaison();
    essais_murs();
    essais_raquette();
    essais_briques_cotes();
    essais_traversee();
    essais_vies();
    essais_niveaux();
    essais_demo_et_hasard();
    essais_sans_joueur();
    std::printf("Casse-briques : %d essais, %d bons, %d échecs\n", s_essais, s_essais - s_echecs, s_echecs);
    return s_echecs == 0 ? 0 : 1;
}
