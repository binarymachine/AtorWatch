/*
 * Essais sur le Mac (sans la montre) du jeu « Course » (règles : course_auto.cpp).
 *   sh tests/test_course_auto.sh
 * SPDX-License-Identifier: Apache-2.0
 */
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "../components/montre/course_auto.hpp"

namespace c = montre::course;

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

static bool proche(float a, float b, float tol)
{
    return std::fabs(a - b) <= tol;
}

static c::Params params_sans_trafic()
{
    c::Params p;
    p.generer = false;
    return p;
}

/* ===================== Géométrie, Clio ===================== */

static void essais_geometrie()
{
    c::Partie j;
    j.initialiser(c::Params{}, 1);
    VERIFIER(proche(j.largeur_voie(), 100.0f, 0.01f), "voies de 100 px");
    VERIFIER(proche(j.centre_voie(0), 105.0f, 0.01f) && proche(j.centre_voie(1), 205.0f, 0.01f) &&
             proche(j.centre_voie(2), 305.0f, 0.01f), "centres des voies à 105, 205 et 305");
    VERIFIER(proche(j.x_min(), 91.0f, 0.01f) && proche(j.x_max(), 319.0f, 0.01f), "Clio de 91 à 319 (caisse dans la route)");
    VERIFIER(j.voie_de(60.0f) == 0 && j.voie_de(154.0f) == 0 && j.voie_de(156.0f) == 1 && j.voie_de(350.0f) == 2 &&
             j.voie_de(-50.0f) == 0 && j.voie_de(900.0f) == 2, "voie d'une position");
    VERIFIER(j.etat() == c::Etat::PRET, "prêt au départ");
    VERIFIER(proche(j.joueur_x(), 205.0f, 0.01f), "Clio au milieu au départ");
    VERIFIER(proche(j.vitesse_kmh(), 80.0f, 0.01f), "80 km/h au départ");
    VERIFIER(j.voitures_actives() == 0 && j.score() == 0, "aucune voiture, score 0");
}

static void essais_laterale()
{
    c::Partie j;
    j.initialiser(params_sans_trafic(), 1);
    // Prêt : rien ne bouge, même si la commande est à fond.
    j.viser_commande(1.0f);
    j.avancer(1.0f);
    VERIFIER(proche(j.joueur_x(), 205.0f, 0.01f), "prêt : la Clio ne bouge pas");
    VERIFIER(j.lancer(), "départ pris");
    VERIFIER(j.etat() == c::Etat::EN_JEU, "en jeu après le départ");
    VERIFIER(!j.lancer(), "départ ignoré en jeu");

    // Commande à fond à droite : vitesse latérale maximale (520 px/s) puis bord droit.
    j.viser_commande(1.0f);
    VERIFIER(proche(j.joueur_cible(), 319.0f, 0.01f), "commande +1 : cible au bord droit");
    j.avancer(0.1f);
    VERIFIER(proche(j.joueur_x(), 257.0f, 0.6f), "0,1 s à fond : 52 px (vitesse latérale maximale)");
    VERIFIER(j.virage() == 1, "va à droite : image « tourne à droite »");
    VERIFIER(j.joueur_vx() > 400.0f, "vitesse latérale lissée proche de 520 px/s");
    j.avancer(1.0f);
    VERIFIER(proche(j.joueur_x(), 319.0f, 0.01f), "bord droit atteint");
    VERIFIER(j.virage() == 0, "arrêtée : tout droit");
    VERIFIER(j.etat() == c::Etat::EN_JEU, "toucher le bord n'est pas un accident");
    j.viser_x(1000.0f);
    j.avancer(0.5f);
    VERIFIER(proche(j.joueur_x(), 319.0f, 0.01f), "bloquée au bord droit");

    j.viser_commande(-1.0f);
    VERIFIER(proche(j.joueur_cible(), 91.0f, 0.01f), "commande -1 : cible au bord gauche");
    j.avancer(0.05f);
    VERIFIER(j.virage() == -1, "va à gauche : image « tourne à gauche »");
    j.avancer(1.0f);
    VERIFIER(proche(j.joueur_x(), 91.0f, 0.01f), "bord gauche atteint en moins de 0,5 s");
    j.viser_x(-500.0f);
    j.avancer(0.5f);
    VERIFIER(proche(j.joueur_x(), 91.0f, 0.01f) && j.etat() == c::Etat::EN_JEU, "bloquée au bord gauche, pas d'accident");

    // Position continue : commande 0,5 → 262 ; 0 → milieu ; -2 bornée à -1.
    j.viser_commande(0.5f);
    j.avancer(1.0f);
    VERIFIER(proche(j.joueur_x(), 262.0f, 0.01f), "commande 0,5 : trois quarts de la route (262)");
    j.viser_commande(0.0f);
    j.avancer(1.0f);
    VERIFIER(proche(j.joueur_x(), 205.0f, 0.01f), "commande 0 : milieu");
    j.viser_commande(-2.0f);
    VERIFIER(proche(j.joueur_cible(), 91.0f, 0.01f), "commande bornée à -1");
    // Même distance en un tour de 100 ms qu'en dix de 10 ms.
    c::Partie a, b;
    a.initialiser(params_sans_trafic(), 1);
    b.initialiser(params_sans_trafic(), 1);
    a.lancer();
    b.lancer();
    a.viser_commande(1.0f);
    b.viser_commande(1.0f);
    a.avancer(0.1f);
    for (int i = 0; i < 10; ++i) b.avancer(0.01f);
    VERIFIER(proche(a.joueur_x(), b.joueur_x(), 0.05f), "un tour de 100 ms = dix tours de 10 ms");
}

