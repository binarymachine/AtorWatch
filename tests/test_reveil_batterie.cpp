/*
 * Essais sur le Mac (sans la montre) du réveil par double appui et du
 * pourcentage de la batterie fondé sur la tension.
 *   sh tests/test_reveil_batterie.sh
 * SPDX-License-Identifier: Apache-2.0
 */
#include <cstdio>
#include <vector>

#include "../components/montre/reveil_ecran.hpp"
#include "../components/system_status/batterie_calcul.hpp"

using namespace montre::reveil;
namespace bat = brookesia::system_status::batterie;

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

struct Contact {
    uint32_t debut, fin;   // ms
    int32_t x0, y0, x1, y1; // position au début et à la fin
};

// Rejoue des contacts, en interrogeant comme la tâche de veille : toutes les 150 ms au repos,
// toutes les 20 ms pendant un geste. Rend le nombre de réveils et d'ignorés.
static void rejouer(Mode mode, const std::vector<Contact> &contacts, uint32_t duree, int &reveils, int &ignores,
                    uint32_t depart = 0, uint32_t lent = 150, uint32_t vite = 20)
{
    Detecteur d;
    d.configurer(mode);
    reveils = 0;
    ignores = 0;
    uint32_t t = depart;
    while (t < duree) {
        bool contact = false;
        int32_t x = 0, y = 0;
        for (const Contact &c : contacts) {
            if (t >= c.debut && t < c.fin) {
                contact = true;
                const int32_t span = static_cast<int32_t>(c.fin - c.debut);
                const int32_t k = static_cast<int32_t>(t - c.debut);
                x = c.x0 + (c.x1 - c.x0) * k / span;
                y = c.y0 + (c.y1 - c.y0) * k / span;
            }
        }
        const Resultat r = d.echantillon(t, contact, x, y);
        if (r == Resultat::REVEIL) {
            ++reveils;
            d.remettre_a_zero();
        } else if (r == Resultat::IGNORE) {
            ++ignores;
        }
        t += d.interroger_vite() ? vite : lent;
    }
}

