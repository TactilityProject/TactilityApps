#pragma once

#include <lvgl.h>
#include <lvgl/fonts.h>

#include <algorithm>
#include <cstdint>

// ---------------------------------------------------------------------------
// MidiController UI kit
//
// Instrument UI in design pixels that scale with the display (see Metrics).
// The global LVGL theme (Material) styles every button/container with
// focus-ring margins, large paddings, pill radii and its own colours, so all widgets are created through these helpers, which reset
// those theme defaults back to the stock values the layouts are written for.
//
// Layout metrics are deliberately shared: every view uses the same row height,
// padding, gap and control widths so the transport/control rows look identical
// from one mode to the next.
// ---------------------------------------------------------------------------

// --- Palette ---------------------------------------------------------------

static inline lv_color_t MC_BG()       { return lv_color_hex(0x080C12); }  // view background
static inline lv_color_t MC_PANEL()    { return lv_color_hex(0x0A0C14); }  // row / control strip
static inline lv_color_t MC_SURFACE()  { return lv_color_hex(0x1A2A40); }  // raised cells / keys
static inline lv_color_t MC_BTN()      { return lv_color_hex(0x2F3237); }  // neutral button
static inline lv_color_t MC_BTN_ALT()  { return lv_color_hex(0x222233); }  // back / secondary button
static inline lv_color_t MC_LABEL()    { return lv_color_hex(0x666688); }  // captions
static inline lv_color_t MC_VALUE()    { return lv_color_hex(0x00DFFF); }  // readouts
static inline lv_color_t MC_PRIMARY()  { return lv_color_hex(0x00DFFF); }  // accent / highlight
static inline lv_color_t MC_OK()       { return lv_color_hex(0x00AA44); }  // play / start
static inline lv_color_t MC_STOP()     { return lv_color_hex(0xFF2020); }  // stop / recording
static inline lv_color_t MC_TEXT()     { return lv_color_white(); }

// --- Metrics ---------------------------------------------------------------
//
// The layouts are designed in pixels for the 1204x619 content area of the M5Stack Tab5.
// mcLayoutInit() derives the scale from the content area of the app, so smaller displays get
// proportionally smaller widgets. The design sizes are minimums: a widget grows when its text
// needs more room, and rows wrap onto another line instead of running off the display.

constexpr int MC_ROW_H    = 88;                              // transport/control row height
constexpr int MC_ROW_PAD  = 12;                              // row inner padding
constexpr int MC_ROW_GAP  = 12;                              // gap between row children
constexpr int MC_BTN_H    = MC_ROW_H - 2 * MC_ROW_PAD;       // 64
constexpr int MC_HDR_H    = 88;                              // header row
constexpr int MC_STATUS_H = 56;                              // bottom status strip

// Control widths (shared tiers - pick the smallest that fits the row).
constexpr int MC_W_XS  = 80;
constexpr int MC_W_S   = 88;
constexpr int MC_W_M   = 112;
constexpr int MC_W_L   = 144;
constexpr int MC_W_XL  = 176;
constexpr int MC_W_XXL = 224;

// Readout-label widths.
constexpr int MC_LBL_S = 96;
constexpr int MC_LBL_M = 144;
constexpr int MC_LBL_L = 176;
constexpr int MC_LBL_XL = 224;

constexpr int MC_DESIGN_W = 1204;
constexpr int MC_DESIGN_H = 619;

struct McLayout {
    int32_t contentW = MC_DESIGN_W;
    int32_t contentH = MC_DESIGN_H;
    int32_t scaleX = 1000;      // per mille of the design size
    int32_t scaleY = 1000;
    int32_t minControlH = 0;    // smallest control height that still fits the small text
};

inline McLayout mcLayout;

