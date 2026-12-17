/**
 * calculator_lcd.cpp — the on-device Calculator app (LVGL).
 *
 *   ┌ Basic Sci Prog ········ DEG ≡ ┐   mode pills; per-mode chips; history
 *   │                  12×(3+4)     │   the expression (dim once answered)
 *   │                        84     │   the answer, or the live preview
 *   ├───────────────────────────────┤
 *   │ 2nd (  )  Ans │ AC ⌫  %  ÷    │   Scientific: function block beside
 *   │ sin cos tan π │ 7  8  9  ×    │   the numpad on a wide screen, above
 *   │ …             │ …             │   it on a tall one
 *   └───────────────────────────────┘
 *
 * Programmer replaces the two text lines with the expression over HEX/DEC/
 * OCT/BIN rows (tap a row to type in that base) and the function block with
 * A–F and the bitwise keys. Basic on a wide screen puts the history beside the
 * numpad; elsewhere ≡ opens it over the app.
 *
 * Every key goes to calc::Calc, which owns the arithmetic and the editing
 * rules; this file draws its state. The Calc is file-static, so an evicted
 * app reopens on the same expression, history and memory. Sizes follow the
 * screen: the keys share the space left under the display, and every font is
 * picked from the height its row was given, so a 320x240 deck and an 800x480
 * panel both fill.
 *
 * A keyboard types into it: the display is the input group's focus, and its
 * LV_EVENT_KEY maps a key through Calc::keyFor.
 *
 * Mode, angle unit, base, word size and signedness persist under s.calc.*.
 */
#include "calculator_app.h"
#include "calc_engine.h"
#include "lcd.h"
#include "lcd_input.h"
#include "storage.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

using calc::Calc;
using calc::Mode;

const char* const APP_NAME = "Calculator";

/* ---- look & feel: the phone and partyline palette, keys in three weights ---- */

const uint32_t C_BG        = 0x101418;   /* app and keypad background */
const uint32_t C_DISPLAY   = 0x0B0F13;   /* the display panel */
const uint32_t C_RULE      = 0x232B33;
const uint32_t C_TEXT      = 0xF2F5F8;
const uint32_t C_SUB       = 0x9098A0;   /* the answered expression, the preview */
const uint32_t C_ACCENT    = 0x2563A0;   /* =, the chosen mode, latched 2nd/hyp */
const uint32_t C_ACCENT_DN = 0x1D4F80;
const uint32_t C_AMBER     = 0xE8A33A;   /* errors, the memory mark */
const uint32_t C_DIGIT     = 0x262E38;
const uint32_t C_DIGIT_DN  = 0x3A4654;
const uint32_t C_FN        = 0x1A2129;
const uint32_t C_FN_DN     = 0x2A3440;
const uint32_t C_FN_TXT    = 0xB8C7D6;
const uint32_t C_OP        = 0x1C3047;
const uint32_t C_OP_DN     = 0x284366;
const uint32_t C_OP_TXT    = 0x8CC4FF;
const uint32_t C_CLR_TXT   = 0xFF8A80;
const uint32_t C_OFF_TXT   = 0x3A4652;   /* a digit the base does not have */
const uint32_t C_ROW_SEL   = 0x16202B;   /* the base being typed in */

/* ---- the keys ---- */

enum KeyKind : uint8_t { K_DIGIT, K_FN, K_OP, K_EQ, K_CLR };
struct KeyDef { const char* id; KeyKind kind; };

const KeyDef NUMPAD[20] = {
    { "AC", K_CLR },   { "⌫", K_CLR },   { "%", K_FN },    { "÷", K_OP },
    { "7", K_DIGIT },  { "8", K_DIGIT }, { "9", K_DIGIT }, { "×", K_OP },
    { "4", K_DIGIT },  { "5", K_DIGIT }, { "6", K_DIGIT }, { "−", K_OP },
    { "1", K_DIGIT },  { "2", K_DIGIT }, { "3", K_DIGIT }, { "+", K_OP },
    { "±", K_DIGIT },  { "0", K_DIGIT }, { ".", K_DIGIT }, { "=", K_EQ },
};
const KeyDef SCI[20] = {
    { "2nd", K_FN },   { "(", K_FN },     { ")", K_FN },   { "Ans", K_FN },
    { "sin", K_FN },   { "cos", K_FN },   { "tan", K_FN }, { "pi", K_FN },
    { "ln", K_FN },    { "log", K_FN },   { "sqrt", K_FN }, { "^", K_FN },
    { "sq", K_FN },    { "recip", K_FN }, { "!", K_FN },   { "EE", K_FN },
    { "hyp", K_FN },   { "MC", K_FN },    { "MR", K_FN },  { "M+", K_FN },
};
const KeyDef PROG[20] = {
    { "A", K_DIGIT },  { "B", K_DIGIT },  { "C", K_DIGIT },   { "AND", K_FN },
    { "D", K_DIGIT },  { "E", K_DIGIT },  { "F", K_DIGIT },   { "OR", K_FN },
    { "<<", K_FN },    { ">>", K_FN },    { "NOT", K_FN },   { "XOR", K_FN },
    { "RoL", K_FN },   { "RoR", K_FN },   { "NAND", K_FN },  { "NOR", K_FN },
    { "(", K_FN },     { ")", K_FN },     { "mod", K_FN },   { "Ans", K_FN },
};