static void essais_reveil()
{
    int rv = 0, ig = 0;
    // Double appui net : 2 x 200 ms, 150 ms entre les deux.
    rejouer(Mode::DOUBLE, {{100, 300, 200, 250, 200, 250}, {450, 650, 205, 255, 205, 255}}, 3000, rv, ig);
    VERIFIER(rv == 1, "double appui net : réveil");
    // Double appui rapide : 2 x 100 ms, 120 ms d'écart, commencé juste avant une lecture.
    rejouer(Mode::DOUBLE, {{140, 240, 200, 250, 200, 250}, {360, 460, 200, 250, 200, 250}}, 3000, rv, ig);
    VERIFIER(rv == 1, "double appui rapide : réveil");
    // Un seul appui : ignoré.
    rejouer(Mode::DOUBLE, {{100, 300, 200, 250, 200, 250}}, 3000, rv, ig);
    VERIFIER(rv == 0 && ig == 1, "appui seul : pas de réveil, un ignoré");
    // Contact long (pull posé 5 s) : ignoré.
    rejouer(Mode::DOUBLE, {{100, 5100, 200, 250, 200, 250}}, 8000, rv, ig);
    VERIFIER(rv == 0, "contact long : pas de réveil");
    // Tissu qui frotte : contact qui glisse de 150 points.
    rejouer(Mode::DOUBLE, {{100, 400, 100, 250, 250, 250}, {600, 900, 250, 250, 100, 250}}, 3000, rv, ig);
    VERIFIER(rv == 0, "contacts qui glissent : pas de réveil");
    // Frottements répétés : 20 contacts de 700 ms, 100 ms entre eux.
    {
        std::vector<Contact> v;
        for (uint32_t i = 0; i < 20; ++i) {
            v.push_back({100 + i * 800, 800 + i * 800, 200, 250, 210, 260});
        }
        rejouer(Mode::DOUBLE, v, 20000, rv, ig);
        VERIFIER(rv == 0, "frottements longs répétés : pas de réveil");
    }
    // Deux appuis trop lents (700 ms d'écart) : ignorés.
    rejouer(Mode::DOUBLE, {{100, 250, 200, 250, 200, 250}, {950, 1100, 200, 250, 200, 250}}, 3000, rv, ig);
    VERIFIER(rv == 0, "appuis trop espacés : pas de réveil");
    // Deux appuis trop éloignés l'un de l'autre (haut et bas de l'écran) : ignorés.
    rejouer(Mode::DOUBLE, {{100, 250, 200, 50, 200, 50}, {400, 550, 200, 450, 200, 450}}, 3000, rv, ig);
    VERIFIER(rv == 0, "appuis éloignés : pas de réveil");
    // 2e appui trop long (500 ms) : ignoré.
    rejouer(Mode::DOUBLE, {{100, 250, 200, 250, 200, 250}, {400, 900, 200, 250, 200, 250}}, 3000, rv, ig);
    VERIFIER(rv == 0, "2e appui long : pas de réveil");
    // Triple appui : un seul réveil.
    rejouer(Mode::DOUBLE, {{100, 250, 200, 250, 200, 250}, {400, 550, 200, 250, 200, 250}, {700, 850, 200, 250, 200, 250}}, 3000, rv, ig);
    VERIFIER(rv == 1, "triple appui : un réveil");
    // Mode simple : le moindre contact rallume (ancien comportement).
    rejouer(Mode::SIMPLE, {{100, 5100, 200, 250, 200, 250}}, 400, rv, ig);
    VERIFIER(rv >= 1, "mode simple : contact = réveil");
    // Mode jamais : rien.
    rejouer(Mode::JAMAIS, {{100, 250, 200, 250, 200, 250}, {400, 550, 200, 250, 200, 250}}, 3000, rv, ig);
    VERIFIER(rv == 0, "mode jamais : pas de réveil");

    // Appuis très brefs (80 ms) : seul ce qui est vu par la lecture toutes les 150 ms compte.
    // On mesure la part des doubles appuis reconnus selon l'instant de départ.
    int reconnus = 0, total = 0;
    for (uint32_t dep = 0; dep < 150; dep += 5) {
        rejouer(Mode::DOUBLE, {{1000 + dep, 1080 + dep, 200, 250, 200, 250}, {1230 + dep, 1310 + dep, 200, 250, 200, 250}},
                4000, rv, ig);
        reconnus += rv;
        ++total;
    }
    std::printf("Doubles appuis de 80 ms reconnus (lecture toutes les 150 ms) : %d sur %d\n", reconnus, total);
    reconnus = 0;
    total = 0;
    for (uint32_t dep = 0; dep < 150; dep += 5) {
        rejouer(Mode::DOUBLE, {{1000 + dep, 1150 + dep, 200, 250, 200, 250}, {1300 + dep, 1450 + dep, 200, 250, 200, 250}},
                4000, rv, ig);
        reconnus += rv;
        ++total;
    }
    std::printf("Doubles appuis de 150 ms reconnus : %d sur %d\n", reconnus, total);
    VERIFIER(reconnus == total, "appuis de 150 ms : toujours reconnus");
}

