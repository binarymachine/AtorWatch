/*
 * Fonctions de la montre ajoutées au programme d'origine Waveshare.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <ctime>
#include "lvgl.h"

namespace esp_brookesia::systems::phone {
class Phone;
class App;
}

LV_FONT_DECLARE(dseg7_104);
LV_FONT_DECLARE(dseg7_56);
LV_FONT_DECLARE(dseg7_40);
LV_FONT_DECLARE(dseg14_40);
LV_FONT_DECLARE(montserrat_fr_22);
LV_FONT_DECLARE(montserrat_fr_28);

namespace montre {

enum class Style : uint8_t {
    NOIR = 0,   // fond noir (par défaut, économe sur AMOLED)
    LCD = 1,    // fond gris-vert façon écran LCD
    // Cadrans dessinés par montre_faces.cpp
    CLASSIQUE = 2,
    SPORT = 3,
    MINIMAL = 4,
    MIXTE = 5,
    GRAND = 6,
};

/* --- Dessin des cadrans (montre_faces.cpp) --- */
struct Face;
Face *face_creer(lv_obj_t *parent, Style style);   // objet plein écran, détruit avec son parent
lv_obj_t *face_objet(Face *face);
void face_maj(Face *face, bool heure_valide, int batterie_pourcent); // -1 = pas de batterie

/* --- Réglages (gardés en NVS, espace « montre ») --- */
Style style();
void definir_style(Style style);            // appelé sous le verrou LVGL
void essayer_style(Style style);            // Idem, sans le garder en NVS (outil USB)
int cadran_styles_nombre();                 // nombre de cadrans proposés dans l'appli Cadrans
const char *cadran_style_nom(Style style);
lv_obj_t *cadran_apercu_creer(lv_obj_t *parent, Style style); // aperçu plein écran (heure réelle)
void cadran_apercu_maj(lv_obj_t *apercu);
uint32_t extinction_s();                    // délai avant extinction de l'écran
void definir_extinction_s(uint32_t secondes);

/* --- Heure (montre_temps.cpp) --- */
void temps_init();                          // fuseau + lecture de la RTC (avant le Wi-Fi)
void temps_sntp_synchronise();              // appelé quand le SNTP a mis l'heure à jour
bool temps_valide();                        // vrai si l'heure est connue (RTC ou Internet)
int temps_source();                         // 0 = aucune, 1 = RTC, 2 = Internet, 3 = câble USB
int temps_nb_synchro();                     // Nombre d'heures reçues d'Internet depuis le démarrage
void temps_definir(time_t secondes);        // débogage : heure donnée par le Mac (écrite dans la RTC)

/* --- Cadran (montre_cadran.cpp) --- */
bool cadran_creer(esp_brookesia::systems::phone::Phone *phone, lv_display_t *display);
void cadran_afficher();                     // montre le cadran heure (sous le verrou LVGL)
bool cadran_visible();
void cadran_page(int index);                // 0 = heure, dernière = applications (débogage)
void cadran_ignorer_toucher_ms(uint32_t ms);
void cadran_suivre_indev(lv_indev_t *indev); // glisser vers la droite sur la 1re page des applis
void cadran_basculer();
void cadran_simuler_batterie(int pourcent);  // débogage : -1 = mesure réelle                     // cadran <-> applications (bouton BOOT)
void cadran_rafraichir();                   // sous le verrou LVGL
void cadran_detail_batterie();              // ouvre le détail de la batterie (sous le verrou LVGL)
int cadran_page_courante();
bool cadran_detail_visible();                 // 0 = heure ; -1 = cadran caché (applications)

/* --- Applications Cadrans et Ator (montre_applis.cpp, montre_ator.cpp) --- */
esp_brookesia::systems::phone::App *appli_cadrans();
esp_brookesia::systems::phone::App *appli_ator();
void applis_fermer();
const void *appli_active();                 // application Brookesia ouverte (nullptr = aucune)                       // ferme Cadrans ou Ator s'ils sont ouverts (verrou LVGL)
bool ator_ouvert();
// Un autre mode de l'application Ator (fourni par un composant à part). Quand un mode
// est ajouté, Ator s'ouvre sur un écran de départ à deux choix : « Avec le téléphone » (le
// compagnon) et ce mode ; le dernier choix est retenu (NVS « montre » / « ator_mode »).
struct AtorMode {
    const char *titre;                      // nom du mode sur l'écran de départ
    const char *detail;                     // une ligne sous le titre
    void (*ouvrir)(lv_obj_t *ecran);        // construit ses écrans sur « ecran » (verrou LVGL)
    void (*fermer)();                       // appelé à la fermeture d'Ator (verrou LVGL)
};
void ator_ajouter_mode(const AtorMode *mode);
int ator_mode_actif();                      // -1 aucun (écran de départ), 0 compagnon, 1 autre mode
void ator_choisir(int mode);                // comme un toucher sur l'écran de départ (verrou LVGL)
void ator_injecter(const uint8_t *octets, size_t longueur); // débogage : comme reçu par Bluetooth
void ator_simuler_connexion(bool connecte); // débogage : connexion simulée (sans Bluetooth)
void ator_ecran(int ecran);                 // 0 régime, 1 vitesse, 2 température (verrou LVGL)