/* ===================== Accidents ===================== */

static void essais_accidents()
{
    const c::Params p = params_sans_trafic();
    {   // Voiture dans la voie de la Clio : accident.
        c::Partie j;
        j.initialiser(p, 1);
        j.lancer();
        VERIFIER(j.placer_voiture(1, 0.0f, 2), "voiture posée");
        float t = 0.0f;
        while (j.etat() == c::Etat::EN_JEU && t < 10.0f) {
            j.avancer(0.033f);
            t += 0.033f;
        }
        VERIFIER(j.etat() == c::Etat::PERDU, "voiture dans la même voie : accident");
        const c::Voiture &v = j.voiture(0);
        // La caisse de la Clio (rentrée de 6 px) touche à peine celle de la voiture.
        VERIFIER(v.y + 98.0f > 343.0f + 6.0f && v.y + 98.0f < 343.0f + 6.0f + 6.0f, "accident au premier contact (pas avant, pas bien après)");
        VERIFIER(j.doublees() == 0, "pas doublée");
    }
    {   // Voiture dans la voie d'à côté : pas d'accident, doublée.
        for (int voie : {0, 2}) {
            c::Partie j;
            j.initialiser(p, 1);
            j.lancer();
            j.placer_voiture(voie, 0.0f, 1);
            for (int i = 0; i < 300; ++i) j.avancer(0.033f);
            VERIFIER(j.etat() == c::Etat::EN_JEU, "voie d'à côté : pas de faux accident");
            VERIFIER(j.doublees() == 1, "voie d'à côté : voiture doublée");
            VERIFIER(j.voitures_actives() == 0, "voiture partie sous l'écran");
        }
    }
    {   // Clio au bord de sa voie (côté de la voiture) : toujours pas d'accident tant qu'elle reste dans sa voie.
        c::Partie j;
        j.initialiser(p, 1);
        j.lancer();
        j.poser_joueur(319.0f);   // tout à droite, voie 2
        j.placer_voiture(1, 0.0f, 0);
        for (int i = 0; i < 300; ++i) j.avancer(0.033f);
        VERIFIER(j.etat() == c::Etat::EN_JEU && j.doublees() == 1, "Clio contre le bord droit, voiture au milieu : pas d'accident");
    }
    {   // Marge de la caisse.
        c::Partie j;
        j.initialiser(p, 1);
        j.lancer();
        c::Voiture v;
        v.active = true;
        v.y = 343.0f;
        v.x = 205.0f + 72.0f - 5.0f;   // chevauche de 5 px : dans la marge
        VERIFIER(!j.touche(v), "chevauchement de 5 px (marge de 6) : pas d'accident");
        v.x = 205.0f + 72.0f - 7.0f;
        VERIFIER(j.touche(v), "chevauchement de 7 px : accident");
        v.x = 205.0f;
        v.y = 343.0f + 98.0f - 5.0f;
        VERIFIER(!j.touche(v), "voiture juste derrière (5 px) : pas d'accident");
        v.y = 343.0f - 98.0f + 7.0f;
        VERIFIER(j.touche(v), "voiture juste devant (7 px) : accident");
        v.active = false;
        VERIFIER(!j.touche(v), "voiture inactive : jamais d'accident");
    }
    {   // Choc de côté : la Clio se rabat sur une voiture à sa hauteur.
        c::Partie j;
        j.initialiser(p, 1);
        j.lancer();
        j.placer_voiture(2, 343.0f - 20.0f, 3);
        j.definir_vitesse(40.0f);   // même vitesse que le trafic : la voiture reste à côté
        j.viser_commande(1.0f);
        for (int i = 0; i < 30 && j.etat() == c::Etat::EN_JEU; ++i) j.avancer(0.033f);
        VERIFIER(j.etat() == c::Etat::PERDU, "se rabattre sur une voiture à sa hauteur : accident");
        VERIFIER(j.joueur_x() < 305.0f - 36.0f - 36.0f + 6.0f + 6.0f, "accident dès le contact de côté");
    }
    {   // Pas de traversée avec un tour de 100 ms à la vitesse maximale.
        c::Partie j;
        j.initialiser(p, 1);
        j.lancer();
        j.definir_vitesse(200.0f);
        j.placer_voiture(1, 0.0f, 0);
        for (int i = 0; i < 30 && j.etat() == c::Etat::EN_JEU; ++i) j.avancer(0.1f);
        VERIFIER(j.etat() == c::Etat::PERDU, "tour de 100 ms à 200 km/h : accident vu (pas de traversée)");
    }
    {   // Record, pause après l'accident, nouvelle partie.
        c::Partie j;
        j.initialiser(p, 1);
        j.definir_record(3);
        j.lancer();
        for (int i = 0; i < 300; ++i) j.avancer(0.033f);   // ≈ 10 s, ≈ 236 m
        j.placer_voiture(j.voie_de(j.joueur_x()), 200.0f, 0);
        for (int i = 0; i < 100 && j.etat() == c::Etat::EN_JEU; ++i) j.avancer(0.033f);
        VERIFIER(j.etat() == c::Etat::PERDU, "accident");
        const uint32_t s = j.score();
        VERIFIER(s > 3 && j.record() == s, "record battu : record = score");
        VERIFIER(j.prendre_record_battu() && !j.prendre_record_battu(), "record battu signalé une fois");
        const float d = j.distance_m();
        j.avancer(0.5f);
        VERIFIER(j.distance_m() == d && j.score() == s, "perdu : plus rien n'avance");
        VERIFIER(!j.lancer(), "départ ignoré pendant la pause (0,5 s)");
        j.avancer(0.6f);
        VERIFIER(j.lancer(), "départ pris après la pause");
        VERIFIER(j.etat() == c::Etat::EN_JEU && j.score() == 0 && j.voitures_actives() == 0 && j.doublees() == 0 &&
                 proche(j.vitesse_kmh(), 80.0f, 0.01f) && proche(j.joueur_x(), 205.0f, 0.01f),
                 "nouvelle partie : score 0, 80 km/h, Clio au milieu, aucune voiture");
        VERIFIER(j.record() == s, "record gardé");
        // Partie moins bonne : record inchangé, pas signalé.
        j.placer_voiture(1, 200.0f, 0);
        for (int i = 0; i < 100 && j.etat() == c::Etat::EN_JEU; ++i) j.avancer(0.033f);
        VERIFIER(j.etat() == c::Etat::PERDU && j.record() == s && !j.prendre_record_battu(), "partie moins bonne : record inchangé");
    }
}

