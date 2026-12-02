/*
 * Dessin des cadrans (le cadran principal et les aperçus de l'appli Cadrans).
 * Un cadran = un objet LVGL plein écran construit une fois, puis mis à jour :
 *  - cadrans numériques : textes des chiffres à segments ;
 *  - cadrans à aiguilles : lignes LVGL (lv_line) dont on recalcule les deux points,
 *    trotteuse à chaque seconde, heures et minutes à chaque minute.
 * Rien n'est mis à jour écran éteint (LVGL est arrêté pendant la veille).
 * Modèles : captures/propositions-cadrans/cadran-1.png à cadran-5.png.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "montre.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "bsp/esp-bsp.h"

LV_FONT_DECLARE(dseg7_150);

namespace montre {

namespace {

constexpr int32_t CX = BSP_LCD_H_RES / 2;   // 205
constexpr int32_t CY = BSP_LCD_V_RES / 2;   // 251
const char *const JOURS[] = {"DIM", "LUN", "MAR", "MER", "JEU", "VEN", "SAM"};

struct Aiguille {
    lv_obj_t *ligne = nullptr;
    lv_point_precise_t pts[2] = {};
    int32_t longueur = 0;
    int32_t queue = 0;      // contrepoids (longueur derrière le centre)
};

struct Segment {
    lv_obj_t *fantome = nullptr;
    lv_obj_t *valeur = nullptr;
};

} // namespace

struct Face {
    Style style;
    lv_obj_t *fond = nullptr;
    // numériques
    Segment jour, date, heure, secondes, heures2, minutes2;
    // à aiguilles
    Aiguille h, m, s;
    bool trotteuse = false;
    lv_obj_t *jour_txt = nullptr;
    lv_obj_t *date_txt = nullptr;
    lv_obj_t *fenetre_heure = nullptr;   // Mixte : heure en chiffres à segments
    lv_obj_t *jauge = nullptr;           // Sport : compteur de batterie
    lv_obj_t *jauge_txt = nullptr;
    int derniere_sec = -1;
    int derniere_min = -1;
    int derniere_batt = -2;
    std::vector<lv_point_precise_t> *index_pts = nullptr;
};

namespace {

lv_obj_t *texte(lv_obj_t *parent, const lv_font_t *police, uint32_t couleur)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, police, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

Segment segment(lv_obj_t *parent, const lv_font_t *police, const char *fantome, uint32_t c_fantome,
                uint32_t c_valeur, lv_align_t align, int32_t x, int32_t y)
{
    Segment s;
    s.fantome = texte(parent, police, c_fantome);
    lv_label_set_text(s.fantome, fantome);
    s.valeur = texte(parent, police, c_valeur);
    // Plus de chiffres fantômes « 88 » : seuls les
    // segments allumés sont visibles (Noir, LCD, Grand numérique).
    lv_obj_add_flag(s.fantome, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(s.fantome, align, x, y);
    lv_obj_align(s.valeur, align, x, y);
    return s;
}

// Trait radial (index) de r1 à r2 pour l'angle a (en degrés, 0 = 12 h, sens horaire).
lv_obj_t *trait(lv_obj_t *parent, Face *f, float a, int32_t r1, int32_t r2, int32_t largeur, uint32_t couleur)
{
    const float rad = a * 3.14159265f / 180.0f;
    f->index_pts->push_back({static_cast<lv_value_precise_t>(CX + r1 * sinf(rad)),
                             static_cast<lv_value_precise_t>(CY - r1 * cosf(rad))});
    f->index_pts->push_back({static_cast<lv_value_precise_t>(CX + r2 * sinf(rad)),
                             static_cast<lv_value_precise_t>(CY - r2 * cosf(rad))});
    lv_obj_t *l = lv_line_create(parent);
    lv_line_set_points(l, &(*f->index_pts)[f->index_pts->size() - 2], 2);
    lv_obj_set_style_line_width(l, largeur, LV_PART_MAIN);
    lv_obj_set_style_line_color(l, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_line_rounded(l, false, LV_PART_MAIN);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

void aiguille(lv_obj_t *parent, Aiguille &a, int32_t longueur, int32_t queue, int32_t largeur, uint32_t couleur)
{
    a.longueur = longueur;
    a.queue = queue;
    a.ligne = lv_line_create(parent);
    a.pts[0] = {CX, CY};
    a.pts[1] = {CX, CY - longueur};
    lv_line_set_points(a.ligne, a.pts, 2);
    lv_obj_set_style_line_width(a.ligne, largeur, LV_PART_MAIN);
    lv_obj_set_style_line_color(a.ligne, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_line_rounded(a.ligne, true, LV_PART_MAIN);
    lv_obj_remove_flag(a.ligne, LV_OBJ_FLAG_CLICKABLE);
}

void orienter(Aiguille &a, float degres)
{
    if (a.ligne == nullptr) {
        return;
    }
    const float rad = degres * 3.14159265f / 180.0f;
    const float sx = sinf(rad), cy = cosf(rad);
    a.pts[0] = {static_cast<lv_value_precise_t>(CX - a.queue * sx), static_cast<lv_value_precise_t>(CY + a.queue * cy)};
    a.pts[1] = {static_cast<lv_value_precise_t>(CX + a.longueur * sx),
                static_cast<lv_value_precise_t>(CY - a.longueur * cy)};
    lv_line_set_points(a.ligne, a.pts, 2);
}

lv_obj_t *rond(lv_obj_t *parent, int32_t diametre, uint32_t couleur, int32_t bord = 0, uint32_t c_bord = 0)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, diametre, diametre);
    lv_obj_set_pos(o, CX - diametre / 2, CY - diametre / 2);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(o, lv_color_hex(couleur), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    if (bord > 0) {
        lv_obj_set_style_border_width(o, bord, LV_PART_MAIN);
        lv_obj_set_style_border_color(o, lv_color_hex(c_bord), LV_PART_MAIN);
    }
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

void construire_numerique(Face *f, uint32_t fond, uint32_t seg, uint32_t fant)
{
    lv_obj_set_style_bg_color(f->fond, lv_color_hex(fond), LV_PART_MAIN);
    f->jour = segment(f->fond, &dseg14_40, "~~~", fant, seg, LV_ALIGN_TOP_LEFT, 52, 72);
    f->date = segment(f->fond, &dseg7_40, "88.88", fant, seg, LV_ALIGN_TOP_RIGHT, -52, 72);
    f->heure = segment(f->fond, &dseg7_104, "88:88", fant, seg, LV_ALIGN_CENTER, 0, -30);
    f->secondes = segment(f->fond, &dseg7_56, "88", fant, seg, LV_ALIGN_CENTER, 128, 74);
}

void construire_classique(Face *f)
{
    for (int i = 0; i < 60; ++i) {
        const bool gros = i % 5 == 0;
        trait(f->fond, f, i * 6.0f, gros ? 162 : 174, 184, gros ? 5 : 2, gros ? 0xFFFFFF : 0x7A7A7A);
    }
    f->jour_txt = texte(f->fond, &montserrat_fr_22, 0x9A9A9A);
    lv_obj_align(f->jour_txt, LV_ALIGN_CENTER, 0, -86);
    // Fenêtre de date à 3 h
    lv_obj_t *cadre = lv_obj_create(f->fond);
    lv_obj_remove_style_all(cadre);
    lv_obj_set_size(cadre, 46, 32);
    lv_obj_align(cadre, LV_ALIGN_CENTER, 128, 0);
    lv_obj_set_style_border_width(cadre, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(cadre, lv_color_hex(0xBFBFBF), LV_PART_MAIN);
    lv_obj_set_style_radius(cadre, 3, LV_PART_MAIN);
    f->date_txt = texte(cadre, &montserrat_fr_22, 0xFFFFFF);
    lv_obj_center(f->date_txt);
    aiguille(f->fond, f->h, 105, 14, 11, 0xFFFFFF);
    aiguille(f->fond, f->m, 150, 14, 8, 0xFFFFFF);
    aiguille(f->fond, f->s, 165, 38, 3, 0xFF9A1F);
    f->trotteuse = true;
    rond(f->fond, 16, 0xFF9A1F);
    rond(f->fond, 6, 0x000000);
}

void construire_sport(Face *f)
{
    // Fond noir (bleu nuit 0x0A1A30 avant) ; le cercle bleu reste.
    lv_obj_set_style_bg_color(f->fond, lv_color_black(), LV_PART_MAIN);
    lv_obj_t *cercle = rond(f->fond, 380, 0x000000, 2, 0x2E4D7A);
    lv_obj_set_style_bg_opa(cercle, LV_OPA_TRANSP, LV_PART_MAIN);
    for (int i = 0; i < 12; ++i) {
        if (i % 3 != 0) {
            trait(f->fond, f, i * 30.0f, 148, 170, 6, 0xFFFFFF);
        }
    }
    static const char *const CHIFFRES[4] = {"12", "3", "6", "9"};
    static const int32_t POS[4][2] = {{0, -147}, {147, 0}, {0, 147}, {-147, 0}};
    for (int i = 0; i < 4; ++i) {
        lv_obj_t *c = texte(f->fond, &lv_font_montserrat_40, 0xFFFFFF);
        lv_label_set_text(c, CHIFFRES[i]);
        lv_obj_align(c, LV_ALIGN_CENTER, POS[i][0], POS[i][1]);
    }
    f->jour_txt = texte(f->fond, &montserrat_fr_22, 0xB8C4D6);
    lv_obj_align(f->jour_txt, LV_ALIGN_CENTER, 0, -80);
    // Compteur de batterie
    f->jauge = lv_arc_create(f->fond);
    lv_obj_set_size(f->jauge, 66, 66);
    lv_obj_align(f->jauge, LV_ALIGN_CENTER, 0, 80);
    lv_arc_set_rotation(f->jauge, 270);
    lv_arc_set_bg_angles(f->jauge, 0, 360);
    lv_arc_set_range(f->jauge, 0, 100);
    lv_arc_set_value(f->jauge, 0);
    lv_obj_remove_style(f->jauge, nullptr, LV_PART_KNOB);
    lv_obj_remove_flag(f->jauge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(f->jauge, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_color(f->jauge, lv_color_hex(0x5A6F8E), LV_PART_MAIN);
    lv_obj_set_style_arc_width(f->jauge, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(f->jauge, lv_color_hex(0x3DD27A), LV_PART_INDICATOR);
    f->jauge_txt = texte(f->fond, &lv_font_montserrat_16, 0xFFFFFF);
    lv_obj_align(f->jauge_txt, LV_ALIGN_CENTER, 0, 80);
    aiguille(f->fond, f->h, 100, 14, 14, 0xFFFFFF);
    aiguille(f->fond, f->m, 150, 14, 11, 0xFFFFFF);
    aiguille(f->fond, f->s, 160, 40, 3, 0xE53935);
    f->trotteuse = true;
    rond(f->fond, 18, 0xE53935);
}

void construire_minimal(Face *f)
{
    for (int i = 0; i < 4; ++i) {
        trait(f->fond, f, i * 90.0f, 160, 185, 4, 0xBFBFBF);
    }
    aiguille(f->fond, f->h, 100, 0, 4, 0xE6E6E6);
    aiguille(f->fond, f->m, 150, 0, 3, 0xE6E6E6);
    rond(f->fond, 8, 0xBFBFBF);
}

void construire_mixte(Face *f)
{
    for (int i = 0; i < 12; ++i) {
        const bool gros = i % 3 == 0;
        trait(f->fond, f, i * 30.0f, gros ? 160 : 170, 184, gros ? 5 : 3, 0xFFFFFF);
    }
    f->jour_txt = texte(f->fond, &montserrat_fr_22, 0x9A9A9A);
    lv_obj_align(f->jour_txt, LV_ALIGN_CENTER, 0, -80);
    lv_obj_t *fenetre = lv_obj_create(f->fond);
    lv_obj_remove_style_all(fenetre);
    lv_obj_set_size(fenetre, 160, 50);
    lv_obj_align(fenetre, LV_ALIGN_CENTER, 0, 87);
    lv_obj_set_style_bg_color(fenetre, lv_color_black(), LV_PART_MAIN);   // 0x141414 avant
    lv_obj_set_style_bg_opa(fenetre, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(fenetre, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(fenetre, lv_color_hex(0x3A3A3A), LV_PART_MAIN);
    lv_obj_set_style_radius(fenetre, 10, LV_PART_MAIN);
    f->fenetre_heure = texte(fenetre, &dseg7_40, 0xFFFFFF);
    lv_obj_center(f->fenetre_heure);
    aiguille(f->fond, f->h, 105, 14, 10, 0xFFFFFF);
    aiguille(f->fond, f->m, 150, 14, 7, 0xFFFFFF);
    aiguille(f->fond, f->s, 165, 38, 3, 0x50AAFF);
    f->trotteuse = true;
    rond(f->fond, 16, 0x50AAFF);
}

void construire_grand(Face *f)
{
    f->heures2 = segment(f->fond, &dseg7_150, "88", 0x1C1C1C, 0xF5F5F5, LV_ALIGN_TOP_MID, 0, 40);
    f->minutes2 = segment(f->fond, &dseg7_150, "88", 0x2A1C08, 0xFF9A1F, LV_ALIGN_TOP_MID, 0, 222);
    f->jour = segment(f->fond, &dseg14_40, "~~~~~", 0x101010, 0x9A9A9A, LV_ALIGN_BOTTOM_MID, 0, -22);
}

} // namespace

Face *face_creer(lv_obj_t *parent, Style style)
{
    auto *f = new Face();
    f->style = style;
    f->index_pts = new std::vector<lv_point_precise_t>();
    f->index_pts->reserve(130);   // les lignes gardent un pointeur sur leurs points
    f->fond = lv_obj_create(parent);
    lv_obj_remove_style_all(f->fond);
    lv_obj_set_size(f->fond, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_set_style_bg_color(f->fond, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(f->fond, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_remove_flag(f->fond, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(f->fond, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(f->fond, LV_OBJ_FLAG_EVENT_BUBBLE);
    switch (style) {
    // LCD sur fond noir (gris-vert 0xA3AD8F avant), chiffres de la couleur de l'ancien fond.
    case Style::LCD: construire_numerique(f, 0x000000, 0xA3AD8F, 0x161A12); break;
    case Style::CLASSIQUE: construire_classique(f); break;
    case Style::SPORT: construire_sport(f); break;
    case Style::MINIMAL: construire_minimal(f); break;
    case Style::MIXTE: construire_mixte(f); break;
    case Style::GRAND: construire_grand(f); break;
    case Style::NOIR:
    default: construire_numerique(f, 0x000000, 0xE6E6E6, 0x161616); break;
    }
    lv_obj_add_event_cb(f->fond, [](lv_event_t *e) {
        auto *face = static_cast<Face *>(lv_event_get_user_data(e));
        delete face->index_pts;
        delete face;
    }, LV_EVENT_DELETE, f);
    return f;
}

lv_obj_t *face_objet(Face *f)
{
    return f->fond;
}

void face_maj(Face *f, bool valide, int batterie)
{
    if (f == nullptr) {
        return;
    }
    struct tm t = {};
    if (valide) {
        const time_t maintenant = time(nullptr);
        localtime_r(&maintenant, &t);
    }
    char txt[24];
    const bool nouvelle_sec = t.tm_sec != f->derniere_sec || !valide;
    const bool nouvelle_min = t.tm_min != f->derniere_min || f->derniere_min < 0;
    f->derniere_sec = t.tm_sec;

    // Cadrans numériques Noir / LCD
    if (f->heure.valeur != nullptr) {
        if (valide) {
            std::snprintf(txt, sizeof(txt), t.tm_hour < 10 ? "!%d:%02d" : "%02d:%02d", t.tm_hour, t.tm_min);
            lv_label_set_text(f->heure.valeur, txt);
            std::snprintf(txt, sizeof(txt), "%02d", t.tm_sec);
            lv_label_set_text(f->secondes.valeur, txt);
            lv_label_set_text(f->jour.valeur, JOURS[t.tm_wday % 7]);
            std::snprintf(txt, sizeof(txt), "%02d.%02d", t.tm_mday, t.tm_mon + 1);
            lv_label_set_text(f->date.valeur, txt);
        } else {
            lv_label_set_text(f->heure.valeur, "!!:!!");
            lv_label_set_text(f->secondes.valeur, "!!");
            lv_label_set_text(f->jour.valeur, "!!!");
            lv_label_set_text(f->date.valeur, "--.--");
        }
        return;
    }
    // Grand numérique
    if (f->heures2.valeur != nullptr) {
        if (nouvelle_min || !valide) {
            if (valide) {
                std::snprintf(txt, sizeof(txt), t.tm_hour < 10 ? "!%d" : "%02d", t.tm_hour);
                lv_label_set_text(f->heures2.valeur, txt);
                std::snprintf(txt, sizeof(txt), "%02d", t.tm_min);
                lv_label_set_text(f->minutes2.valeur, txt);
                std::snprintf(txt, sizeof(txt), "%s%02d", JOURS[t.tm_wday % 7], t.tm_mday);
                lv_label_set_text(f->jour.valeur, txt);
            } else {
                lv_label_set_text(f->heures2.valeur, "!!");
                lv_label_set_text(f->minutes2.valeur, "!!");
            }
            f->derniere_min = t.tm_min;
        }
        return;
    }
    // Cadrans à aiguilles
    if (!valide) {
        orienter(f->h, 300);
        orienter(f->m, 60);
        orienter(f->s, 0);
        return;
    }
    if (f->trotteuse && nouvelle_sec) {
        orienter(f->s, t.tm_sec * 6.0f);
    }
    if (nouvelle_min) {
        f->derniere_min = t.tm_min;
        orienter(f->m, t.tm_min * 6.0f);
        orienter(f->h, (t.tm_hour % 12) * 30.0f + t.tm_min * 0.5f);
        if (f->jour_txt != nullptr) {
            if (f->date_txt != nullptr) {
                lv_label_set_text(f->jour_txt, JOURS[t.tm_wday % 7]);
                std::snprintf(txt, sizeof(txt), "%d", t.tm_mday);
                lv_label_set_text(f->date_txt, txt);
            } else {
                std::snprintf(txt, sizeof(txt), "%s %d", JOURS[t.tm_wday % 7], t.tm_mday);
                lv_label_set_text(f->jour_txt, txt);
            }
        }
        if (f->fenetre_heure != nullptr) {
            std::snprintf(txt, sizeof(txt), t.tm_hour < 10 ? "!%d:%02d" : "%02d:%02d", t.tm_hour, t.tm_min);
            lv_label_set_text(f->fenetre_heure, txt);
        }
    }
    if (f->jauge != nullptr && batterie != f->derniere_batt) {
        f->derniere_batt = batterie;
        lv_arc_set_value(f->jauge, batterie >= 0 ? batterie : 0);
        if (batterie >= 0) {
            lv_label_set_text_fmt(f->jauge_txt, "%d%%", batterie);
        } else {
            lv_label_set_text(f->jauge_txt, "USB");
        }
    }
}

} // namespace montre