/* --- Bluetooth (montre_ble.cpp) --- */
struct AtorMesures {
    bool regime_ok, vitesse_ok, temperature_ok, moteur;
    uint16_t regime;        // tr/min
    uint16_t vitesse;       // dixièmes de km/h
    int16_t temperature;    // dixièmes de °C
    uint16_t seuil;         // tr/min, 0 = jamais rouge
    uint16_t numero;
};
bool ator_decoder(const uint8_t *octets, size_t longueur, AtorMesures &m);
bool ble_demarrer();                        // pile NimBLE + annonce « Montre Ator »
void ble_arreter();                         // pile arrêtée complètement
bool ble_connecte();
bool ble_actif();                           // Pile Bluetooth du compagnon lancée
void ble_ecran_change(int ecran);           // notifie ETAT

/* --- AtorSpeed (montre_atorspeed.cpp : écran ; montre_obd.cpp : module OBD) --- */
enum class ObdEtat : uint8_t { ARRET, RECHERCHE, CONNEXION, CONTACT_COUPE, LECTURE, PERDU, OCCUPE };
struct ObdInfo {
    ObdEtat etat;
    bool regime_ok;
    uint16_t regime;        // tr/min
    uint32_t numero;        // nombre de lectures depuis l'ouverture
    int64_t recu_us;        // heure de la dernière lecture (esp_timer)
    float lectures_s;       // lectures par seconde (24 dernières)
    uint16_t duree_ms;      // durée de la dernière requête
    char protocole[8];      // réponse d'ATDPN (ex. « A3 » = ISO 9141-2, « A6 » = CAN 11 bits 500 k)
};
// Une autre application peut fournir sa propre boucle de lecture (sinon : 01 0C en
// boucle pour AtorSpeed). La recherche, la connexion, le module retenu et l'initialisation de
// l'ELM327 restent communs.
struct ObdLecteur {
    const char *nom_bluetooth;              // nom de la montre en Bluetooth (« AtorSpeed » par défaut)
    void (*boucle)(void *contexte);         // appelée une fois l'ELM327 prêt ; rend la main à la coupure
    void *contexte;
};
bool obd_demarrer(const ObdLecteur *lecteur = nullptr); // pile NimBLE (central) + tâche de lecture
void obd_arreter();                         // pile arrêtée complètement
// À n'utiliser que dans ObdLecteur::boucle (tâche de lecture) :
enum class ObdReponse : uint8_t { OK, DELAI, COUPE };
ObdReponse obd_commande(const char *cmd, char *rep, size_t taille, int ms); // une requête, attend « > »
void obd_attendre_invite(int ms);           // après un DELAI : laisse le module finir
bool obd_reinitialiser();                   // ATZ… de nouveau (module muet)
bool obd_arret_demande();                   // vrai : arrêt demandé ou liaison coupée
bool obd_pause(int ms);                     // faux si l'attente est interrompue (arrêt, coupure)
void obd_signaler(ObdEtat e);               // état vu par l'application (LECTURE, CONTACT_COUPE…)
void obd_compacter(const char *src, char *dst, size_t taille); // sans espaces, en majuscules
bool obd_sans_moteur(const char *compact);  // NO DATA, UNABLE TO CONNECT, ?, STOPPED…
bool obd_actif();
ObdInfo obd_info();
void obd_oublier_module();                  // oublie le module retenu (NVS)
bool obd_module_retenu();
void obd_filtre(const char *texte);         // essais : seulement les noms qui contiennent ce texte
const char *obd_filtre_actuel();
esp_brookesia::systems::phone::App *appli_atorspeed();
bool atorspeed_ouvert();
// Débogage (outil USB) : -1 = valeurs réelles
void atorspeed_amplitude(int a);             // volume du bip (0 à 9000 sur 32767), non gardé
void atorspeed_simuler(int regime, int etat); // etat : valeur d'ObdEtat, -1 = réel
void atorspeed_toucher();                   // comme un toucher de l'écran (seuil +250)
void atorspeed_regler(int seuil, int maximum); // -1 = inchangé ; gardé en NVS
void atorspeed_etat(char *texte, size_t taille);