/* ===================== Vitesse, score ===================== */

static void essais_vitesse_score()
{
    c::Partie j;
    j.initialiser(params_sans_trafic(), 1);
    j.lancer();
    for (int i = 0; i < 100; ++i) j.avancer(0.1f);   // 10 s
    VERIFIER(proche(j.vitesse_kmh(), 90.0f, 0.05f), "10 s : 90 km/h (1 km/h par seconde)");
    VERIFIER(proche(j.distance_m(), (80.0f * 10.0f + 0.5f * 100.0f) / 3.6f, 0.3f), "10 s : 236 m");
    VERIFIER(j.score() == 23, "10 s : score 23 (un point tous les 10 m)");
    const float d0 = j.defilement();
    j.avancer(0.1f);
    VERIFIER(proche(j.defilement() - d0, 90.0f * 3.0f * 0.1f, 0.2f), "défilement : 3 px par km/h et par seconde");
    VERIFIER(proche(j.vitesse_relative(), (j.vitesse_kmh() - 40.0f) * 3.0f, 0.01f), "trafic à 40 km/h");
    float avant = j.vitesse_kmh();
    bool monte = true;
    for (int i = 0; i < 3000; ++i) {   // 300 s : 200 km/h à 2 min, 240 km/h à 4 min 40 s
        j.avancer(0.1f);
        if (j.vitesse_kmh() < avant - 1e-4f) monte = false;
        avant = j.vitesse_kmh();
    }
    VERIFIER(monte, "la vitesse ne fait que monter");
    VERIFIER(proche(j.vitesse_kmh(), 240.0f, 0.001f), "plafond : 240 km/h");
    j.avancer(10.0f);
    VERIFIER(proche(j.vitesse_kmh(), 240.0f, 0.001f), "plafond gardé");
    VERIFIER(proche(j.vitesse_relative(), 600.0f, 0.01f), "trafic à 600 px/s au plafond");
}