const int BASES[4] = { 16, 10, 8, 2 };
const char* const BASE_TAG[4] = { "HEX", "DEC", "OCT", "BIN" };
const char* const MODE_NAME[3] = { "Basic", "Sci", "Prog" };
const char* const MODE_KEY[3] = { "basic", "sci", "prog" };

/* ---- state ---- */

Calc           g_calc;
bool           g_loaded = false;
CalculatorApp* g_app = nullptr;

struct KeyObj { lv_obj_t* btn; lv_obj_t* lbl; const KeyDef* def; };
std::vector<KeyObj> g_keys;

lv_obj_t* s_root    = nullptr;
lv_obj_t* s_disp    = nullptr;   /* the display panel; also the keyboard's focus */
lv_obj_t* s_modeBtn[3] = {};
lv_obj_t* s_chipA   = nullptr;   /* DEG/RAD, or the word size */
lv_obj_t* s_chipB   = nullptr;   /* signed/unsigned */
lv_obj_t* s_memLbl  = nullptr;
lv_obj_t* s_histBtn = nullptr;
lv_obj_t* s_topBox  = nullptr;   /* the expression */
lv_obj_t* s_topLbl  = nullptr;
lv_obj_t* s_mainBox = nullptr;   /* the answer / preview (Basic, Scientific) */
lv_obj_t* s_mainLbl = nullptr;
lv_obj_t* s_baseRow[4] = {};
lv_obj_t* s_baseTag[4] = {};
lv_obj_t* s_baseBox[4] = {};
lv_obj_t* s_baseVal[4] = {};
lv_obj_t* s_histList = nullptr;  /* the side panel's or the overlay's list */
lv_obj_t* s_overlay = nullptr;
size_t    g_histShown = (size_t)-1;
std::string g_histTop;

/* Geometry, worked out once per build from the space the root was given. */
int g_bigBoxH = 0, g_smallBoxH = 0;
std::vector<const lv_font_t*> g_bigFonts, g_smallFonts, g_rowFonts;
const lv_font_t* g_keyFont  = nullptr;
const lv_font_t* g_fnFont   = nullptr;
const lv_font_t* g_barFont  = nullptr;
const lv_font_t* g_tagFont  = nullptr;
const lv_font_t* g_histFont = nullptr;
const lv_font_t* g_histSub  = nullptr;

/* ---- settings ---- */

void loadSettings()
{
    if (g_loaded) return;
    g_loaded = true;
    std::string m = storageGetStr("s.calc.mode", "basic");
    g_calc.setMode(m == "sci" ? Mode::SCI : m == "prog" ? Mode::PROG : Mode::BASIC);
    std::string a = storageGetStr("s.calc.angle", "deg");
    g_calc.setAngle(a == "rad" ? calc::Angle::RAD : a == "grad" ? calc::Angle::GRAD : calc::Angle::DEG);
    int w = storageGetInt("s.calc.word", 64);
    g_calc.setWord(w == 8 || w == 16 || w == 32 ? w : 64);
    int b = storageGetInt("s.calc.base", 10);
    g_calc.setBase(b == 2 || b == 8 || b == 16 ? b : 10);
    g_calc.setSigned(storageGetInt("s.calc.signed", 1) != 0);
}

/* ---- small builders ---- */

