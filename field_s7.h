/**
 * @file field_s7.h
 * @brief s7 Scheme bindings for the field library — the scripting steering wheel.
 *
 * @details Any host program can drive a field from Scheme exactly the way loom
 * does: define module descriptors in Scheme (see the `sector` macro convention:
 * one (create-sector-descriptor …) call per entity), then build the UI with the
 * primitives bound here:
 *
 *     (define f ...)                    ; host publishes *field* via field_s7_bind
 *     (define n (create-node w h cap))  ; -> node handle (c-pointer)
 *     (place-node n x y)                ; position + show on the canvas
 *     (create-entity n desc)            ; desc from create-sector-descriptor
 *     (load-module "prefix")            ; bulk: reads <prefix>-width/-height/
 *                                       ; -descriptor/-id from the Scheme env
 *     (find-entity uid)                 ; -> entity handle or #f
 *     (connect-sockets out-uid in-uid)  ; -> bool (patch cable)
 *     (set-control uid value)           ; -> bool (restore a control value)
 *     (set-text uid "label")            ; textbox content
 *     (resize-field w h)                ; window resize
 *
 * plus the constants ST_*, SS_*, CP_*, F_CT_*, F_CE_*, VERTICAL, MOVEABLE,
 * INTERCON, TRANSPARENT, RADIO, ANCHOR_*.
 *
 * The core library (field.h) has no s7 dependency — include this header only
 * in hosts that want Scheme scripting. s7 itself is provided by the host
 * (include path must resolve "s7/s7.h").
 *
 * Design follows the project rule "C is the engine, Scheme is the steering
 * wheel": these bindings are all load-time / event-time configuration, never
 * per-frame hot path.
 */

#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "s7/s7.h"
#include "field.h"

/** @brief Fetch the field published as the Scheme variable *field*.
 *  @return The Field, or nullptr if unset. */
[[nodiscard]] static inline Field* field_s7_field(s7_scheme* s7) {
    s7_pointer v = s7_name_to_value(s7, "*field*");
    if(!s7_is_c_pointer(v)) return nullptr;
    return (Field*)s7_c_pointer(v);
}

/* (internal) (create-sector-descriptor id node l t w h type subtype default
 *            min max step-coarse step-fine radio label flags cb-target core-type
 *            input-x input-y cb-event) -> c-pointer to a filled SectorDescriptor. */
static s7_pointer s7_sector_descriptor(s7_scheme *s7, s7_pointer args) {
    SectorDescriptor* desc = (SectorDescriptor*)malloc(sizeof(SectorDescriptor));
    desc->id                = s7_integer                (s7_list_ref(s7, args, 0));
    desc->node_id           = s7_integer                (s7_list_ref(s7, args, 1));
    desc->bounds.l          = s7_integer                (s7_list_ref(s7, args, 2));
    desc->bounds.t          = s7_integer                (s7_list_ref(s7, args, 3));
    desc->bounds.w          = s7_integer                (s7_list_ref(s7, args, 4));
    desc->bounds.h          = s7_integer                (s7_list_ref(s7, args, 5));
    desc->type              = (SectorType)s7_integer    (s7_list_ref(s7, args, 6));
    desc->subtype           = (SubType)s7_integer       (s7_list_ref(s7, args, 7));
    desc->default_value     = (float)s7_real            (s7_list_ref(s7, args, 8));
    desc->range[0]          = (float)s7_real            (s7_list_ref(s7, args, 9));
    desc->range[1]          = (float)s7_real            (s7_list_ref(s7, args, 10));
    desc->step[CP_COARSE]   = (float)s7_real            (s7_list_ref(s7, args, 11));
    desc->step[CP_FINE]     = (float)s7_real            (s7_list_ref(s7, args, 12));
    desc->radio_id          = s7_integer                (s7_list_ref(s7, args, 13));

    s7_pointer str_arg      = s7_list_ref(s7, args, 14);
    if (s7_is_string(str_arg)) {
        const char* tmp     = s7_string(str_arg);
        desc->label         = strdup(tmp);
    }
    else {
        desc->label         = NULL;
    }

    desc->flags                 = s7_integer        (s7_list_ref(s7, args, 15));
    desc->callback_target_id    = s7_integer        (s7_list_ref(s7, args, 16));
    desc->core_type             = s7_integer        (s7_list_ref(s7, args, 17));
    desc->aux_x                 = s7_integer        (s7_list_ref(s7, args, 18));
    desc->aux_y                 = s7_integer        (s7_list_ref(s7, args, 19));
    desc->callback_event        = s7_integer        (s7_list_ref(s7, args, 20));

    return s7_make_c_pointer(s7, desc);
}