// Call before building a view: lays out the content area and takes the scale from its size.
static inline void mcLayoutInit(lv_obj_t* contentArea) {
    lv_obj_update_layout(contentArea);
    int32_t w = lv_obj_get_content_width(contentArea);
    int32_t h = lv_obj_get_content_height(contentArea);
    if (w <= 0 || h <= 0) {
        w = lv_display_get_horizontal_resolution(nullptr);
        h = lv_display_get_vertical_resolution(nullptr);
    }
    mcLayout.contentW = w;
    mcLayout.contentH = h;
    mcLayout.scaleX = std::clamp<int32_t>(w * 1000 / MC_DESIGN_W, 1, 1000);
    mcLayout.scaleY = std::clamp<int32_t>(h * 1000 / MC_DESIGN_H, 1, 1000);
    mcLayout.minControlH = lv_font_get_line_height(lvgl_get_text_font(FONT_SIZE_SMALL)) * 7 / 4;
}

// Horizontal design size to pixels
static inline int32_t mcX(int32_t px) { return px * mcLayout.scaleX / 1000; }
// Vertical design size to pixels
static inline int32_t mcY(int32_t px) { return px * mcLayout.scaleY / 1000; }
// Design size of something round or square (radius, stroke, dot) to pixels
static inline int32_t mcS(int32_t px) {
    int32_t s = px * std::min(mcLayout.scaleX, mcLayout.scaleY) / 1000;
    return (px > 0 && s < 1) ? 1 : s;
}
// Control height: the design height, but never too low for the text inside
static inline int32_t mcCtrlH(int32_t px) { return std::max(mcY(px), mcLayout.minControlH); }
static inline int32_t mcBtnH() { return mcCtrlH(MC_BTN_H); }

// True on small displays (about 600x310 content or less): views leave out what doesn't fit there
static inline bool mcCompact() { return mcLayout.scaleX < 500 || mcLayout.scaleY < 500; }

// The design width as a minimum: the widget is wider when its content needs it
static inline void mcSetW(lv_obj_t* obj, int32_t w) {
    lv_obj_set_width(obj, LV_SIZE_CONTENT);
    lv_obj_set_style_min_width(obj, mcX(w), 0);
}