/* --- Veille (montre_veille.cpp) --- */
void veille_demarrer(lv_display_t *display);
void veille_eteindre();
void veille_allumer();
bool veille_ecran_allume();
void veille_garder_allume(bool garder);     // débogage
void veille_suspendre(bool suspendre);      // écran toujours allumé (compagnon Ator ouvert)
// « Au poignet » : l'écran s'éteint au délai normal, mais l'application ouverte reste
// ouverte (pas de retour au cadran à l'extinction ni au rallumage) et le processeur ne passe pas
// en veille légère (le Bluetooth continue écran éteint).
void veille_poignet(bool actif);
bool veille_poignet_actif();
void veille_couper_aldo2(bool couper);      // essai : couper l'alimentation de l'écran en veille
void veille_essai_legere(uint32_t secondes); // débogage : veille légère forcée même sur USB
uint32_t veille_reveils();                  // nombre de rallumages depuis le démarrage
// Réveil par l'écran, écran éteint (NVS « montre » / « reveil_mode »).
// 0 = double appui (par défaut), 1 = simple appui (comme avant), 2 = jamais (boutons seuls).
uint8_t reveil_mode();
void definir_reveil_mode(uint8_t mode);
struct ReveilsJour {
    uint32_t bouton = 0;                    // rallumages par PWR ou BOOT aujourd'hui
    uint32_t ecran = 0;                     // rallumages par l'écran aujourd'hui
    uint32_t ignores = 0;                   // contacts ignorés écran éteint (pull, manche…)
};
ReveilsJour veille_reveils_jour();
// Débogage : doigt virtuel écran éteint ; durées en ms : contact, pause, contact… ; dx : glissement.
bool veille_contact_virtuel(const uint32_t *durees_ms, int nombre, int32_t dx);
void veille_journal_batterie();             // écrit tout de suite la ligne « Batterie : … » au journal
void veille_garder_historique();            // Historique de la batterie écrit en NVS (gardé au réveil)
void veille_historique_batterie();          // mesures des dernières 24 h (une toutes les 5 min)
// Sommeil profond, mise à l'heure de la nuit, état de la veille.
void veille_demarrage();                    // tout au début d'app_main (broches gardées, cause du réveil)
uint32_t sommeil_profond_min();             // NVS « montre » / « sommeil_min » : 30, 60, 120 (défaut), 240, 0 = jamais
void definir_sommeil_profond_min(uint32_t minutes);
bool heure_internet_jour();                 // NVS « montre » / « wifi_jour » : arrêt par défaut
void definir_heure_internet_jour(bool actif);
void veille_essai_profond(uint32_t secondes, bool veille_legere = false);   // débogage : sommeil profond tout de suite, minuterie
void veille_wifi_jour_maintenant();         // débogage : mise à l'heure de la nuit tout de suite
void veille_mesurer_maintenant();           // débogage : nouvelle période de mesure de la veille légère
struct VeilleInfos {
    int veille_pourcent = -1;               // part du temps en veille légère (depuis la mesure précédente)
    float sorties_s = -1.0f;                // sorties de veille légère par seconde
    uint32_t sommeil_min = 0;
    bool wifi_jour = false;
    bool wifi_jour_en_cours = false;
    int32_t eteint_depuis_s = -1;           // -1 : écran allumé
    uint32_t delai_allumage_ms = 0;         // durée du dernier rallumage
    const char *derniere_cause = "";
    const char *demarrage = "";
    uint32_t sommeils_profonds = 0;
    uint32_t veilles_total = 0;             // veilles légères depuis le démarrage
    uint32_t veilles_refusees = 0;          // refusées (une source de réveil déjà active)
    uint32_t veille_total_s = 0;            // temps total en veille légère depuis le démarrage
    uint32_t fronts_tactile = 0;            // fronts de la broche INT du tactile vus écran éteint
    int int_tactile = -1;                   // niveau de la broche INT maintenant (1 = repos)
};
VeilleInfos veille_infos();
// Statistiques des veilles légères (durées prévues, causes de réveil, temps éveillé).
void veille_diag(FILE *f);
// Économies écran éteint (bits : 1 broches, 2 sorties AXP2101, 4 tactile),
// gardées en NVS ; essai de cycles éteindre / rallumer ; signal TE de l'écran ; délai jusqu'à l'image.
uint8_t veille_eco();
void definir_veille_eco(uint8_t bits);
void veille_essai_cycles(int n);
const char *veille_resultat_cycles();
uint32_t veille_compter_te(uint32_t ms);
uint32_t veille_delai_image_ms();

/* --- Débogage par le port série (montre_debug.cpp) --- */
void debug_demarrer(lv_display_t *display);
// Commande ajoutée par un autre composant (« <nom> <arguments> » ; au plus 4).
// La fonction tourne dans la tâche de l'outil USB et écrit sa réponse avec printf.
void debug_ajouter_commande(const char *nom, void (*f)(const char *arg), const char *aide);
void debug_avec_lvgl(void (*f)());          // exécute f sous le verrou LVGL (écran réveillé)
void debug_toucher(int32_t x, int32_t y);   // doigt virtuel (comme « toucher x y »)
void debug_journal_muet(bool muet);         // coupe le journal pendant une longue sortie

} // namespace montre