/* ===================== Trafic : passage toujours possible ===================== */

// Distance latérale (en voies) à prévoir entre deux lignes : calcul indépendant de celui des règles.
static int voies_a_changer(uint8_t avant, uint8_t apres)
{
    int pire = 0;
    for (int a = 0; a < 3; ++a) {
        if (avant & (1 << a)) continue;
        int m = 9;
        for (int b = 0; b < 3; ++b) {
            if (apres & (1 << b)) continue;
            m = std::min(m, std::abs(a - b));
        }
        pire = std::max(pire, m);
    }
    return pire;
}

struct Bilan {
    bool trois_voies_fermees = false;   // trois voies fermées à la même hauteur (fenêtre de la Clio)
    bool ligne_de_trois = false;
    bool ecart_court = false;           // deux lignes trop proches pour changer de voie
    float pire_marge_s = 1e9f;          // plus petite marge de temps vue (s) sur les écarts
    bool plus_de_trois = false;
    int max_voitures = 0;
    bool lignes_paires = false;         // au moins une ligne de deux voitures vue
};

// Vérifie l'état du trafic à cet instant.
static void verifier_trafic(const c::Partie &j, Bilan &b)
{
    const c::Params &p = j.params();
    const int n = j.voitures_actives();
    if (n > c::MAX_VOITURES) b.plus_de_trois = true;
    b.max_voitures = std::max(b.max_voitures, n);
    // Regroupe les voitures par ligne (même hauteur).
    struct Ligne { float y; uint8_t voies; int n; };
    Ligne lignes[c::MAX_VOITURES];
    int nl = 0;
    for (int i = 0; i < c::MAX_VOITURES; ++i) {
        const c::Voiture &v = j.voiture(i);
        if (!v.active) continue;
        int k = 0;
        while (k < nl && std::fabs(lignes[k].y - v.y) > 0.01f) ++k;
        if (k == nl) lignes[nl++] = {v.y, 0, 0};
        lignes[k].voies |= static_cast<uint8_t>(1 << v.voie);
        lignes[k].n++;
    }
    for (int k = 0; k < nl; ++k) {
        if (lignes[k].n >= 3 || lignes[k].voies == 7) b.ligne_de_trois = true;
        if (lignes[k].n == 2) b.lignes_paires = true;
    }
    // Trois voies fermées à la même hauteur : une fenêtre de la hauteur de la Clio (caisse rentrée)
    // touchée par des voitures dans les trois voies.
    const float hc = p.voiture_h - 2.0f * p.marge;
    for (float y = -250.0f; y < 520.0f; y += 2.0f) {
        uint8_t voies = 0;
        for (int i = 0; i < c::MAX_VOITURES; ++i) {
            const c::Voiture &v = j.voiture(i);
            if (v.active && v.y < y + hc && v.y + p.voiture_h > y) voies |= static_cast<uint8_t>(1 << v.voie);
        }
        if (voies == 7) b.trois_voies_fermees = true;
    }
    // Écart entre lignes voisines (pas encore passées) : temps de changer de voie à la vitesse courante.
    for (int k = 0; k < nl; ++k) {
        for (int m = 0; m < nl; ++m) {
            if (lignes[m].y >= lignes[k].y) continue;           // m au-dessus de k
            bool voisine = true;                                // aucune ligne entre les deux
            for (int q = 0; q < nl; ++q) {
                if (lignes[q].y > lignes[m].y + 0.01f && lignes[q].y < lignes[k].y - 0.01f) voisine = false;
            }
            if (!voisine || lignes[k].y > p.joueur_haut + p.voiture_h) continue;   // ligne du bas déjà passée
            const float ecart = lignes[k].y - (lignes[m].y + p.voiture_h);
            const float rel = j.vitesse_relative();
            const float lat = 100.0f * static_cast<float>(voies_a_changer(lignes[k].voies, lignes[m].voies));
            const float besoin = p.voiture_h + rel * (p.reaction_s + lat / p.vitesse_laterale_max);
            if (ecart < besoin - 0.01f) b.ecart_court = true;
            if (rel > 0.0f) {
                const float marge_s = (ecart - p.voiture_h) / rel - lat / p.vitesse_laterale_max;
                b.pire_marge_s = std::min(b.pire_marge_s, marge_s);
            }
        }
    }
}