lv_obj_t* box(lv_obj_t* parent)
{
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

lv_obj_t* label(lv_obj_t* parent, const char* text, uint32_t color, const lv_font_t* font)
{
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(l, font, 0);
    return l;
}

void showIf(lv_obj_t* o, bool on)
{
    if (!o) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* Fonts from `top` px down to `bottom`, each a step smaller. */
std::vector<const lv_font_t*> ladder(int top, int bottom)
{
    std::vector<const lv_font_t*> v;
    int px = top;
    for (;;) {
        v.push_back(lcdFont(LcdFace::UI, px));
        if (px <= bottom) break;
        px = std::max(bottom, px * 82 / 100);
    }
    return v;
}

int textWidth(const char* text, const lv_font_t* f)
{
    lv_point_t sz;
    lv_text_get_size(&sz, text, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x;
}

/* The largest font of the ladder the text fits at; the smallest when none
 * does, and its box clips the start of the text away. */
const lv_font_t* fit(const std::vector<const lv_font_t*>& fonts, const char* text, int maxW)
{
    for (const lv_font_t* f : fonts) if (textWidth(text, f) <= maxW) return f;
    return fonts.back();
}

/* A one-line text box: the label sits at the right edge and a text too wide
 * for the box runs off its left side, so the end of what was typed shows. */
lv_obj_t* textBox(lv_obj_t* parent, lv_obj_t** lbl)
{
    lv_obj_t* b = box(parent);
    lv_obj_set_width(b, lv_pct(100));
    *lbl = lv_label_create(b);
    lv_label_set_text(*lbl, "");
    lv_obj_align(*lbl, LV_ALIGN_RIGHT_MID, 0, 0);
    return b;
}

void setText(lv_obj_t* lbl, lv_obj_t* boxObj, const std::string& text,
             const std::vector<const lv_font_t*>& fonts, uint32_t color)
{
    int maxW = lv_obj_get_content_width(boxObj);
    if (maxW <= 0) maxW = lv_obj_get_content_width(s_disp);
    lv_obj_set_style_text_font(lbl, fit(fonts, text.c_str(), maxW), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(color), 0);
    lv_label_set_text(lbl, text.c_str());
}

/* A pill in the display's top bar: the mode buttons and the setting chips. */
lv_obj_t* pill(lv_obj_t* parent, const char* text, lv_event_cb_t cb, void* ud, bool outlined)
{
    lv_obj_t* b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, LV_SIZE_CONTENT, lv_pct(100));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(b, lcdPx(6), 0);
    if (outlined) {
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(C_RULE), 0);
    }
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_ACCENT), LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_FN_DN), LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b, lcdPx(3));
    lv_obj_t* l = label(b, text, C_SUB, g_barFont);
    lv_obj_set_style_text_color(l, lv_color_hex(C_TEXT), LV_STATE_CHECKED);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

void pillText(lv_obj_t* b, const char* text)
{
    lv_obj_t* l = lv_obj_get_child(b, 0);
    if (strcmp(lv_label_get_text(l), text)) lv_label_set_text(l, text);
}

void setChecked(lv_obj_t* o, bool on)
{
    if (!o) return;
    if (on) lv_obj_add_state(o, LV_STATE_CHECKED);
    else    lv_obj_remove_state(o, LV_STATE_CHECKED);
    /* a pill's label follows its button's state */
    if (lv_obj_get_child_count(o)) {
        lv_obj_t* l = lv_obj_get_child(o, 0);
        if (on) lv_obj_add_state(l, LV_STATE_CHECKED);
        else    lv_obj_remove_state(l, LV_STATE_CHECKED);
    }
}

void refresh();
void buildUi();

/* ---- events ---- */

void onKey(lv_event_t* e)
{
    const KeyDef* def = (const KeyDef*)lv_event_get_user_data(e);
    if (s_overlay) return;
    g_calc.press(def->id);
    refresh();
}

/* Holding ⌫ clears the lot. */
void onKeyHold(lv_event_t*)
{
    g_calc.press("AC");
    refresh();
}

void closeHistory();

/* A typed key. Esc is left alone: the shell takes it as Back. */
void onTyped(lv_event_t* e)
{
    uint32_t k = lv_event_get_key(e);
    const char* id = g_calc.keyFor(k);
    if (!id) return;
    if (s_overlay) closeHistory();
    if (!g_calc.keyEnabled(id)) return;
    g_calc.press(id);
    refresh();
}

void onMode(lv_event_t* e)
{
    void* m = lv_event_get_user_data(e);
    if ((int)(intptr_t)m == (int)g_calc.mode) return;
    /* the rebuild deletes this pill, so it runs once the event has returned,
     * and the mode changes with it: no refresh sees one mode's widgets with
     * the other's state */
    lv_async_call([](void* ud) {
        int mode = (int)(intptr_t)ud;
        if (!s_root || mode == (int)g_calc.mode) return;
        g_calc.setMode((Mode)mode);
        storageSet("s.calc.mode", MODE_KEY[mode]);
        buildUi();
    }, m);
}

