/*
 * Niveau à bulle (calcul seulement).
 *
 * Fonctions pures (aucun appel à ESP-IDF ni à LVGL) : essayées sur le Mac par tests/test_niveau.cpp.
 * L'application (montre_niveau.cpp) donne chaque mesure de l'accéléromètre (mg, repère de l'écran)
 * à Niveau et affiche ce qu'il rend.
 *
 * Repère de l'écran (geste_poignet.hpp) : x vers 3 h, y vers 12 h, z sort de l'écran. Un
 * accéléromètre immobile mesure +1 g vers le HAUT : montre à plat écran vers le haut, (0, 0, +1000).
 *
 * Angles (degrés), tous « angle d'un bord de la montre avec l'horizontale », comme un niveau de
 * maçon posé le long de ce bord :
 *  - à plat : pente_x = asin(x / |g|) : POSITIVE quand le côté droit (3 h) est plus HAUT que le
 *    gauche ; pente_y = asin(y / |g|) : POSITIVE quand le haut (12 h) est plus HAUT que le bas ;
 *    inclinaison = angle de l'écran avec l'horizontale (toujours positif) ;
 *  - sur la tranche (écran à peu près vertical) : bord posé sur la surface (Bord) choisi d'après la
 *    direction de la pesanteur dans le plan de l'écran ; angle = pente de ce bord, POSITIVE quand
 *    son extrémité « droite » est plus haute. « Droite » = la droite de la personne qui regarde
 *    l'écran posé sur ce bord : 3 h pour le bord bas, 12 h pour le bord droit (3 h en bas), 6 h pour
 *    le bord gauche, 9 h pour le bord haut (montre à l'envers).
 * La bulle va vers le côté le plus haut : vers +x pour pente_x > 0, vers 12 h pour pente_y > 0,
 * vers la « droite » du bord pour angle > 0.
 *
 * Calibrage, un par position (à plat, et chacun des 4 bords), par la méthode du
 * demi-tour. Le capteur n'est pas parallèle au boîtier (sur la montre essayée, à plat la bulle restait
 * en bas à droite en faisant tourner la montre sur la table ; +5,2° sur un bord, +3° sur le flanc
 * gauche) : sans calibrage, le niveau est faux de plusieurs degrés, différemment selon le bord posé.
 *  - relevé 1 : pesanteur moyenne sur 1 s de mesures stables (après 0,5 s d'attente : l'appui sur
 *    l'écran fait bouger la montre) ;
 *  - demi-tour SUR PLACE : à plat, la montre tourne d'un demi-tour sur la table ; sur la tranche, le
 *    même bord reste posé et l'écran regarde de l'autre côté. C'est une rotation de 180° autour de
 *    la verticale de la surface, n (repère du boîtier : z à plat, l'axe perpendiculaire au bord sur
 *    la tranche). Dans le repère du boîtier, la pesanteur u devient 2 (n·u) n - u : sa composante le
 *    long de tout axe d du boîtier perpendiculaire à n change de signe (les axes 3 h et 12 h à plat,
 *    l'axe du bord posé sur la tranche), sa composante le long de n ne change pas ;
 *  - relevé 2 ; le capteur, lui, est tourné d'une quantité fixe M par rapport au boîtier (il mesure
 *    M u) : ce qu'il ajoute ne change pas entre les deux relevés. Donc
 *      décalage de la montre = moyenne des deux relevés, pente de la surface = demi-différence,
 *    même si la surface n'est pas de niveau ;
 *    · à plat : la moyenne des deux pesanteurs mesurées vaut M (u + 2 (n·u) n - u) / 2 = (n·u) M z :
 *      sa direction est EXACTEMENT celle de l'axe z du boîtier vue par le capteur, quelle que soit la
 *      pente. Gardée comme deux angles (decal_x = asin, decal_y = asin de ses composantes x et y) ;
 *      la mesure est corrigée par la rotation qui ramène cette direction sur z (corriger_plat) ;
 *    · sur la tranche : angle du bord mesuré = pente du bord + décalage (exact quand le capteur est
 *      tourné dans le plan de l'écran, le cas d'un bord pas d'équerre ; l'inclinaison du capteur
 *      est d'abord retirée par le calibrage à plat s'il est fait, voir corriger_si_plat_calibre) :
 *      décalage = (a1 + a2) / 2, pente = (a1 - a2) / 2, mesure corrigée = angle mesuré - décalage.
 *  - Limite : rien ne permet de vérifier que le demi-tour a été fait (pas de boussole). Sans demi-
 *    tour, les deux relevés sont les mêmes et le résultat revient à un zéro simple (juste seulement
 *    si la surface est de niveau). Rien n'est dit à l'écran.
 *  - Limite : à plat, une rotation du capteur dans le plan de l'écran n'est pas vue (elle tourne la
 *    direction de la pente, erreur = pente × rotation en radians : 0,04° pour 0,5° de pente et 5° de
 *    rotation) ; elle est vue, elle, sur la tranche (c'est un décalage de chaque bord).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstdint>

namespace montre::niveau {

enum class Mode : uint8_t {
    PLAT = 0,       // montre posée à plat : bulle sur deux axes
    TRANCHE = 1,    // montre posée sur la tranche : pente d'un seul axe
};

// Bord de la montre posé sur la surface (mode TRANCHE).
enum class Bord : uint8_t {
    BAS = 0,        // 6 h en bas (haut de l'écran vers le haut)
    DROITE = 1,     // 3 h en bas
    HAUT = 2,       // 12 h en bas (montre à l'envers)
    GAUCHE = 3,     // 9 h en bas
};

// Position de la montre, chacune calibrée à part.
enum class Position : uint8_t {
    PLAT = 0,
    BORD_BAS = 1,
    BORD_DROITE = 2,
    BORD_HAUT = 3,
    BORD_GAUCHE = 4,
};
constexpr int NB_POSITIONS = 5;
Position position_de(Mode m, Bord b);
bool est_plat(Position p);
Bord bord_de(Position p);           // BAS pour PLAT

// Calibrage d'une position (fait = la position a été calibrée ; un décalage de 0,00° est un calibrage).
struct Calibrage {
    bool fait = false;
    float a = 0.0f;                 // à plat : décalage gauche-droite ; sur un bord : décalage du bord
    float b = 0.0f;                 // à plat : décalage haut-bas ; sur un bord : 0
};

// Étapes du calibrage guidé.
enum class Etape : uint8_t {
    AUCUNE = 0,
    POSER,          // « Calibrage 1/2 » : attend l'appui
    RELEVE_1,       // relevé 1 en cours (« Ne bouge pas… »)
    TOURNER,        // « Calibrage 2/2 » : attend l'appui après le demi-tour
    RELEVE_2,       // relevé 2 en cours
};

// Raison d'un relevé ou d'un calibrage refusé.
enum class Refus : uint8_t {
    AUCUN = 0,
    BOUGE,              // la montre n'est pas restée immobile (relevé de 1 s jamais obtenu)
    POSITION_CHANGEE,   // relevé 2 sur une autre position que le relevé 1
    TROP_DECALE,        // décalage de plus de calibrage_max_deg : pas posée comme annoncé
    PAS_PRET,           // aucune mesure encore
};

// Zéro relatif (appui court) : pas gardé.
enum class Relatif : uint8_t {
    PRIS = 0,
    ANNULE,         // il était actif : retour à la mesure absolue
    PAS_PRET,       // aucune mesure, ou la montre bouge
};

// Direction (dans le repère de l'écran) vers laquelle la bulle avance quand l'angle sur la tranche
// est positif : la « droite » de ce bord (voir l'en-tête).
void direction_bord(Bord b, int &dx, int &dy);

struct Reglages {
    float tau_s = 0.3f;                 // constante de temps du lissage
    float recalage_deg = 2.0f;          // écart qui fait recaler le lissage d'un coup…
    uint8_t recalage_mesures = 3;       // … s'il dure ce nombre de mesures de suite
    int32_t norme_min_mg = 880;         // mesure valide : norme entre 0,88 et 1,22 g (montre immobile ;
    int32_t norme_max_mg = 1220;        // mesuré à plat sur la montre : 1 052 mg)
    float plat_vers_tranche_deg = 50.0f;   // écran penché de plus de 50° : sur la tranche
    float tranche_vers_plat_deg = 40.0f;   // écran penché de moins de 40° : à plat
    float bord_change_deg = 50.0f;      // sur la tranche : autre bord au-delà de 50° (45° + marge)
    float niveau_entree_deg = 0.4f;     // « de niveau » : tous les angles dans ±0,4° …
    float niveau_sortie_deg = 0.5f;     // … et il le reste tant qu'ils sont dans ±0,5°
    uint8_t bouge_mesures = 10;         // mesures invalides de suite : la montre bouge
    // Relevés du calibrage.
    uint32_t releve_attente_ms = 500;   // mesures ignorées après l'appui (le doigt fait bouger la montre)
    uint32_t releve_duree_ms = 1000;    // moyenne sur 1 s de mesures stables…
    uint16_t releve_min_mesures = 50;   // … au moins 50 (une toutes les 10 ms d'habitude)
    float releve_bouge_deg = 1.5f;      // mesure à plus de 1,5° de la moyenne du relevé : elle a bougé
    uint32_t releve_max_ms = 5000;      // toujours pas 1 s immobile 5 s après l'appui : refusé
    float calibrage_max_deg = 15.0f;    // décalage refusé au-delà (montre pas posée comme annoncé)
};

// Calculs directs sur un vecteur (mg ou toute autre unité), sans lissage ni zéro.
float pente_plat_x(float x, float y, float z);      // asin(x / |g|)
float pente_plat_y(float x, float y, float z);      // asin(y / |g|)
float inclinaison_ecran(float x, float y, float z); // angle de l'écran avec l'horizontale (0 à 90°)
float roulis(float x, float y);                     // direction de la pesanteur dans le plan de l'écran
                                                    // (0 : 12 h en haut ; +90 : 3 h en haut ; ±180 : à l'envers)
Bord bord_le_plus_proche(float x, float y);
float angle_tranche(float x, float y, float z, Bord b);
// Inclinaison totale à partir de deux pentes de bords (corrigées du zéro), 0 à 90°.
float inclinaison_depuis_pentes(float pente_x, float pente_y);
// Correction à plat. Rotation qui amène la direction (sin decal_x, sin decal_y, +…) (l'axe
// z du boîtier vu par le capteur) sur l'axe z ; g et sortie de même norme.
void corriger_plat(const float g[3], float decal_x_deg, float decal_y_deg, float sortie[3]);

// Décalage de la bulle (pixels) pour un angle (degrés) : sensible près de zéro, borné.
// d = course × a / (|a| + a0) : 0,5° → 9 % de la course, a0 → la moitié, jamais la course entière.
float decalage_bulle(float angle_deg, float course_px, float a0_deg = 5.0f);
// À plat : décalage radial (même direction que les pentes, borné au cercle). dx vers 3 h, dy vers
// 12 h (en pixels LVGL, y descend : y_pixel = centre - dy).
void bulle_plat(float pente_x, float pente_y, float course_px, float &dx, float &dy, float a0_deg = 5.0f);

struct Etat {
    bool pret = false;              // au moins une mesure valide
    bool bouge = false;             // plusieurs mesures invalides de suite (valeurs gardées)
    Mode mode = Mode::PLAT;
    Bord bord = Bord::BAS;
    Position position = Position::PLAT;
    float gx = 0, gy = 0, gz = 0;   // pesanteur lissée (mg)
    // Angles bruts (capteur, sans calibrage), puis affichés (calibrage de la position, zéro relatif).
    float brut_x = 0, brut_y = 0, brut_tranche = 0;
    float pente_x = 0, pente_y = 0; // à plat
    float inclinaison = 0;          // à plat
    float tranche = 0;              // sur la tranche
    bool de_niveau = false;
    // Calibrage de la position en cours.
    bool calibre = false;           // la position en cours est calibrée
    float decal_x = 0, decal_y = 0; // calibrage à plat appliqué (0 s'il n'est pas fait)
    float decal_t = 0;              // calibrage du bord posé appliqué (0 s'il n'est pas fait ; appliqué
                                    // après la correction à plat, voir corriger_si_plat_calibre)
    // Zéro relatif (appui court, pas gardé) : actif, et appliqué ici (même position que quand il a été pris).
    bool relatif = false, relatif_ici = false;
    Position relatif_position = Position::PLAT;
    float relatif_x = 0, relatif_y = 0, relatif_t = 0;
    // Calibrage guidé.
    Etape etape = Etape::AUCUNE;
    bool etape_auto = false;        // proposé parce que la position n'était pas calibrée
    Position etape_position = Position::PLAT;   // celle du relevé 1 (TOURNER, RELEVE_2), sinon celle en cours
    uint32_t releve_ms = 0;         // relevé en cours : durée immobile déjà comptée
    Refus refus = Refus::AUCUN;     // dernier refus (effacé au relevé suivant)
    uint32_t evenements = 0;        // +1 à chaque calibrage fini ou refusé
    bool fini = false;              // le dernier événement est un calibrage fini
    Position fini_position = Position::PLAT;
    float surface_x = 0, surface_y = 0;  // pente de la surface trouvée (à plat : deux ; bord : surface_x)
    uint32_t valides = 0, invalides = 0, recalages = 0;
};

class Niveau {
public:
    void regler(const Reglages &r) { _r = r; }
    const Reglages &reglages() const { return _r; }
    // Tout recommence (lissage, mode, compteurs, zéro relatif, calibrage guidé), calibrages gardés.
    void remettre_a_zero();
    // Une mesure (t en ms, pesanteur en mg dans le repère de l'écran). Faux si elle est invalide
    // (norme loin de 1 g : la montre bouge) : elle est alors ignorée.
    bool mesure(uint32_t t_ms, int32_t x, int32_t y, int32_t z);
    Etat etat() const;

    // --- Calibrages ---
    // Calibrage relu (NVS) : refusé (position pas calibrée) s'il n'est pas fini ou dépasse calibrage_max_deg.
    bool definir_calibrage(Position p, bool fait, float a, float b = 0.0f);
    Calibrage calibrage(Position p) const;
    void oublier_calibrages();      // plus aucune position calibrée (premier lancement)

    // --- Calibrage guidé ---
    void calibrer_commencer(bool automatique);  // étape POSER de la position où est la montre
    void calibrer_annuler();
    // Appui pendant le calibrage (t en ms, même horloge que mesure) : POSER → RELEVE_1, TOURNER →
    // RELEVE_2. Faux s'il ne fait rien (pas de calibrage, relevé déjà en cours, aucune mesure).
    bool calibrer_etape(uint32_t t_ms);
    // À appeler régulièrement par l'application : propose le calibrage quand la position où est posée
    // la montre (immobile) n'est pas calibrée ; le retire (s'il a été proposé ainsi et qu'aucun
    // relevé n'est fait) quand elle revient sur une position calibrée.
    void calibrage_auto();

    // --- Zéro relatif (appui court) : les angles actuels deviennent la référence, sans rien garder ;
    // de nouveau : retour à la mesure absolue. Appliqué seulement dans la position où il a été pris.
    Relatif basculer_relatif();
    void annuler_relatif() { _rel = false; }

private:
    void choisir_mode();
    void suivre_niveau();
    void corriger_si_plat_calibre(const float g[3], float c[3]) const;
    // Angles calibrés (sans le zéro relatif) pour le vecteur g.
    void angles_calibres(const float g[3], float &x, float &y, float &t) const;
    void suivre_releve(uint32_t t_ms, const float v[3], bool valide);
    void fin_releve();
    void refuser(Refus r, Etape retour);

    Reglages _r;
    bool _pret = false;
    uint32_t _t_ms = 0;
    float _g[3] = {0, 0, 0};
    uint8_t _loin = 0;              // mesures de suite loin du lissage
    uint8_t _invalides_suite = 0;
    Mode _mode = Mode::PLAT;
    Bord _bord = Bord::BAS;
    bool _de_niveau = false;
    uint32_t _valides = 0, _invalides = 0, _recalages = 0;
    // Calibrage.
    Calibrage _cal[NB_POSITIONS];
    bool _rel = false;
    Position _rel_pos = Position::PLAT;
    float _rel_x = 0, _rel_y = 0, _rel_t = 0;
    Etape _etape = Etape::AUCUNE;
    bool _etape_auto = false;
    uint32_t _releve_debut_ms = 0;  // appui
    uint32_t _fenetre_debut_ms = 0; // début de la fenêtre immobile en cours
    uint16_t _fenetre_n = 0;
    float _fenetre_somme[3] = {0, 0, 0};
    Position _fenetre_pos = Position::PLAT;
    float _r1[3] = {0, 0, 0};       // relevé 1 (moyenne, mg)
    Position _p1 = Position::PLAT;
    Refus _refus = Refus::AUCUN;
    uint32_t _evenements = 0;
    bool _fini = false;
    Position _fini_pos = Position::PLAT;
    float _surface_x = 0, _surface_y = 0;
};

// Fermeture faute d'activité : vrai mouvement (plus de seuil_deg depuis la référence) ou appui.
class Activite {
public:
    void commencer(uint32_t t_ms) { _t_ms = t_ms; _ref_ok = false; }
    void appui(uint32_t t_ms) { _t_ms = t_ms; }
    // Pesanteur lissée : faux s'il n'y a pas eu de mouvement notable.
    bool mesure(uint32_t t_ms, float x, float y, float z, float seuil_deg = 1.0f);
    bool inactif(uint32_t t_ms, uint32_t delai_ms) const { return t_ms - _t_ms >= delai_ms; }

private:
    uint32_t _t_ms = 0;
    bool _ref_ok = false;
    float _ref[3] = {0, 0, 0};
};

// Angle (degrés) entre deux vecteurs, 0 si l'un est nul.
float angle_entre(const float a[3], const float b[3]);

} // namespace montre::niveau