// Partie conduite par le pilote automatique ; tour de dt s ; cible mise à jour toutes les « decision » s.
// Rend le temps tenu (s), au plus duree.
static float conduire(c::Partie &j, float dt, float duree, float decision, Bilan *b)
{
    j.lancer();
    float t = 0.0f, depuis = decision;
    while (t < duree && j.etat() == c::Etat::EN_JEU) {
        depuis += dt;
        if (depuis >= decision - 1e-6f) {
            j.viser_x(c::cible_pilote(j));
            depuis = 0.0f;
        }
        j.avancer(dt);
        t += dt;
        if (b != nullptr) verifier_trafic(j, *b);
    }
    return t;
}

static void essais_trafic()
{
    const uint32_t graines[] = {1, 2, 3, 7, 42, 1234, 99991, 0xC110u, 0xBEEFu, 271828};
    // Partie normale (vitesse qui monte), pilote automatique, tours de 33 ms et de 100 ms.
    for (float dt : {0.033f, 0.1f}) {
        Bilan b;
        float pire = 1e9f;
        uint32_t lignes = 0, doublees = 0;
        for (uint32_t g : graines) {
            c::Partie j;
            j.initialiser(c::Params{}, g);
            const float t = conduire(j, dt, 240.0f, dt, &b);
            pire = std::min(pire, t);
            lignes += j.lignes();
            doublees += j.doublees();
        }
        char texte[160];
        std::snprintf(texte, sizeof(texte), "pilote automatique, tours de %.0f ms : au moins 180 s sur 10 graines (pire %.1f s)",
                      static_cast<double>(dt * 1000.0f), static_cast<double>(pire));
        VERIFIER(pire >= 180.0f, texte);
        std::snprintf(texte, sizeof(texte), "tours de %.0f ms : jamais trois voies fermées à la même hauteur",
                      static_cast<double>(dt * 1000.0f));
        VERIFIER(!b.trois_voies_fermees && !b.ligne_de_trois, texte);
        std::snprintf(texte, sizeof(texte), "tours de %.0f ms : écart entre deux lignes toujours suffisant (marge mini %.2f s)",
                      static_cast<double>(dt * 1000.0f), static_cast<double>(b.pire_marge_s));
        VERIFIER(!b.ecart_court && b.pire_marge_s >= 0.45f - 0.01f, texte);
        VERIFIER(!b.plus_de_trois && b.max_voitures == 3, "au plus 3 voitures à l'écran (et 3 atteintes)");
        VERIFIER(b.lignes_paires, "des lignes de deux voitures");
        VERIFIER(doublees > 10u * 100u, "beaucoup de voitures doublées");
        VERIFIER(lignes > 10u * 80u, "beaucoup de lignes posées");
        std::printf("  info : tours de %.0f ms, 10 parties de 240 s : %u lignes, %u voitures doublées, marge mini %.2f s\n",
                    static_cast<double>(dt * 1000.0f), lignes, doublees, static_cast<double>(b.pire_marge_s));
    }
    // Vitesse minimale et maximale constantes (accélération nulle).
    for (float v : {80.0f, 240.0f}) {
        Bilan b;
        float pire = 1e9f;
        for (uint32_t g : graines) {
            c::Params p;
            p.vitesse_depart_kmh = v;
            p.acceleration_kmh_s = 0.0f;
            c::Partie j;
            j.initialiser(p, g);
            pire = std::min(pire, conduire(j, 0.033f, 300.0f, 0.033f, &b));
        }
        char texte[160];
        std::snprintf(texte, sizeof(texte), "%.0f km/h tout le temps : passage toujours possible (pilote, 300 s, pire %.1f s)",
                      static_cast<double>(v), static_cast<double>(pire));
        VERIFIER(pire >= 300.0f - 0.1f, texte);
        std::snprintf(texte, sizeof(texte), "%.0f km/h : jamais trois voies fermées, écarts suffisants (marge mini %.2f s)",
                      static_cast<double>(v), static_cast<double>(b.pire_marge_s));
        VERIFIER(!b.trois_voies_fermees && !b.ligne_de_trois && !b.ecart_court && !b.plus_de_trois, texte);
    }
    // Pilote lent (décide toutes les 300 ms seulement) : le temps de réaction laissé suffit.
    {
        float pire = 1e9f;
        for (uint32_t g : graines) {
            c::Partie j;
            j.initialiser(c::Params{}, g);
            pire = std::min(pire, conduire(j, 0.033f, 200.0f, 0.3f, nullptr));
        }
        char texte[160];
        std::snprintf(texte, sizeof(texte), "pilote qui décide toutes les 300 ms : au moins 180 s (pire %.1f s)",
                      static_cast<double>(pire));
        VERIFIER(pire >= 180.0f, texte);
    }
    // Sans conduire (commande 0, Clio au milieu) : accident tôt ou tard.
    float sans_max = 0.0f;
    for (uint32_t g : graines) {
        c::Partie j;
        j.initialiser(c::Params{}, g);
        j.lancer();
        float t = 0.0f;
        while (t < 120.0f && j.etat() == c::Etat::EN_JEU) {
            j.viser_commande(0.0f);
            j.avancer(0.033f);
            t += 0.033f;
        }
        VERIFIER(j.etat() == c::Etat::PERDU, "sans conduire : accident en moins de 2 min");
        sans_max = std::max(sans_max, t);
    }
    std::printf("  info : sans conduire, accident au plus tard après %.1f s\n", static_cast<double>(sans_max));
    // Même graine, même partie ; autre graine, autre partie.
    {
        c::Partie a, b, d;
        a.initialiser(c::Params{}, 555);
        b.initialiser(c::Params{}, 555);
        d.initialiser(c::Params{}, 556);
        conduire(a, 0.033f, 60.0f, 0.033f, nullptr);
        conduire(b, 0.033f, 60.0f, 0.033f, nullptr);
        conduire(d, 0.033f, 60.0f, 0.033f, nullptr);
        bool pareil = a.lignes() == b.lignes() && a.doublees() == b.doublees() && a.score() == b.score() &&
                      a.joueur_x() == b.joueur_x();
        for (int i = 0; i < c::MAX_VOITURES; ++i) {
            const c::Voiture &u = a.voiture(i), &v = b.voiture(i);
            pareil = pareil && u.active == v.active && u.voie == v.voie && u.couleur == v.couleur && u.y == v.y;
        }
        VERIFIER(pareil, "même graine : même partie");
        bool autre = a.doublees() != d.doublees() || a.lignes() != d.lignes() || a.joueur_x() != d.joueur_x();
        for (int i = 0; i < c::MAX_VOITURES; ++i) {
            autre = autre || a.voiture(i).voie != d.voiture(i).voie || a.voiture(i).y != d.voiture(i).y;
        }
        VERIFIER(autre, "autre graine : autre partie");
    }
    // Couleurs : les quatre tirées ; deux voitures d'une même ligne de couleurs différentes.
    {
        c::Partie j;
        j.initialiser(c::Params{}, 9);
        j.lancer();
        uint32_t vues = 0;
        bool meme_couleur = false;
        for (int i = 0; i < 6000 && j.etat() == c::Etat::EN_JEU; ++i) {
            j.viser_x(c::cible_pilote(j));
            j.avancer(0.033f);
            for (int a = 0; a < c::MAX_VOITURES; ++a) {
                const c::Voiture &u = j.voiture(a);
                if (!u.active) continue;
                vues |= 1u << u.couleur;
                for (int b = a + 1; b < c::MAX_VOITURES; ++b) {
                    const c::Voiture &v = j.voiture(b);
                    if (v.active && v.ligne == u.ligne && v.couleur == u.couleur) meme_couleur = true;
                }
            }
        }
        VERIFIER(vues == 0xF, "les quatre couleurs tirées");
        VERIFIER(!meme_couleur, "deux voitures côte à côte : couleurs différentes");
    }
    // Voitures centrées dans leur voie, arrivent cachées en haut.
    {
        c::Partie j;
        j.initialiser(c::Params{}, 3);
        j.lancer();
        bool centrees = true, cachees = true;
        uint32_t vue = 0;
        for (int i = 0; i < 3000 && j.etat() == c::Etat::EN_JEU; ++i) {
            j.viser_x(c::cible_pilote(j));
            j.avancer(0.033f);
            for (int a = 0; a < c::MAX_VOITURES; ++a) {
                const c::Voiture &u = j.voiture(a);
                if (!u.active) continue;
                if (std::fabs(u.x - j.centre_voie(u.voie)) > 0.01f) centrees = false;
                if (u.ligne > vue) {
                    vue = u.ligne;
                    if (u.y > -112.0f + 0.034f * 480.0f) cachees = false;
                }
            }
        }
        VERIFIER(centrees, "voitures centrées dans leur voie");
        VERIFIER(cachees, "voitures posées au-dessus de l'écran (image cachée)");
    }
    // Distance latérale et écart minimal (calcul des règles).
    {
        c::Partie j;
        j.initialiser(c::Params{}, 1);
        VERIFIER(proche(j.distance_laterale(0b011, 0b110), 200.0f, 0.01f), "libre à droite puis à gauche : 2 voies");
        VERIFIER(proche(j.distance_laterale(0b001, 0b100), 100.0f, 0.01f), "une voiture à gauche puis à droite : 1 voie");
        VERIFIER(proche(j.distance_laterale(0b101, 0b101), 0.0f, 0.01f), "même voie libre : 0");
        VERIFIER(proche(j.ecart_minimal(200.0f, 480.0f), 98.0f + 480.0f * (0.45f + 200.0f / 520.0f), 0.01f), "écart minimal");
    }
}

int main()
{
    essais_geometrie();
    essais_laterale();
    essais_accidents();
    essais_vitesse_score();
    essais_trafic();
    std::printf("%d essais, %d bons, %d échecs\n", s_essais, s_essais - s_echecs, s_echecs);
    return s_echecs == 0 ? 0 : 1;
}