// Control size from design sizes, as minimums
static inline void mcSetCtrlSize(lv_obj_t* obj, int32_t w, int32_t h) {
    mcSetW(obj, w);
    lv_obj_set_height(obj, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(obj, mcCtrlH(h), 0);
}

// Hides a widget on small displays
static inline void mcHideCompact(lv_obj_t* obj) {
    if (mcCompact()) lv_obj_set_hidden(obj, true);
}

// --- Widget primitives -----------------------------------------------------

static inline lv_obj_t* mcContainer(lv_obj_t* parent) {
    lv_obj_t* obj = lv_obj_create(parent);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_pad_gap(obj, 0, 0);
    return obj;
}

static inline lv_obj_t* mcButton(lv_obj_t* parent) {
    lv_obj_t* btn = lv_button_create(parent);
    // Stock dark-theme button defaults: no focus-ring margin, rounded rect, grey fill.
    lv_obj_set_style_margin_all(btn, 0, 0);
    lv_obj_set_style_radius(btn, mcS(16), 0);
    lv_obj_set_style_bg_color(btn, MC_BTN(), 0);
    // Inherited by the labels inside: the theme's button text colour can be dark
    lv_obj_set_style_text_color(btn, MC_TEXT(), 0);
    lv_obj_set_style_pad_hor(btn, mcX(14), 0);
    lv_obj_set_style_pad_ver(btn, mcY(8), 0);
    return btn;
}

static inline lv_obj_t* mcLabel(lv_obj_t* parent, const char* txt,
                                const lv_font_t* font, lv_color_t color,
                                int width = 0) {
    lv_obj_t* lbl = lv_label_create(parent);
    lv_label_set_text(lbl, txt);
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_style_text_color(lbl, color, 0);
    if (width > 0) {
        mcSetW(lbl, width);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    }
    return lbl;
}

// --- Row / control builders ------------------------------------------------

// Panel-styled flex row with the shared height/padding/gap. It wraps when its children don't fit.
static inline lv_obj_t* mcRow(lv_obj_t* parent, int height = MC_ROW_H) {
    lv_obj_t* row = mcContainer(parent);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(row, mcY(height), 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_color(row, MC_PANEL(), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(row, mcX(MC_ROW_PAD), 0);
    lv_obj_set_style_pad_ver(row, mcY(MC_ROW_PAD), 0);
    lv_obj_set_style_pad_column(row, mcX(MC_ROW_GAP), 0);
    lv_obj_set_style_pad_row(row, mcY(MC_ROW_GAP), 0);
    lv_obj_set_scrollable(row, false);
    return row;
}

// Small text button on a neutral fill. Sizes are design pixels.
static inline lv_obj_t* mcBtn(lv_obj_t* parent, const char* txt, int w, int h,
                              lv_event_cb_t cb, void* user) {
    lv_obj_t* btn = mcButton(parent);
    mcSetCtrlSize(btn, w, h);
    if (cb != nullptr) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
    }
    lv_obj_t* lbl = mcLabel(btn, txt, lvgl_get_text_font(FONT_SIZE_SMALL), MC_TEXT());
    lv_obj_center(lbl);
    return btn;
}

static inline lv_obj_t* mcSmallBtn(lv_obj_t* parent, const char* txt, int w,
                                   lv_event_cb_t cb, void* user) {
    return mcBtn(parent, txt, w, MC_BTN_H, cb, user);
}

// Primary transport button ("PLAY"/"START").
static inline lv_obj_t* mcPrimaryBtn(lv_obj_t* parent, const char* txt, int w,
                                     lv_event_cb_t cb, void* user) {
    lv_obj_t* btn = mcSmallBtn(parent, txt, w, cb, user);
    lv_obj_set_style_bg_color(btn, MC_OK(), 0);
    return btn;
}

// Back / secondary navigation button.
static inline lv_obj_t* mcBackBtn(lv_obj_t* parent, lv_event_cb_t cb, void* user,
                                  int w = MC_W_M) {
    lv_obj_t* btn = mcSmallBtn(parent, "<", w, cb, user);
    lv_obj_set_style_bg_color(btn, MC_BTN_ALT(), 0);
    return btn;
}

// Centered readout value.
static inline lv_obj_t* mcValue(lv_obj_t* parent, const char* txt, int w,
                                lv_color_t color = MC_VALUE()) {
    return mcLabel(parent, txt, lvgl_get_text_font(FONT_SIZE_SMALL), color, w);
}

// Small caption ("Rate:", "Key:", ...).
static inline lv_obj_t* mcHead(lv_obj_t* parent, const char* txt) {
    return mcLabel(parent, txt, lvgl_get_text_font(FONT_SIZE_SMALL), MC_LABEL());
}

// Lets a label fill the rest of its row on one line, which ends in dots when the room is short
static inline void mcGrowLine(lv_obj_t* lbl, const lv_font_t* font) {
    lv_obj_set_flex_grow(lbl, 1);
    lv_obj_set_height(lbl, lv_font_get_line_height(font));
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
}

// Per-mode title: normal font, accent colour, grows to fill the row.
static inline lv_obj_t* mcTitle(lv_obj_t* parent, const char* txt, lv_color_t accent) {
    const lv_font_t* font = lvgl_get_text_font(FONT_SIZE_DEFAULT);
    lv_obj_t* lbl = mcLabel(parent, txt, font, accent);
    mcGrowLine(lbl, font);
    return lbl;
}

// Vertical separator between groups of a row
static inline lv_obj_t* mcSep(lv_obj_t* parent) {
    lv_obj_t* sep = mcLabel(parent, "|", lvgl_get_text_font(FONT_SIZE_SMALL), lv_color_hex(0x334455));
    mcHideCompact(sep);
    return sep;
}
