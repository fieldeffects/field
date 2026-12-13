/**
 * @file plugins/oscillograph.h
 * @brief Oscillograph (CRT X-Y display) — a field plugin, NOT part of the core.
 *
 * @details Plots an X-Y trace on a graticule. The trace is rendered by the plugin
 * itself into its own widget frame on the FG layer — exactly like every core
 * widget — so no backend (GPU or software) needs to know this plugin exists.
 * Samples are fed once per frame through a generic frame hook (field_new_frame):
 *
 *     #include "field/field.h"
 *     #include "field/plugins/oscillograph.h"
 *     uint32_t osc_type = field_plugin_oscillograph_register(field); // registers
 *                                                                    // sector type
 *                                                                    // + frame hook
 *     field_plugin_oscillograph_s7_bind(s7);   // binds ST_CRT + (set-crt-fps …)
 *
 * The plugin registers its own sector type via field_register_sector() (the core
 * enum has no ST_CRT slot) and exposes that id to Scheme as the variable ST_CRT,
 * so module scripts keep using Type: ST_CRT. The descriptor aux fields
 * (aux_x/aux_y) carry the UIDs of the two input sockets to plot.
 *
 * Ring-buffer points are stored in widget-local pixel coordinates, so a field
 * resize needs no rescaling of stored history.
 */

#pragma once

#include "../field.h"
#include "../field_s7.h"

/** @brief Maximum number of simultaneously streaming oscillograph entities. */
constexpr uint32_t FIELD_OSC_MAX_STREAMS = 4;
/** @brief Trace colour (phosphor green). */
constexpr uint32_t FIELD_OSC_TRACE_COLOUR = 0x40A090FF;
/** @brief Default ring-buffer capacity in points. */
constexpr uint32_t FIELD_OSC_DEFAULT_SIZE = 256;
/** @brief Default streaming rate. */
constexpr uint32_t FIELD_OSC_DEFAULT_FPS = 60;

/**
 * @brief Extension data for oscillograph display entities.
 * @details Plots an X-Y trace on a graticule using a ring buffer of widget-local
 *          pixel coordinates.
 */
typedef struct Oscillograph {
    float**     x;              ///< X input source pointer (pointer to Socket::input).
    float**     y;              ///< Y input source pointer (pointer to Socket::input).
    float*      data;           ///< Stream ring buffer, widget-local pixels (size * 2 floats).
    Frame*      frame;          ///< Graticule frame (drawn once at init).
    Frame*      trace;          ///< Per-frame trace scratch buffer (widget-sized).
    uint32_t    r_head;         ///< Ring buffer valid point count (saturates at size).
    uint32_t    w_head;         ///< Ring buffer write cursor (float index, wraps at size * 2).
    uint32_t    size;           ///< Ring buffer capacity in points.
    uint32_t    fps;            ///< Target frames per second for streaming redraw.
} Oscillograph;

/** @brief Registered stream entities (filled by field_osc_init, in creation order). */
static Entity*  field_osc_streams[FIELD_OSC_MAX_STREAMS];
/** @brief Number of registered stream entities. */
static uint32_t field_osc_stream_count = 0;
/** @brief The sector type id returned by field_plugin_oscillograph_register(). */
static uint32_t field_osc_type = FIELD_SECTOR_INVALID;

/** @brief Stream entity at index @p i, or @c nullptr. */
[[nodiscard]] static inline Entity* field_osc_stream(uint32_t i) {
    return i < field_osc_stream_count ? field_osc_streams[i] : nullptr;
}

/** @brief Number of registered stream entities. */
[[nodiscard]] static inline uint32_t field_osc_stream_count_get(void) {
    return field_osc_stream_count;
}

/** @brief Current fps setting of a stream entity (FIELD_OSC_DEFAULT_FPS when unset). */
[[nodiscard]] static inline uint32_t field_osc_get_fps(const Entity* restrict entity) {
    if(!entity || !entity->extension) return FIELD_OSC_DEFAULT_FPS;
    return ((const Oscillograph*)entity->extension)->fps;
}