/* (create-node w h capacity) -> node-handle (c-pointer to Node). */
static s7_pointer s7_create_node(s7_scheme* s7, s7_pointer args) {
    uint32_t w   = (uint32_t)s7_integer(s7_list_ref(s7, args, 0));
    uint32_t h   = (uint32_t)s7_integer(s7_list_ref(s7, args, 1));
    size_t   cap = (size_t)s7_integer(s7_list_ref(s7, args, 2));
    Field* field = field_s7_field(s7);
    if (!field) return s7_make_c_pointer(s7, nullptr);
    return s7_make_c_pointer(s7, fieldCreateNode(field, w, h, cap));
}

/* (place-node node-handle x y) -> unspecified. Positions and shows the node. */
static s7_pointer s7_place_node(s7_scheme* s7, s7_pointer args) {
    Node*    node = (Node*)s7_c_pointer(s7_list_ref(s7, args, 0));
    uint32_t x    = (uint32_t)s7_integer(s7_list_ref(s7, args, 1));
    uint32_t y    = (uint32_t)s7_integer(s7_list_ref(s7, args, 2));
    Field*   field = field_s7_field(s7);
    if (field && node) fieldPlaceNode(field, node, x, y);
    return s7_unspecified(s7);
}

/* (create-entity node-handle descriptor) -> entity-handle (c-pointer). */
static s7_pointer s7_create_entity(s7_scheme* s7, s7_pointer args) {
    Node*               node = (Node*)s7_c_pointer(s7_list_ref(s7, args, 0));
    SectorDescriptor*   desc = (SectorDescriptor*)s7_c_pointer(s7_list_ref(s7, args, 1));
    if (!node || !desc) return s7_make_c_pointer(s7, nullptr);
    return s7_make_c_pointer(s7, fieldCreateEntity(node, desc));
}

/* (find-entity uid) -> entity-handle or #f. */
static s7_pointer s7_find_entity(s7_scheme* s7, s7_pointer args) {
    uint32_t uid   = (uint32_t)s7_integer(s7_list_ref(s7, args, 0));
    Field*   field = field_s7_field(s7);
    Entity*  e     = field ? field_find_entity_by_id(field, uid) : nullptr;
    return e ? s7_make_c_pointer(s7, e) : s7_make_boolean(s7, false);
}

/* (connect-sockets out-uid in-uid) -> bool.
 * Establish a cord connection between two socket entities by UID. Either
 * argument order works; field_connect rejects incompatible pairs. */
static s7_pointer s7_connect_sockets(s7_scheme* s7, s7_pointer args) {
    uint32_t uid_a = (uint32_t)s7_integer(s7_list_ref(s7, args, 0));
    uint32_t uid_b = (uint32_t)s7_integer(s7_list_ref(s7, args, 1));
    Field* field = field_s7_field(s7);
    if (!field) return s7_make_boolean(s7, false);
    Entity* a = field_find_entity_by_id(field, uid_a);
    Entity* b = field_find_entity_by_id(field, uid_b);
    if (!a || !b || a->type != ST_SOCKET || b->type != ST_SOCKET)
        return s7_make_boolean(s7, false);
    bool ok = field_connect(a, b);
    if (ok) {
        /* field_connect marks the target hovered — correct for a drag-release.
         * Restoring a saved connection is not an interaction: clear both ends
         * so restored cords draw in normal mode. */
        a->hovered = false;
        b->hovered = false;
    }
    return s7_make_boolean(s7, ok);
}

/* (set-control uid value) -> bool.
 * Restore a control's value (slider, encoder, checkbox, …) by entity UID.
 * Writes value[CP_COARSE] (the slot drag handlers write wholesale and the one
 * downstream consumers read) and clears the transient fine slot, then fires
 * F_CE_VALUE so a paired textbox repaints — exactly as a drag would. */
