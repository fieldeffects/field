/**
 * @file plugins/listview.h
 * @brief ListView — a scrollable list of selectable text lines — a field
 *        plugin, NOT part of the core.
 *
 * @details Renders alternating row backgrounds (grey / dark grey) into FG and
 *          the row texts into TL (like ST_TEXTBOX), clipped to the widget
 *          bounds. The selected row uses SELECTIONBACKGROUND / SELECTIONFOREGROUND.
 *          Wheel over the widget scrolls (scroll handler); LMB press selects
 *          the clicked row (set handler). A thin scrollbar thumb on the right
 *          edge appears when the items overflow the visible rows.
 *
 *          Usage from the host:
 *
 *     #include "field/field.h"
 *     #include "field/plugins/listview.h"
 *     uint32_t lv_type = field_plugin_listview_register(field);  // sector type
 *     field_plugin_listview_s7_bind(s7);   // binds ST_LISTVIEW + (listview-… …)
 *
 *          In a module script the widget is declared like any other sector:
 *
 *     (sector ID: my-list-uid NodeID: my-node
 *             Left: … Top: … Width: … Height: …
 *             Type: ST_LISTVIEW Label: "apples,oranges,pears"   ; optional CSV items
 *             CoreType: F_CT_CONTROL Flags: 0)
 *
 *          Items can also be fed at runtime, from C or Scheme:
 *
 *     field_listview_set_items(entity, items, n);   // C
 *     (listview-set-items my-list-uid '("apples" "oranges"))
 *     (listview-add my-list-uid "pears")
 *     (listview-clear my-list-uid)
 *     (listview-selected my-list-uid)               ; -> int, -1 = none
 *     (listview-select my-list-uid 2)
 *     (listview-count my-list-uid)                  ; -> int
 *
 *          Row height is FIELD_LISTVIEW_ROW_H (10 px = 8 px glyph + 1 px padding,
 *          matching the editor's ui-row-h grid). Rows are clipped to the widget
 *          bounds; text is truncated to the widget width.
 */

#pragma once

#include "../field.h"
#include "../field_s7.h"

/** @brief ListView row height in pixels (8 px glyph + 1 px above/below). */
#define FIELD_LISTVIEW_ROW_H 10u

/** @brief Extension data for listview entities. */
typedef struct ListView {
    char**   items;      ///< Owned item strings (count entries).
    uint32_t count;      ///< Number of items.
    uint32_t cap;        ///< Allocated item slots.
    int32_t  selected;   ///< Selected row index, -1 = none.
    int32_t  scroll;     ///< First visible row (scroll offset in rows).
} ListView;

/** @brief The sector type id returned by field_plugin_listview_register(). */
static uint32_t field_lv_type = FIELD_SECTOR_INVALID;

/** @brief Number of items in a listview entity (0 when not a listview). */
[[nodiscard]] static inline uint32_t field_listview_count(const Entity* restrict entity) {
    if (!entity || entity->type != field_lv_type || !entity->extension) return 0;
    return ((const ListView*)entity->extension)->count;
}

/** @brief Selected row of a listview entity (-1 = none / not a listview). */
[[nodiscard]] static inline int32_t field_listview_selected(const Entity* restrict entity) {
    if (!entity || entity->type != field_lv_type || !entity->extension) return -1;
    return ((const ListView*)entity->extension)->selected;
}

/** @brief Rows visible in the widget at its current height. */
[[nodiscard]] static inline int32_t field_listview_visible(const Entity* restrict entity) {
    if (!entity) return 0;
    return (int32_t)(entity->height / FIELD_LISTVIEW_ROW_H);
}

/** @brief Clamp scroll + selection to the item count (call after any change). */
static void field_listview_clamp(Entity* restrict entity) {
    auto ext = (ListView*)entity->extension;
    const int32_t visible = field_listview_visible(entity);
    const int32_t max_scroll = (int32_t)ext->count > visible ? (int32_t)ext->count - visible : 0;
    if (ext->scroll < 0) ext->scroll = 0;
    if (ext->scroll > max_scroll) ext->scroll = max_scroll;
    if (ext->selected >= (int32_t)ext->count) ext->selected = (int32_t)ext->count - 1;
    if (ext->selected < -1) ext->selected = -1;
}

/** @brief Mark a listview (and its field) dirty after a content change. */
static inline void field_listview_touch(Entity* restrict entity) {
    field_listview_clamp(entity);
    entity->repaint = true;
    entity->parent->parent->repaint = true;
}