/** @brief Set the fps of a stream entity.
 *  @note Does NOT touch field->min_frame_ms — the wake hint is owned by the
 *        frame hook, which derives it from *active* streams (see below), so an
 *        existing-but-unconnected display does not wake the host loop. */
static inline void field_osc_set_fps(Entity* restrict entity, uint32_t fps) {
    if(!entity || !entity->extension) return;
    auto ext = (Oscillograph*)entity->extension;
    ext->fps = fps ? fps : FIELD_OSC_DEFAULT_FPS;
}

/** @brief Append one X/Y sample (widget-local pixels) to the stream ring buffer. */
static inline void field_osc_push(Entity* restrict entity, float x, float y) {
    auto ext = (Oscillograph*)entity->extension;
    if(!ext->data || !ext->size) return;
    ext->data[ext->w_head++] = x;
    ext->data[ext->w_head++] = y;
    if(ext->w_head >= ext->size * 2) ext->w_head = 0;
    if(ext->r_head < ext->size) ++ext->r_head;
}

/** @brief Draw the graticule (grid lines, minor ticks, dotted reference lines).
 *  @param frame   Target frame.
 *  @param colour  32-bit RGBA colour for the grid.
 *  @param vdiv    Number of major vertical divisions.
 *  @param hdiv    Number of major horizontal divisions.
 */
static void field_osc_draw_graticule(Frame* restrict frame, uint32_t colour, uint32_t vdiv, uint32_t hdiv) {
    const float W = (float)frame->width;
    const float H = (float)frame->height;

    const float stepX = W / (float)vdiv;
    const float stepY = H / (float)hdiv;
    const float step  = stepX < stepY ? stepX : stepY;

    const float gridW = step * (float)vdiv;
    const float gridH = step * (float)hdiv;

    const float hgap = (W - gridW) * 0.5f;
    const float vgap = (H - gridH) * 0.5f;

    const float cx = hgap + gridW * 0.5f;
    const float cy = vgap + gridH * 0.5f;

    const float sub = step / 5.0f;

    // Major vertical lines
    const uint32_t y0 = (uint32_t)(vgap + 0.5f);
    const uint32_t y1 = (uint32_t)(vgap + gridH - 0.5f);
    for (uint32_t i = 0; i <= vdiv; ++i) {
        auto x = (uint32_t)(hgap + (float)i * step + 0.5f);
        if (x >= frame->width) x = frame->width - 1;
        field_draw_line_v(frame, x, y0, y1, colour);
    }

    // Major horizontal lines
    const uint32_t x0 = (uint32_t)(hgap + 0.5f);
    const uint32_t x1 = (uint32_t)(hgap + gridW - 0.5f);
    for (uint32_t i = 0; i <= hdiv; ++i) {
        auto y = (uint32_t)(vgap + (float)i * step + 0.5f);
        if (y >= frame->height) y = frame->height - 1;
        field_draw_line_h(frame, y, x0, x1, colour);
    }

    // Minor vertical ticks
    const float tickH = step * 0.2f;
    const uint32_t ty0 = (uint32_t)(cy - tickH + 0.5f);
    const uint32_t ty1 = (uint32_t)(cy + tickH - 0.5f);
    for (uint32_t i = 0; i < vdiv * 5; ++i) {
        auto x = (uint32_t)(hgap + (float)i * sub + 0.5f);
        if (x >= frame->width) x = frame->width - 1;
        field_draw_line_v(frame, x, ty0, ty1, colour);
    }

    // Minor horizontal ticks
    const float tickW = step * 0.2f;
    const uint32_t tx0 = (uint32_t)(cx - tickW + 0.5f);
    const uint32_t tx1 = (uint32_t)(cx + tickW - 0.5f);
    for (uint32_t i = 0; i < hdiv * 5; ++i) {
        auto y = (uint32_t)(vgap + (float)i * sub + 0.5f);
        if (y >= frame->height) y = frame->height - 1;
        field_draw_line_h(frame, y, tx0, tx1, colour);
    }

    // Dotted lines at ±2.4 divisions
    const float dottedOffset = step * 2.4f;
    const auto yt = (size_t)(cy - dottedOffset + 0.5f);
    const auto yb = (size_t)(cy + dottedOffset + 0.5f);

    for (uint32_t i = 0; i < vdiv * 5; ++i) {
        auto x = (size_t)(hgap + (float)i * sub + 0.5f);
        if (x >= frame->width) x = frame->width - 1;
        field_frame_set(frame, x, yt, colour);
        field_frame_set(frame, x, yb, colour);
    }
}