static s7_pointer s7_set_control(s7_scheme* s7, s7_pointer args) {
    uint32_t uid = (uint32_t)s7_integer(s7_list_ref(s7, args, 0));
    float    val = (float)s7_real(s7_list_ref(s7, args, 1));
    Field* field = field_s7_field(s7);
    if (!field) return s7_make_boolean(s7, false);
    Entity* e = field_find_entity_by_id(field, uid);
    if (!e || e->core_type != F_CT_CONTROL)
        return s7_make_boolean(s7, false);
    e->value[CP_COARSE] = val;
    e->value[CP_FINE]   = 0.0f;
    e->repaint = true;
    e->callback[F_CE_VALUE](e, e->target[F_CE_VALUE]);
    return s7_make_boolean(s7, true);
}

/* (set-text uid "label") -> bool. Set a textbox entity's text. */
static s7_pointer s7_set_text(s7_scheme* s7, s7_pointer args) {
    uint32_t    uid  = (uint32_t)s7_integer(s7_list_ref(s7, args, 0));
    const char* text = s7_string(s7_list_ref(s7, args, 1));
    Field* field = field_s7_field(s7);
    if (!field) return s7_make_boolean(s7, false);
    Entity* e = field_find_entity_by_id(field, uid);
    if (!e || e->type != ST_TEXTBOX) return s7_make_boolean(s7, false);
    field_set_text_data(e, text);
    return s7_make_boolean(s7, true);
}

/* (resize-field w h) -> unspecified. Forward a host window resize. */
static s7_pointer s7_resize_field(s7_scheme* s7, s7_pointer args) {
    uint32_t w = (uint32_t)s7_integer(s7_list_ref(s7, args, 0));
    uint32_t h = (uint32_t)s7_integer(s7_list_ref(s7, args, 1));
    Field* field = field_s7_field(s7);
    if (field) field_resize_field(field, w, h);
    return s7_unspecified(s7);
}

/* --- module loading --------------------------------------------------------- */

/* (internal) read "<prefix>-<suffix>" as an integer from the Scheme env. */
static int field_s7_load_dimension(s7_scheme* s7, const char* prefix, const char* suffix, int* out) {
    char buf[256];
    snprintf(buf, sizeof(buf), "%s-%s", prefix, suffix);
    s7_pointer val = s7_name_to_value(s7, buf);
    if (val == s7_undefined(s7) || !s7_is_integer(val)) {
        fprintf(stderr, "[load_module] '%s' not found or not an integer\n", buf);
        return -1;
    }
    *out = s7_integer(val);
    return 0;
}

/* (internal) evaluate "(<prefix>-descriptor)" and return the list. */
static int field_s7_load_descriptor(s7_scheme* s7, const char* prefix, s7_pointer* out) {
    char buf[256];
    snprintf(buf, sizeof(buf), "(%s-descriptor)", prefix);
    s7_pointer obj = s7_eval_c_string(s7, buf);
    if (!s7_is_list(s7, obj)) {
        fprintf(stderr, "[load_module] '%s' is not a list\n", buf);
        return -1;
    }
    *out = obj;
    return 0;
}

/** @brief Instantiate a GUI module from Scheme definitions.
 *  @details Reads <prefix>-width, <prefix>-height, <prefix>-descriptor (a list
 *           of SectorDescriptor c-pointers), optional <prefix>-id and
 *           <prefix>-anchors from the Scheme environment, creates the node and
 *           its entities, and auto-increments <prefix>-id so repeated calls
 *           create unique instances.
 *  @param s7      s7 interpreter.
 *  @param field   Target field.
 *  @param prefix  Module prefix (e.g. "vco").
 *  @return The new Node, or nullptr on failure.
 */