static void essais_batterie()
{
    VERIFIER(bat::pourcent_tension(4250) == 100, "4,25 V = 100 %");
    VERIFIER(bat::pourcent_tension(4200) == 100, "4,20 V = 100 %");
    VERIFIER(bat::pourcent_tension(3840) == 50, "3,84 V = 50 %");
    VERIFIER(bat::pourcent_tension(3300) == 0, "3,30 V = 0 %");
    VERIFIER(bat::pourcent_tension(3000) == 0, "3,00 V = 0 %");
    VERIFIER(bat::pourcent_tension(4050) == 83 || bat::pourcent_tension(4050) == 82, "4,05 V entre 80 et 85 %");
    // Croissante.
    int avant = -1;
    bool croissante = true;
    for (int mv = 3000; mv <= 4300; mv += 5) {
        const int p = bat::pourcent_tension(mv);
        if (p < avant) {
            croissante = false;
        }
        avant = p;
    }
    VERIFIER(croissante, "courbe croissante");

    // Scénario du 02/12 : jauge qui décroche (96 -> 52 %) pendant que la tension reste haute.
    bat::Estimateur e;
    bat::Mesure m;
    m.usb = false;
    m.ecran_allume = false;
    int64_t t = 0;
    bat::Resultat r;
    int changements = 0;
    for (int minute = 0; minute < 60; ++minute) {
        for (int s = 0; s < 60; ++s) {
            m.t_ms = t;
            m.mv = 4080 - minute;              // 4,08 V qui baisse doucement (85 % environ)
            m.jauge = 96 - (minute * 44) / 60; // la jauge chute
            r = e.mettre_a_jour(m);
            if (r.changement_source) {
                ++changements;
            }
            t += 1000;
        }
    }
    VERIFIER(r.source == bat::Source::TENSION, "jauge qui décroche : passage à la tension");
    VERIFIER(changements == 1, "un seul changement de source");
    VERIFIER(r.pourcent >= 75 && r.pourcent <= 85, "pourcentage affiché selon la tension (~80 %)");
    std::printf("Jauge %d %%, tension %d %% (%d mV), affiché %d %%\n", r.pourcent_jauge, r.pourcent_tension,
                r.mv_repos, r.pourcent);

    // Puis la jauge redevient cohérente : retour à la jauge après 30 contrôles (30 min).
    for (int minute = 0; minute < 40; ++minute) {
        for (int s = 0; s < 60; ++s) {
            m.t_ms = t;
            m.mv = 3870;                        // 60 %
            m.jauge = 58;
            r = e.mettre_a_jour(m);
            t += 1000;
        }
    }
    VERIFIER(r.source == bat::Source::JAUGE, "jauge cohérente : retour à la jauge");

    // Bouton « Nouvelle batterie » : tension tout de suite.
    e.nouvelle_batterie();
    m.t_ms = t;
    r = e.mettre_a_jour(m);
    VERIFIER(r.source == bat::Source::TENSION && r.changement_source, "nouvelle batterie : tension");

    // Écran allumé : la tension baisse de 50 mV, l'affichage ne doit pas sauter.
    {
        bat::Estimateur e2(bat::Source::TENSION);
        bat::Mesure mm;
        int64_t tt = 0;
        int mini = 100, maxi = 0;
        for (int i = 0; i < 600; ++i) {
            mm.t_ms = tt;
            mm.ecran_allume = (i / 30) % 2 == 0;   // 30 s allumé, 30 s éteint
            mm.mv = mm.ecran_allume ? 3930 : 3960; // ~3,95 V au repos
            const bat::Resultat rr = e2.mettre_a_jour(mm);
            if (i > 60) {
                mini = rr.pourcent < mini ? rr.pourcent : mini;
                maxi = rr.pourcent > maxi ? rr.pourcent : maxi;
            }
            tt += 1000;
        }
        std::printf("Écran allumé/éteint : affiché entre %d et %d %%\n", mini, maxi);
        VERIFIER(maxi - mini <= 3, "écran allumé/éteint : pourcentage stable (3 points au plus)");
    }

    // En charge à 200 mA : 4,10 V mesurés = environ 4,04 V au repos (80 %), et ne redescend pas.
    {
        bat::Estimateur e3(bat::Source::TENSION);
        bat::Mesure mm;
        mm.usb = true;
        mm.en_charge = true;
        mm.etat_charge = 2;
        mm.mv = 4100;
        bat::Resultat rr;
        for (int i = 0; i < 100; ++i) {
            mm.t_ms = i * 1000;
            rr = e3.mettre_a_jour(mm);
        }
        VERIFIER(rr.pourcent >= 78 && rr.pourcent <= 84, "en charge : correction de la tension");
        mm.etat_charge = 4;
        mm.en_charge = false;
        rr = e3.mettre_a_jour(mm);
        VERIFIER(rr.pourcent == 100, "fin de charge : 100 %");
    }
}

int main()
{
    essais_reveil();
    essais_batterie();
    std::printf("%d essais, %d échec(s)\n", s_essais, s_echecs);
    return s_echecs == 0 ? 0 : 1;
}