/** @brief Sector create: allocate the extension, resolve the X/Y input sockets
 *         from the descriptor aux UIDs (aux_x / aux_y). */
static void* field_osc_create(Entity* restrict entity, const SectorDescriptor* d) {
    auto ext = (Oscillograph*)calloc(1, sizeof(Oscillograph));
    auto field = entity->parent->parent;
    auto xi = field_find_entity_by_id(field, d->aux_x);
    auto yi = field_find_entity_by_id(field, d->aux_y);
    if(xi && xi->extension) ext->x = &((Socket*)xi->extension)->input;
    if(yi && yi->extension) ext->y = &((Socket*)yi->extension)->input;
    ext->fps = FIELD_OSC_DEFAULT_FPS;
    return ext;
}

/** @brief Sector free: release frames, ring buffer, and the stream slot. */
static void field_osc_free(Entity* restrict entity) {
    auto ext = (Oscillograph*)entity->extension;
    if(ext->frame) { field_frame_flush(ext->frame); free(ext->frame); }
    if(ext->trace) { field_frame_flush(ext->trace); free(ext->trace); }
    if(ext->data) free(ext->data);
    for(uint32_t i = 0; i < field_osc_stream_count; ++i) {
        if(field_osc_streams[i] == entity) {
            field_osc_streams[i] = field_osc_streams[--field_osc_stream_count];
            break;
        }
    }
}

/** @brief Sector init: allocate the graticule frame and trace scratch, draw the
 *         graticule, allocate the ring buffer, register the stream slot. */
static void field_osc_init(Entity* restrict entity) {
    auto ext = (Oscillograph*)entity->extension;
    auto field = entity->parent->parent;
    const size_t cap = (size_t)entity->width * entity->height * field->policy_scale_init;
    ext->frame = (Frame*)malloc(sizeof(Frame));
    field_frame_init_cap(ext->frame, entity->width, entity->height, cap);
    field_osc_draw_graticule(ext->frame, BACKGROUND, 10, 8);
    ext->trace = (Frame*)malloc(sizeof(Frame));
    field_frame_init_cap(ext->trace, entity->width, entity->height, cap);

    ext->size   = FIELD_OSC_DEFAULT_SIZE;
    ext->data   = (float*)calloc(ext->size * 2, sizeof(float));
    ext->r_head = 0;
    ext->w_head = 0;

    if(field_osc_stream_count < FIELD_OSC_MAX_STREAMS)
        field_osc_streams[field_osc_stream_count++] = entity;
    field_osc_set_fps(entity, ext->fps);
}