[[nodiscard]] static Node* field_load_module(s7_scheme* s7, Field* field, const char* prefix) {
    int w, h;
    if (field_s7_load_dimension(s7, prefix, "width", &w) < 0) return nullptr;
    if (field_s7_load_dimension(s7, prefix, "height", &h) < 0) return nullptr;

    s7_pointer list_obj;
    if (field_s7_load_descriptor(s7, prefix, &list_obj) < 0) return nullptr;

    s7_int entities = s7_list_length(s7, list_obj);
    char buf[256];

    auto node = fieldCreateNode(field, (uint32_t)w, (uint32_t)h, (size_t)entities);
    int module_id;
    if (field_s7_load_dimension(s7, prefix, "id", &module_id) == 0)
        node->uid = (uint32_t)module_id;
    /* Optional node anchors: a module defines <prefix>-anchors (a ResizeFlags
     * bitmask) to pin its edges to the window borders on resize. */
    snprintf(buf, sizeof(buf), "%s-anchors", prefix);
    s7_pointer anchors = s7_name_to_value(s7, buf);
    if (s7_is_integer(anchors))
        node->anchors = (uint32_t)s7_integer(anchors);

    s7_int len = s7_list_length(s7, list_obj);
    for (s7_int i = 0; i < len; i++) {
        s7_pointer item = s7_list_ref(s7, list_obj, i);
        if (!s7_is_c_pointer(item)) {
            fprintf(stderr, "[load_module] '%s' item %lld is not a C pointer\n", prefix, (long long)i);
            continue;
        }
        SectorDescriptor* sd = (SectorDescriptor*)s7_c_pointer(item);
        (void)fieldCreateEntity(node, sd);
    }

    /* Auto-increment <prefix>-id so repeated load-module calls create unique instances. */
    snprintf(buf, sizeof(buf), "%s-id", prefix);
    s7_pointer sym = s7_symbol_table_find_name(s7, buf);
    if (sym) {
        s7_pointer val = s7_symbol_value(s7, sym);
        if (s7_is_integer(val))
            s7_symbol_set_value(s7, sym, s7_make_integer(s7, s7_integer(val) + 1));
    }
    return node;
}

/* (load-module "prefix") -> node-handle (c-pointer to Node). */
static s7_pointer s7_load_module(s7_scheme* s7, s7_pointer args) {
    const char* prefix = s7_string(s7_list_ref(s7, args, 0));
    Node* node = field_load_module(s7, field_s7_field(s7), prefix);
    return s7_make_c_pointer(s7, node);
}

/** @brief Bind the field constants (ST_*, SS_*, …) into the s7 environment. */
void field_s7_bind_constants(s7_scheme *s7) {
    s7_define_variable(s7, "ST_SLIDER",             s7_make_integer(s7, ST_SLIDER));
    s7_define_variable(s7, "ST_ENCODER",            s7_make_integer(s7, ST_ENCODER));
    s7_define_variable(s7, "ST_ROTARY",             s7_make_integer(s7, ST_ROTARY));
    s7_define_variable(s7, "ST_SPRITE_INF_SLIDER",  s7_make_integer(s7, ST_SPRITE_INF_SLIDER));
    s7_define_variable(s7, "ST_SOCKET",             s7_make_integer(s7, ST_SOCKET));
    s7_define_variable(s7, "ST_CHECKBOX",           s7_make_integer(s7, ST_CHECKBOX));
    s7_define_variable(s7, "ST_SPRITE_CHECKBOX",    s7_make_integer(s7, ST_SPRITE_CHECKBOX));
    s7_define_variable(s7, "ST_SPRITE_BUTTON",      s7_make_integer(s7, ST_SPRITE_BUTTON));
    s7_define_variable(s7, "ST_CANVAS",             s7_make_integer(s7, ST_CANVAS));
    s7_define_variable(s7, "ST_MOMENTARY",          s7_make_integer(s7, ST_MOMENTARY));
    s7_define_variable(s7, "ST_TEXTBOX",            s7_make_integer(s7, ST_TEXTBOX));
    s7_define_variable(s7, "ST_NODE",               s7_make_integer(s7, ST_NODE));
    /* ST_CRT is NOT a core type — plugins/oscillograph.h registers it at runtime
     * and binds the ST_CRT Scheme variable itself. */

    s7_define_variable(s7, "SS_GRIP",                  s7_make_integer(s7, SS_GRIP));
    s7_define_variable(s7, "SS_RIBBON",                  s7_make_integer(s7, SS_RIBBON));
    s7_define_variable(s7, "SS_BIPOLAR",                  s7_make_integer(s7, SS_BIPOLAR));

    s7_define_variable(s7, "CP_COARSE",             s7_make_integer(s7, CP_COARSE));
    s7_define_variable(s7, "CP_FINE",               s7_make_integer(s7, CP_FINE));

    s7_define_variable(s7, "VERTICAL",              s7_make_integer(s7, VERTICAL));
    s7_define_variable(s7, "MOVEABLE",              s7_make_integer(s7, MOVEABLE));
    s7_define_variable(s7, "INTERCON",              s7_make_integer(s7, INTERCON));
    s7_define_variable(s7, "TRANSPARENT",           s7_make_integer(s7, TRANSPARENT));
    s7_define_variable(s7, "RADIO",                 s7_make_integer(s7, RADIO));

    s7_define_variable(s7, "ANCHOR_NONE",           s7_make_integer(s7, NONE));
    s7_define_variable(s7, "ANCHOR_LEFT",           s7_make_integer(s7, LEFT));
    s7_define_variable(s7, "ANCHOR_TOP",            s7_make_integer(s7, TOP));
    s7_define_variable(s7, "ANCHOR_RIGHT",          s7_make_integer(s7, RIGHT));
    s7_define_variable(s7, "ANCHOR_BOTTOM",         s7_make_integer(s7, BOTTOM));
    s7_define_variable(s7, "ANCHOR_ALL",            s7_make_integer(s7, ALL));

    s7_define_variable(s7, "F_CT_STATIC",           s7_make_integer(s7, F_CT_STATIC));
    s7_define_variable(s7, "F_CT_INPUT",            s7_make_integer(s7, F_CT_INPUT));
    s7_define_variable(s7, "F_CT_OUTPUT",           s7_make_integer(s7, F_CT_OUTPUT));
    s7_define_variable(s7, "F_CT_CONTROL",          s7_make_integer(s7, F_CT_CONTROL));

    s7_define_variable(s7, "F_CE_PRESS",            s7_make_integer(s7, F_CE_PRESS));
    s7_define_variable(s7, "F_CE_RELEASE",          s7_make_integer(s7, F_CE_RELEASE));
    s7_define_variable(s7, "F_CE_VALUE",            s7_make_integer(s7, F_CE_VALUE));
    s7_define_variable(s7, "F_CE_REPAINT",          s7_make_integer(s7, F_CE_REPAINT));
}