/** @brief Append one item (string is copied). */
static void field_listview_add(Entity* restrict entity, const char* text) {
    if (!entity || entity->type != field_lv_type || !entity->extension || !text) return;
    auto ext = (ListView*)entity->extension;
    if (ext->count == ext->cap) {
        const uint32_t nc = ext->cap ? ext->cap * 2 : 16;
        char** ni = (char**)realloc(ext->items, (size_t)nc * sizeof(char*));
        if (!ni) return;
        ext->items = ni;
        ext->cap = nc;
    }
    ext->items[ext->count] = strdup(text);
    if (ext->items[ext->count]) ++ext->count;
    field_listview_touch(entity);
}

/** @brief Remove all items (selection resets to none). */
static void field_listview_clear(Entity* restrict entity) {
    if (!entity || entity->type != field_lv_type || !entity->extension) return;
    auto ext = (ListView*)entity->extension;
    for (uint32_t i = 0; i < ext->count; ++i) free(ext->items[i]);
    free(ext->items);
    ext->items = nullptr;
    ext->count = 0;
    ext->cap = 0;
    ext->selected = -1;
    ext->scroll = 0;
}

/** @brief Replace all items (strings are copied). */
static void field_listview_set_items(Entity* restrict entity, const char* const* items, uint32_t n) {
    if (!entity || entity->type != field_lv_type || !entity->extension) return;
    field_listview_clear(entity);
    for (uint32_t i = 0; i < n; ++i)
        if (items[i]) field_listview_add(entity, items[i]);
    field_listview_touch(entity);
}

/** @brief Select row @p index (-1 clears the selection), clamped to count. */
static void field_listview_select(Entity* restrict entity, int32_t index) {
    if (!entity || entity->type != field_lv_type || !entity->extension) return;
    auto ext = (ListView*)entity->extension;
    ext->selected = index;
    field_listview_touch(entity);
}

/** @brief Sector create: allocate the extension; parse the descriptor label as
 *         a comma-separated initial item list ("a,b,c") when present. */
static void* field_lv_create(Entity* restrict entity, const SectorDescriptor* d) {
    (void)entity;
    auto ext = (ListView*)calloc(1, sizeof(ListView));
    ext->selected = -1;
    ext->scroll = 0;
    if (d->label && d->label[0]) {
        /* split a copy on ',' */
        char* tmp = strdup(d->label);
        if (tmp) {
            for (char* tok = strtok(tmp, ","); tok; tok = strtok(nullptr, ",")) {
                if (ext->count == ext->cap) {
                    const uint32_t nc = ext->cap ? ext->cap * 2 : 16;
                    char** ni = (char**)realloc(ext->items, (size_t)nc * sizeof(char*));
                    if (!ni) break;
                    ext->items = ni;
                    ext->cap = nc;
                }
                ext->items[ext->count] = strdup(tok);
                if (ext->items[ext->count]) ++ext->count;
            }
            free(tmp);
        }
    }
    return ext;
}

/** @brief Sector free: release the item strings. The extension struct itself
 *         is freed by fieldDestroyField after this handler (see its teardown). */
static void field_lv_free(Entity* restrict entity) {
    auto ext = (ListView*)entity->extension;
    if (!ext) return;
    for (uint32_t i = 0; i < ext->count; ++i) free(ext->items[i]);
    free(ext->items);
}

/** @brief Sector press: select the clicked row. @p x/@p y are the mouse coords. */
static void field_lv_set(Entity* restrict entity, [[maybe_unused]] int x, int y) {
    auto ext = (ListView*)entity->extension;
    const int32_t row = (int32_t)((uint32_t)(y - (int)entity->bounds.t) / FIELD_LISTVIEW_ROW_H) + ext->scroll;
    if (row >= 0 && row < (int32_t)ext->count) {
        ext->selected = row;
        entity->repaint = true;
        entity->parent->parent->repaint = true;
    }
}

/** @brief Sector scroll: wheel up (dy > 0) shows earlier rows. */
static void field_lv_scroll(Entity* restrict entity, [[maybe_unused]] int dx, int dy) {
    auto ext = (ListView*)entity->extension;
    const int32_t ns = ext->scroll - dy;
    if (ns == ext->scroll) return;
    ext->scroll = ns;
    field_listview_touch(entity);
}