/** @brief Sector press: mark for repaint. */
static void field_osc_set(Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {
    entity->repaint = true;
}

/** @brief Sector draw: graticule + current trace, composited onto the FG layer
 *         at the widget bounds — the same path every core widget uses. */
static void field_osc_draw(Entity* restrict entity) {
    auto field = entity->parent->parent;
    auto ext = (Oscillograph*)entity->extension;
    field_draw_ltrb_f(field->layer[FG], &entity->bounds, BUTTONS);
    field_frame_copy_at(field->layer[FG], ext->frame, entity->bounds.l, entity->bounds.t);

    if(ext->r_head >= 2 && ext->trace) {
        /* Points are widget-local pixels. Chronological order starts at the
         * write cursor once the ring has wrapped; drawing consecutive pairs
         * with a modulo index covers both the contiguous and the wrapped
         * case, including the wrap seam. */
        field_frame_clr(ext->trace);
        const uint32_t start = ext->r_head < ext->size ? 0 : ext->w_head / 2;
        for(uint32_t i = 0; i + 1 < ext->r_head; ++i) {
            const uint32_t a = (start + i)     % ext->size;
            const uint32_t b = (start + i + 1) % ext->size;
            field_draw_segment_aa(ext->trace,
                               ext->data[a * 2], ext->data[a * 2 + 1],
                               ext->data[b * 2], ext->data[b * 2 + 1],
                               1.0f, FIELD_OSC_TRACE_COLOUR);
        }
        field_frame_copy_at(field->layer[FG], ext->trace, entity->bounds.l, entity->bounds.t);
    }

    entity->repaint = false;
}

/** @brief Frame hook: feed every registered stream entity with the latest X/Y
 *         sample (mapped to widget-local pixels) and request a repaint.
 *         Runs once per field_new_frame() — never per node in a loop of its own.
 *  @details Also owns field->min_frame_ms: it is set only while at least one
 *           stream has live inputs, so an idle/detached display leaves the host
 *           loop blocking (0% CPU) instead of waking at the stream fps. */
static void field_osc_frame_hook(Field* restrict field, [[maybe_unused]] void* data) {
    bool     active = false;
    uint32_t fps    = FIELD_OSC_DEFAULT_FPS;
    for(uint32_t s = 0; s < field_osc_stream_count; ++s) {
        auto entity = field_osc_streams[s];
        auto ext = (Oscillograph*)entity->extension;
        if(!ext->x || !*ext->x || !ext->y || !*ext->y) continue;
        const float w = (float)entity->width;
        const float h = (float)entity->height;
        float lx = w * 0.5f + **ext->x * w;   // value 0 -> centre, ±0.5 -> edges
        float ly = h * 0.5f - **ext->y * h;   // Y up
        if(lx < 0.0f) lx = 0.0f; else if(lx > w) lx = w;
        if(ly < 0.0f) ly = 0.0f; else if(ly > h) ly = h;
        field_osc_push(entity, lx, ly);
        entity->repaint = true;
        field->repaint = true;
        if(!active) { active = true; fps = ext->fps ? ext->fps : FIELD_OSC_DEFAULT_FPS; }
    }
    field->min_frame_ms = active ? 1000u / fps : 0;
}

/** @brief Register the oscillograph plugin: register the sector type and (when
 *         @p field is given) the per-frame hook.
 *  @param field  Field to attach the frame hook to (may be nullptr to register
 *                the type only).
 *  @return The plugin's sector type id (bind to Scheme as ST_CRT), or
 *          FIELD_SECTOR_INVALID on failure.
 */
static inline uint32_t field_plugin_oscillograph_register(Field* field) {
    if(field_osc_type != FIELD_SECTOR_INVALID) return field_osc_type;
    const SectorHandlers h = {
        .create  = field_osc_create,
        .free    = field_osc_free,
        .init    = field_osc_init,
        .set     = field_osc_set,
        .draw    = field_osc_draw,
        /* drag/scroll/enter/leave/release default to no-ops */
    };
    field_osc_type = field_register_sector(&h);
    if(field) field_add_frame_hook(field, field_osc_frame_hook, nullptr);
    return field_osc_type;
}

/* --- s7 bindings ---------------------------------------------------------- */

/* (set-crt-fps fps) -> unspecified. Sets the refresh rate on the first
 * registered stream entity (field_osc_stream(0)). */
static s7_pointer s7_osc_set_crt_fps(s7_scheme* s7, s7_pointer args) {
    uint32_t fps = (uint32_t)s7_integer(s7_list_ref(s7, args, 0));
    Entity* stream = field_osc_stream(0);
    if(stream) field_osc_set_fps(stream, fps);
    return s7_unspecified(s7);
}

/** @brief Bind the plugin's Scheme surface: the ST_CRT type constant (the id
 *         returned by field_plugin_oscillograph_register()) and set-crt-fps.
 *  @param s7  s7 interpreter (call field_s7_bind() first, and register the plugin
 *             before this so ST_CRT has a value). */
static inline void field_plugin_oscillograph_s7_bind(s7_scheme* s7) {
    if(field_osc_type != FIELD_SECTOR_INVALID)
        s7_define_variable(s7, "ST_CRT", s7_make_integer(s7, (s7_int)field_osc_type));
    s7_define_function(s7, "set-crt-fps", s7_osc_set_crt_fps, 1, 0, false,
        "(set-crt-fps fps). Set the oscillograph display refresh rate.");
}