/** @brief Bind the full field scripting API into an s7 interpreter.
 *  @param s7     s7 interpreter (freshly created via s7_init).
 *  @param field  The field published to Scheme as the variable *field*.
 *  @details Binds constants and all construction/input primitives listed in the
 *           file header. Call once before evaluating any module/patch script.
 */
void field_s7_bind(s7_scheme* s7, Field* field) {
    field_s7_bind_constants(s7);
    s7_define_variable(s7, "*field*", s7_make_c_pointer(s7, field));

    s7_define_function(s7, "create-sector-descriptor", s7_sector_descriptor, 21, 0, false,
        "(create-sector-descriptor id node_id l t w h type subtype default min max step_coarse step_fine radio_id label flags callback_target core_type aux_x aux_y callback_event)");

    s7_define_function(s7, "create-node", s7_create_node, 3, 0, false,
        "(create-node w h capacity) -> node-handle. Create a hidden node in *field*.");

    s7_define_function(s7, "place-node", s7_place_node, 3, 0, false,
        "(place-node node-handle x y). Position a node on the canvas and show it.");

    s7_define_function(s7, "create-entity", s7_create_entity, 2, 0, false,
        "(create-entity node-handle descriptor) -> entity-handle. Instantiate a widget from a sector descriptor.");

    s7_define_function(s7, "find-entity", s7_find_entity, 1, 0, false,
        "(find-entity uid) -> entity-handle or #f. Look up an entity by its UID.");

    s7_define_function(s7, "connect-sockets", s7_connect_sockets, 2, 0, false,
        "(connect-sockets out-uid in-uid) -> bool. Connect two socket entities by UID.");

    s7_define_function(s7, "set-control", s7_set_control, 2, 0, false,
        "(set-control uid value) -> bool. Restore a control's value by entity UID.");

    s7_define_function(s7, "set-text", s7_set_text, 2, 0, false,
        "(set-text uid text) -> bool. Set a textbox entity's label.");

    s7_define_function(s7, "resize-field", s7_resize_field, 2, 0, false,
        "(resize-field w h). Forward a host window resize to the field.");

    s7_define_function(s7, "load-module", s7_load_module, 1, 0, false,
        "(load-module prefix) -> node-handle. Instantiate a module from <prefix>-width/-height/-descriptor definitions.");
}