/** @brief Sector draw: chrome + alternating rows into FG, row texts into TL,
 *         everything clipped to the widget bounds. */
static void field_lv_draw(Entity* restrict entity) {
    auto field = entity->parent->parent;
    auto ext = (ListView*)entity->extension;
    Frame* fg = field->layer[FG];
    Frame* tl = field->layer[TL];
    const ltrb32u b = entity->bounds;

    /* chrome: dark base */
    field_draw_ltrb_f(fg, &b, BACKGROUND);

    /* rows: alternating grey / dark grey; the selected row stands out */
    const int32_t visible = field_listview_visible(entity);
    for (int32_t v = 0; v < visible; ++v) {
        const int32_t i = ext->scroll + v;
        if (i < 0 || i >= (int32_t)ext->count) break;
        uint32_t y0 = b.t + (uint32_t)v * FIELD_LISTVIEW_ROW_H;
        uint32_t y1 = y0 + FIELD_LISTVIEW_ROW_H - 1;
        if (y1 > b.b) y1 = b.b;
        const uint32_t col = (i == ext->selected) ? (uint32_t)SELECTIONBACKGROUND
                          : ((i & 1) ? (uint32_t)SECONDBACKGROUND : (uint32_t)BACKGROUND);
        field_draw_rect_f(fg, b.l, y0, b.r, y1, col);
    }

    /* scrollbar thumb when the items overflow the visible rows */
    if (ext->count > (uint32_t)visible && visible > 0 && b.r > b.l + 3) {
        const uint32_t h = b.b - b.t + 1;
        uint32_t thumb_h = h * (uint32_t)visible / ext->count;
        if (thumb_h < 2) thumb_h = 2;
        const uint32_t max_scroll = ext->count - (uint32_t)visible;
        const uint32_t thumb_y = b.t + (h - thumb_h) * (uint32_t)ext->scroll / max_scroll;
        field_draw_rect_f(fg, b.r - 1, thumb_y, b.r, thumb_y + thumb_h - 1, HIGHLIGHT);
    }

    /* outline border around the WHOLE widget (same colour as the sliders),
     * drawn last so the row fills and the scrollbar never cover it */
    field_draw_ltrb_o(fg, &b, BORDER);

    /* row texts into TL (clear the widget rect first, like ST_TEXTBOX) */
    field_draw_ltrb_f(tl, &b, 0);
    const uint32_t max_chars = b.r > b.l + 4 ? (b.r - b.l - 3) / 8 : 0;
    char buf[256];
    for (int32_t v = 0; v < visible; ++v) {
        const int32_t i = ext->scroll + v;
        if (i < 0 || i >= (int32_t)ext->count) break;
        const uint32_t y0 = b.t + (uint32_t)v * FIELD_LISTVIEW_ROW_H;
        if (y0 + 8 > b.b + 1) break;
        const char* s = ext->items[i];
        const size_t n = strlen(s);
        const size_t keep = n > max_chars && max_chars < sizeof(buf) ? max_chars
                          : (n < sizeof(buf) ? n : sizeof(buf) - 1);
        memcpy(buf, s, keep);
        buf[keep] = '\0';
        const uint32_t col = (i == ext->selected) ? (uint32_t)SELECTIONFOREGROUND : (uint32_t)TEXT;
        fieldDrawTextLabel(tl, gtFont, 8, buf, b.l + 2, y0 + 1, 0, 0, col);
    }

    entity->repaint = false;
}

/** @brief Register the listview plugin sector type.
 *  @return the plugin's sector type id (bind to Scheme as ST_LISTVIEW), or
 *          FIELD_SECTOR_INVALID on failure. */
static inline uint32_t field_plugin_listview_register(Field* field) {
    (void)field;
    if (field_lv_type != FIELD_SECTOR_INVALID) return field_lv_type;
    const SectorHandlers h = {
        .create  = field_lv_create,
        .free    = field_lv_free,
        .init    = nullptr,
        .set     = field_lv_set,
        .draw    = field_lv_draw,
        .scroll  = field_lv_scroll,
        /* drag/enter/leave/release default to no-ops */
    };
    field_lv_type = field_register_sector(&h);
    return field_lv_type;
}

/* --- s7 bindings ---------------------------------------------------------- */