void onChipA(lv_event_t*)
{
    if (g_calc.prog()) {
        int w = g_calc.word == 64 ? 32 : g_calc.word == 32 ? 16 : g_calc.word == 16 ? 8 : 64;
        g_calc.setWord(w);
        storageSet("s.calc.word", w);
    } else {
        /* DEG → RAD → GRAD → DEG */
        calc::Angle next = g_calc.angle == calc::Angle::DEG ? calc::Angle::RAD
                         : g_calc.angle == calc::Angle::RAD ? calc::Angle::GRAD : calc::Angle::DEG;
        g_calc.setAngle(next);
        storageSet("s.calc.angle", next == calc::Angle::RAD ? "rad" : next == calc::Angle::GRAD ? "grad" : "deg");
    }
    refresh();
}

void onChipB(lv_event_t*)
{
    g_calc.setSigned(!g_calc.sgn);
    storageSet("s.calc.signed", g_calc.sgn ? 1 : 0);
    refresh();
}

void onBaseRow(lv_event_t* e)
{
    int b = BASES[(int)(intptr_t)lv_event_get_user_data(e)];
    if (b == g_calc.base) return;
    g_calc.setBase(b);
    storageSet("s.calc.base", b);
    refresh();
}

/* After the tapped row's event has returned, since closing the overlay or
 * rebuilding for another mode deletes that row. */
void recallLater(void* ud)
{
    size_t i = (size_t)(intptr_t)ud;
    if (!s_root || i >= g_calc.history.size()) return;
    bool modeChange = (g_calc.history[i].mode == Mode::PROG) != g_calc.prog();
    g_calc.recall(i);
    closeHistory();
    if (modeChange) {
        storageSet("s.calc.mode", MODE_KEY[(int)g_calc.mode]);
        buildUi();
        return;
    }
    refresh();
}

void onRecall(lv_event_t* e)
{
    lv_async_call(recallLater, lv_event_get_user_data(e));
}

void onClearHistory(lv_event_t*)
{
    g_calc.clearHistory();
    refresh();
}

void focusDisplay(lv_timer_t*)
{
    if (s_disp && g_app && g_app->inputGroup()) lv_group_focus_obj(s_disp);
}

/* ---- history ---- */