static inline Entity* s7_lv_entity(s7_scheme* s7, s7_pointer arg) {
    Field* field = field_s7_field(s7);
    if (!field) return nullptr;
    Entity* e = field_find_entity_by_id(field, (uint32_t)s7_integer(arg));
    return (e && e->type == field_lv_type) ? e : nullptr;
}

/* (listview-set-items uid '("a" "b" …)) -> bool */
static s7_pointer s7_lv_set_items(s7_scheme* s7, s7_pointer args) {
    Entity* e = s7_lv_entity(s7, s7_list_ref(s7, args, 0));
    s7_pointer list = s7_list_ref(s7, args, 1);
    if (!e || !s7_is_list(s7, list)) return s7_make_boolean(s7, false);
    const s7_int n = s7_list_length(s7, list);
    const char** items = (const char**)calloc((size_t)(n > 0 ? n : 1), sizeof(char*));
    if (!items) return s7_make_boolean(s7, false);
    for (s7_int i = 0; i < n; ++i) items[i] = s7_string(s7_list_ref(s7, list, i));
    field_listview_set_items(e, items, (uint32_t)n);
    free(items);
    return s7_make_boolean(s7, true);
}

/* (listview-add uid "text") -> bool */
static s7_pointer s7_lv_add(s7_scheme* s7, s7_pointer args) {
    Entity* e = s7_lv_entity(s7, s7_list_ref(s7, args, 0));
    const char* text = s7_string(s7_list_ref(s7, args, 1));
    if (!e || !text) return s7_make_boolean(s7, false);
    field_listview_add(e, text);
    return s7_make_boolean(s7, true);
}

/* (listview-clear uid) -> bool */
static s7_pointer s7_lv_clear(s7_scheme* s7, s7_pointer args) {
    Entity* e = s7_lv_entity(s7, s7_list_ref(s7, args, 0));
    if (!e) return s7_make_boolean(s7, false);
    field_listview_clear(e);
    field_listview_touch(e);
    return s7_make_boolean(s7, true);
}

/* (listview-count uid) -> int */
static s7_pointer s7_lv_count(s7_scheme* s7, s7_pointer args) {
    Entity* e = s7_lv_entity(s7, s7_list_ref(s7, args, 0));
    return s7_make_integer(s7, (s7_int)(e ? field_listview_count(e) : 0));
}

/* (listview-selected uid) -> int (-1 = none) */
static s7_pointer s7_lv_selected(s7_scheme* s7, s7_pointer args) {
    Entity* e = s7_lv_entity(s7, s7_list_ref(s7, args, 0));
    return s7_make_integer(s7, (s7_int)(e ? field_listview_selected(e) : -1));
}

/* (listview-select uid n) -> bool */
static s7_pointer s7_lv_select(s7_scheme* s7, s7_pointer args) {
    Entity* e = s7_lv_entity(s7, s7_list_ref(s7, args, 0));
    if (!e) return s7_make_boolean(s7, false);
    field_listview_select(e, (int32_t)s7_integer(s7_list_ref(s7, args, 1)));
    return s7_make_boolean(s7, true);
}

/** @brief Bind the plugin's Scheme surface: the ST_LISTVIEW type constant and
 *         the (listview-… …) functions. Call field_s7_bind() first. */
static inline void field_plugin_listview_s7_bind(s7_scheme* s7) {
    if (field_lv_type != FIELD_SECTOR_INVALID)
        s7_define_variable(s7, "ST_LISTVIEW", s7_make_integer(s7, (s7_int)field_lv_type));
    s7_define_function(s7, "listview-set-items", s7_lv_set_items, 2, 0, false,
        "(listview-set-items uid list-of-strings) -> bool. Replace all items.");
    s7_define_function(s7, "listview-add", s7_lv_add, 2, 0, false,
        "(listview-add uid \"text\") -> bool. Append one item.");
    s7_define_function(s7, "listview-clear", s7_lv_clear, 1, 0, false,
        "(listview-clear uid) -> bool. Remove all items.");
    s7_define_function(s7, "listview-count", s7_lv_count, 1, 0, false,
        "(listview-count uid) -> int. Number of items.");
    s7_define_function(s7, "listview-selected", s7_lv_selected, 1, 0, false,
        "(listview-selected uid) -> int. Selected row, -1 = none.");
    s7_define_function(s7, "listview-select", s7_lv_select, 2, 0, false,
        "(listview-select uid n) -> bool. Select row n (-1 clears).");
}