void fillHistory()
{
    if (!s_histList) return;
    const std::string top = g_calc.history.empty() ? "" : g_calc.history[0].expr + g_calc.history[0].result;
    if (g_histShown == g_calc.history.size() && g_histTop == top) return;
    g_histShown = g_calc.history.size();
    g_histTop = top;
    lv_obj_clean(s_histList);
    if (g_calc.history.empty()) {
        lv_obj_t* l = label(s_histList, "No calculations yet", C_SUB, g_histSub);
        lv_obj_set_style_pad_all(l, lcdPx(8), 0);
        return;
    }
    for (size_t i = 0; i < g_calc.history.size(); i++) {
        const calc::HistoryEntry& h = g_calc.history[i];
        lv_obj_t* r = lv_button_create(s_histList);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_set_style_pad_hor(r, lcdPx(8), 0);
        lv_obj_set_style_pad_ver(r, lcdPx(5), 0);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(C_RULE), 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_bg_color(r, lv_color_hex(C_FN_DN), LV_STATE_PRESSED);
        lv_obj_add_event_cb(r, onRecall, LV_EVENT_SHORT_CLICKED, (void*)(intptr_t)i);
        lv_obj_t* e = label(r, calc::group(h.expr, h.mode == Mode::PROG, h.base).c_str(), C_SUB, g_histSub);
        lv_label_set_long_mode(e, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(e, lv_pct(100));
        lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_RIGHT, 0);
        std::string res = "= " + h.result;
        if (h.mode == Mode::PROG && h.base != 10) res += h.base == 16 ? "  hex" : h.base == 8 ? "  oct" : "  bin";
        lv_obj_t* v = label(r, res.c_str(), C_TEXT, g_histFont);
        lv_label_set_long_mode(v, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(v, lv_pct(100));
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    }
}

lv_obj_t* historyList(lv_obj_t* parent)
{
    lv_obj_t* l = lv_obj_create(parent);
    lv_obj_remove_style_all(l);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_flex_grow(l, 1);
    lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    g_histShown = (size_t)-1;
    return l;
}

/* A header over a history list: a title, Clear, and (for the overlay) close. */
void historyHeader(lv_obj_t* parent, bool closable)
{
    lv_obj_t* h = box(parent);
    lv_obj_set_size(h, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(h, lcdPx(8), 0);
    lv_obj_set_style_pad_ver(h, lcdPx(4), 0);
    lv_obj_set_style_pad_column(h, lcdPx(10), 0);
    lv_obj_set_style_border_side(h, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(h, 1, 0);
    lv_obj_set_style_border_color(h, lv_color_hex(C_RULE), 0);
    lv_obj_t* t = label(h, "History", C_TEXT, g_barFont);
    lv_obj_set_flex_grow(t, 1);
    lv_obj_t* clr = lv_button_create(h);
    lv_obj_remove_style_all(clr);
    lv_obj_set_size(clr, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_ext_click_area(clr, lcdPx(6));
    label(clr, LV_SYMBOL_TRASH, C_SUB, g_barFont);
    lv_obj_add_event_cb(clr, onClearHistory, LV_EVENT_CLICKED, nullptr);
    if (closable) {
        lv_obj_t* x = lv_button_create(h);
        lv_obj_remove_style_all(x);
        lv_obj_set_size(x, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_ext_click_area(x, lcdPx(6));
        label(x, LV_SYMBOL_CLOSE, C_SUB, g_barFont);
        /* closing deletes this button, so after its event has returned */
        lv_obj_add_event_cb(x, [](lv_event_t*) { lv_async_call([](void*) { closeHistory(); }, nullptr); },
                            LV_EVENT_CLICKED, nullptr);
    }
}

void openHistory(lv_event_t*)
{
    if (s_overlay || !s_root) return;
    s_overlay = box(s_root);
    lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);   /* nothing under it takes a tap */
    lv_obj_set_size(s_overlay, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(s_overlay, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(s_overlay, LV_FLEX_FLOW_COLUMN);
    historyHeader(s_overlay, true);
    s_histList = historyList(s_overlay);
    fillHistory();
}

void closeHistory()
{
    if (!s_overlay) return;
    lv_obj_delete(s_overlay);
    s_overlay = nullptr;
    s_histList = nullptr;
}

/* ---- refresh: draw the engine's state ---- */

void refreshKeys()
{
    for (KeyObj& k : g_keys) {
        const char* id = k.def->id;
        bool on = g_calc.keyEnabled(id) && !(g_calc.prog() && !strcmp(id, "%"));
        if (on) lv_obj_remove_state(k.btn, LV_STATE_DISABLED);
        else    lv_obj_add_state(k.btn, LV_STATE_DISABLED);
        bool latched = (!strcmp(id, "2nd") && g_calc.inv) || (!strcmp(id, "hyp") && g_calc.hyp);
        if (latched) lv_obj_add_state(k.btn, LV_STATE_CHECKED);
        else         lv_obj_remove_state(k.btn, LV_STATE_CHECKED);
        if (k.def->kind == K_FN) {
            const char* now = g_calc.keyLabel(id);
            if (strcmp(lv_label_get_text(k.lbl), now)) lv_label_set_text(k.lbl, now);
        }
    }
}

void refresh()
{
    if (!s_disp) return;
    for (int i = 0; i < 3; i++) setChecked(s_modeBtn[i], (int)g_calc.mode == i);
    if (g_calc.prog()) {
        char w[12];
        snprintf(w, sizeof w, "%d-bit", g_calc.word);
        pillText(s_chipA, w);
        pillText(s_chipB, g_calc.sgn ? "signed" : "unsigned");
    } else if (s_chipA) {
        pillText(s_chipA, g_calc.angle == calc::Angle::RAD ? "RAD" : g_calc.angle == calc::Angle::GRAD ? "GRAD" : "DEG");
    }
    showIf(s_memLbl, g_calc.memory != 0 && !g_calc.prog());

    std::string ex = g_calc.exprText();
    if (g_calc.prog()) {
        if (!g_calc.error.empty()) setText(s_topLbl, s_topBox, g_calc.error, g_bigFonts, C_AMBER);
        else setText(s_topLbl, s_topBox, ex.empty() ? "0" : ex, g_bigFonts, g_calc.done ? C_SUB : C_TEXT);
        uint64_t v = g_calc.progValue();
        for (int i = 0; i < 4; i++) {
            bool sel = BASES[i] == g_calc.base;
            lv_obj_set_style_bg_opa(s_baseRow[i], sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_style_text_color(s_baseTag[i], lv_color_hex(sel ? C_OP_TXT : C_SUB), 0);
            setText(s_baseVal[i], s_baseBox[i], g_calc.fmtInt(v, BASES[i]), g_rowFonts, sel ? C_TEXT : C_SUB);
        }
    } else {
        /* typing: the expression large, its preview small under it;
         * answered: the expression small and dim, the answer large */
        bool answered = g_calc.done;
        lv_obj_set_height(s_topBox, answered ? g_smallBoxH : g_bigBoxH);
        lv_obj_set_height(s_mainBox, answered ? g_bigBoxH : g_smallBoxH);
        lv_obj_update_layout(s_disp);
        if (answered) {
            setText(s_topLbl, s_topBox, ex + " =", g_smallFonts, C_SUB);
            setText(s_mainLbl, s_mainBox, g_calc.result, g_bigFonts, C_TEXT);
        } else {
            setText(s_topLbl, s_topBox, ex.empty() ? "0" : ex, g_bigFonts, C_TEXT);
            if (!g_calc.error.empty()) setText(s_mainLbl, s_mainBox, g_calc.error, g_smallFonts, C_AMBER);
            else setText(s_mainLbl, s_mainBox, g_calc.preview(), g_smallFonts, C_SUB);
        }
    }
    refreshKeys();
    fillHistory();
}

/* ---- build ---- */

void styleKey(lv_obj_t* b, KeyKind kind)
{
    uint32_t bg = C_DIGIT, dn = C_DIGIT_DN, tc = C_TEXT;
    switch (kind) {
    case K_FN:  bg = C_FN;     dn = C_FN_DN;     tc = C_FN_TXT;  break;
    case K_OP:  bg = C_OP;     dn = C_OP_DN;     tc = C_OP_TXT;  break;
    case K_EQ:  bg = C_ACCENT; dn = C_ACCENT_DN; tc = 0xFFFFFF;  break;
    case K_CLR: bg = C_FN;     dn = C_FN_DN;     tc = C_CLR_TXT; break;
    default: break;
    }
    lv_obj_set_style_radius(b, lcdPx(6), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(dn), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_ACCENT), LV_STATE_CHECKED);
    lv_obj_set_style_text_color(b, lv_color_hex(tc), 0);
    lv_obj_set_style_text_color(b, lv_color_hex(0xFFFFFF), LV_STATE_CHECKED);
    lv_obj_set_style_text_color(b, lv_color_hex(C_OFF_TXT), LV_STATE_DISABLED);
}

/* A block of 4 columns × 5 rows of keys. */
lv_obj_t* keyBlock(lv_obj_t* parent, const KeyDef (&defs)[20], int gap)
{
    lv_obj_t* blk = box(parent);
    lv_obj_set_flex_flow(blk, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(blk, gap, 0);
    for (int r = 0; r < 5; r++) {
        lv_obj_t* row = box(blk);
        lv_obj_set_width(row, lv_pct(100));
        lv_obj_set_flex_grow(row, 1);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(row, gap, 0);
        for (int c = 0; c < 4; c++) {
            const KeyDef* d = &defs[r * 4 + c];
            lv_obj_t* b = lv_button_create(row);
            lv_obj_remove_style_all(b);
            lv_obj_set_height(b, lv_pct(100));
            lv_obj_set_flex_grow(b, 1);
            styleKey(b, d->kind);
            lv_obj_t* l;
            if (!strcmp(d->id, "⌫")) l = label(b, LV_SYMBOL_BACKSPACE, C_TEXT, g_fnFont);
            else l = label(b, g_calc.keyLabel(d->id), C_TEXT, d->kind == K_FN ? g_fnFont : g_keyFont);
            /* the label takes its colour from the button's state */
            lv_obj_remove_local_style_prop(l, LV_STYLE_TEXT_COLOR, 0);
            lv_obj_center(l);
            lv_obj_add_event_cb(b, onKey, LV_EVENT_SHORT_CLICKED, (void*)d);
            if (!strcmp(d->id, "⌫")) lv_obj_add_event_cb(b, onKeyHold, LV_EVENT_LONG_PRESSED, nullptr);
            g_keys.push_back({ b, l, d });
        }
    }
    return blk;
}

void buildUi()
{
    if (!s_root) return;
    closeHistory();
    lv_obj_clean(s_root);
    g_keys.clear();
    s_histList = nullptr;
    s_chipA = s_chipB = s_memLbl = s_histBtn = nullptr;
    s_mainBox = s_mainLbl = nullptr;
    for (int i = 0; i < 4; i++) s_baseRow[i] = s_baseTag[i] = s_baseBox[i] = s_baseVal[i] = nullptr;

    /* the space this build fills: the root's, or the whole panel once
     * fullscreen has taken the status bar's rows */
    lv_obj_update_layout(s_root);
    int W = lv_obj_get_content_width(s_root), H = lv_obj_get_content_height(s_root);
    int dw = 0, dh = 0;
    lcdDisplaySize(&dw, &dh);
    if (dh < 300) H = std::max(H, dh);
    bool prog = g_calc.prog(), basic = g_calc.mode == Mode::BASIC;
    bool wide = W >= H * 9 / 10;
    int gap = std::max(2, W / 160);
    int dispH = H * (prog ? 46 : 31) / 100;
    int barH = std::max(lcdPx(18), dispH / 5);
    int rows = wide || basic ? 5 : 10;
    int padsH = gap * (rows + 1);
    int keyH = (H - dispH - padsH) / rows;
    int cols = wide && !basic ? 8 : 4;
    int keypadW = wide && basic ? W * 58 / 100 : W;
    int keyW = (keypadW - gap * (cols + 1)) / cols;

    g_barFont  = lcdFont(LcdFace::UI, std::max(lcdPx(12), barH * 60 / 100));
    g_keyFont  = lcdFont(LcdFace::UI, std::min(keyH * 50 / 100, keyW * 50 / 100));
    /* the function keys' face: the largest at which "cosh⁻¹" still fits */
    std::vector<const lv_font_t*> fl = ladder(std::min(keyH * 42 / 100, keyW * 45 / 100), 10);
    g_fnFont   = fit(fl, "cosh⁻¹", keyW - 2 * gap);
    g_histFont = lcdFont(LcdFace::UI, std::max(lcdPx(14), H / 14));
    g_histSub  = lcdFont(LcdFace::UI, std::max(lcdPx(12), H / 20));

    int content = dispH - barH - gap * 3;
    if (prog) {
        int rowH = content * 18 / 100;
        g_bigBoxH = content - 4 * rowH;
        g_bigFonts = ladder(g_bigBoxH * 78 / 100, 12);
        /* the proportional face, then the pixel mono faces a 64-bit BIN needs */
        g_rowFonts = ladder(rowH * 85 / 100, 14);
        g_rowFonts.push_back(lcdFont(LcdFace::MONO, 8));
        g_rowFonts.push_back(lcdFont(LcdFace::MONO, 6));
        g_tagFont = lcdFont(rowH < 18 ? LcdFace::MONO : LcdFace::UI, std::max(8, rowH * 55 / 100));
    } else {
        g_bigBoxH = content * 60 / 100;
        g_smallBoxH = content - g_bigBoxH;
        g_bigFonts = ladder(g_bigBoxH * 80 / 100, 14);
        g_smallFonts = ladder(g_smallBoxH * 72 / 100, 12);
    }

    /* ---- the display ---- */
    s_disp = box(s_root);
    lv_obj_add_flag(s_disp, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(s_disp, lv_pct(100), dispH);
    lv_obj_set_flex_flow(s_disp, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(s_disp, lv_color_hex(C_DISPLAY), 0);
    lv_obj_set_style_bg_opa(s_disp, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(s_disp, gap * 2, 0);
    lv_obj_set_style_pad_ver(s_disp, gap, 0);
    lv_obj_set_style_pad_row(s_disp, gap, 0);
    lv_obj_set_style_border_side(s_disp, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(s_disp, 1, 0);
    lv_obj_set_style_border_color(s_disp, lv_color_hex(C_RULE), 0);
    if (g_app->inputGroup()) lv_group_add_obj(g_app->inputGroup(), s_disp);
    lv_obj_add_event_cb(s_disp, onTyped, LV_EVENT_KEY, nullptr);

    lv_obj_t* bar = box(s_disp);
    lv_obj_set_size(bar, lv_pct(100), barH);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bar, lcdPx(3), 0);
    for (int i = 0; i < 3; i++) s_modeBtn[i] = pill(bar, MODE_NAME[i], onMode, (void*)(intptr_t)i, false);
    lv_obj_t* spacer = box(bar);
    lv_obj_set_flex_grow(spacer, 1);
    s_memLbl = label(bar, "M", C_AMBER, g_barFont);
    lv_obj_set_style_pad_right(s_memLbl, lcdPx(4), 0);
    if (prog) {
        s_chipA = pill(bar, "64-bit", onChipA, nullptr, true);
        s_chipB = pill(bar, "signed", onChipB, nullptr, true);
    } else if (!basic) {
        s_chipA = pill(bar, "DEG", onChipA, nullptr, true);
    }
    if (!(wide && basic)) {
        s_histBtn = pill(bar, LV_SYMBOL_LIST, openHistory, nullptr, false);
    }

    s_topBox = textBox(s_disp, &s_topLbl);
    if (prog) {
        lv_obj_set_height(s_topBox, g_bigBoxH);
        for (int i = 0; i < 4; i++) {
            lv_obj_t* r = box(s_disp);
            lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_width(r, lv_pct(100));
            lv_obj_set_flex_grow(r, 1);
            lv_obj_set_style_radius(r, lcdPx(4), 0);
            lv_obj_set_style_bg_color(r, lv_color_hex(C_ROW_SEL), 0);
            lv_obj_set_style_pad_hor(r, lcdPx(4), 0);
            lv_obj_set_style_pad_column(r, lcdPx(6), 0);
            lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_add_event_cb(r, onBaseRow, LV_EVENT_CLICKED, (void*)(intptr_t)i);
            s_baseRow[i] = r;
            s_baseTag[i] = label(r, BASE_TAG[i], C_SUB, g_tagFont);
            /* a value too long even in the smallest face loses its high
             * digits under the tag's edge, not the tag */
            s_baseBox[i] = textBox(r, &s_baseVal[i]);
            lv_obj_set_height(s_baseBox[i], lv_pct(100));
            lv_obj_set_flex_grow(s_baseBox[i], 1);
        }
    } else {
        s_mainBox = textBox(s_disp, &s_mainLbl);
    }

    /* ---- the keys ---- */
    lv_obj_t* pad = box(s_root);
    lv_obj_set_width(pad, lv_pct(100));
    lv_obj_set_flex_grow(pad, 1);
    lv_obj_set_flex_flow(pad, wide ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(pad, gap, 0);
    lv_obj_set_style_pad_gap(pad, gap, 0);

    if (basic && wide) {
        lv_obj_t* side = box(pad);
        lv_obj_set_height(side, lv_pct(100));
        lv_obj_set_flex_grow(side, 42);
        lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_bg_color(side, lv_color_hex(C_DISPLAY), 0);
        lv_obj_set_style_bg_opa(side, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(side, lcdPx(6), 0);
        lv_obj_set_style_clip_corner(side, true, 0);
        historyHeader(side, false);
        s_histList = historyList(side);
    }
    if (!basic) {
        lv_obj_t* blk = keyBlock(pad, prog ? PROG : SCI, gap);
        if (wide) { lv_obj_set_height(blk, lv_pct(100)); lv_obj_set_flex_grow(blk, 1); }
        else      { lv_obj_set_width(blk, lv_pct(100)); lv_obj_set_flex_grow(blk, 1); }
    }
    lv_obj_t* num = keyBlock(pad, NUMPAD, gap);
    if (wide) { lv_obj_set_height(num, lv_pct(100)); lv_obj_set_flex_grow(num, basic ? 58 : 1); }
    else      { lv_obj_set_width(num, lv_pct(100)); lv_obj_set_flex_grow(num, 1); }

    lv_obj_update_layout(s_root);
    refresh();
    lv_timer_t* t = lv_timer_create(focusDisplay, 40, nullptr);
    lv_timer_set_repeat_count(t, 1);
}

}  // namespace

CalculatorApp::CalculatorApp() : LcdApp({ .name = APP_NAME, .iconBasename = "calculator" }) {}

void CalculatorApp::onCreate(lv_obj_t* root)
{
    g_app = this;
    s_root = root;
    loadSettings();
    lv_obj_set_style_bg_color(root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    /* a keypad wants every row a deck's 240 lines have */
    int w = 0, h = 0;
    lcdDisplaySize(&w, &h);
    if (h < 300) setFullscreen(true);
    buildUi();
}

void CalculatorApp::onShow()
{
    refresh();
    lv_timer_t* t = lv_timer_create(focusDisplay, 40, nullptr);
    lv_timer_set_repeat_count(t, 1);
}

bool CalculatorApp::onBack()
{
    if (s_overlay) { closeHistory(); return true; }
    return false;
}

void CalculatorApp::onClose()
{
    s_overlay = nullptr;
    s_histList = nullptr;
    s_disp = nullptr;
    s_root = nullptr;
    g_keys.clear();
}
