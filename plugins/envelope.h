/**
 * @file plugins/envelope.h
 * @brief Envelope (curve editor) — a field plugin, NOT part of the core.
 *
 * @details An editable time-parameterized envelope: a Catmull-Rom curve over
 *          draggable control points, drawn on a plain widget frame on the FG
 *          layer — exactly like every core widget — so no backend (GPU or
 *          software) needs to know this plugin exists. The plugin OWNS the
 *          interaction: press (set) hit-tests a control point, drag moves it
 *          (clamped, t kept sorted between its neighbours), release ends the
 *          drag. The host only feeds points in and reads them back:
 *
 *     #include "field/field.h"
 *     #include "field/plugins/envelope.h"
 *     uint32_t env_type = field_plugin_envelope_register(field); // sector type
 *     field_plugin_envelope_s7_bind(s7);   // binds ST_ENVELOPE, so module
 *                                          // scripts keep using Type: ST_ENVELOPE
 *     field_env_set_points(entity, tv, n); // tv = n * (t, v) fractions [0,1]
 *     field_env_set_changed(entity, my_cb, my_user); // drag write-back hook
 *
 * Points are stored NORMALISED (t, v in [0,1]^2); the host maps v to real
 * parameter units affinely (v_real = vmin + v * (vmax - vmin)), which leaves
 * the Catmull-Rom shape invariant. The polyline is rendered antialiased with
 * field_draw_segment_aa; control points are 5x5 squares (radius 2).
 *
 * Repaint correctness: every draw ERASES the widget rect first
 * (field_draw_ltrb_f(..., BUTTONS)) before compositing the frame and the
 * freshly rendered trace, so dragging a point never leaves the old polyline
 * behind (no duplicated line, no smeared background).
 */

#pragma once

#include "../field.h"
#include "../field_s7.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/** @brief Maximum number of control points per envelope. */
constexpr uint32_t FIELD_ENV_MAX_POINTS = 16;
/** @brief Control point square radius in px (2 -> 5x5 squares, 2x the old 3x3). */
constexpr uint32_t FIELD_ENV_POINT_RADIUS = 2;
/** @brief Envelope line AND point colour (palette gray 546E7A). */
constexpr uint32_t FIELD_ENV_COLOUR = 0x546E7AFF;
/** @brief Widget frame colour. */
constexpr uint32_t FIELD_ENV_FRAME_COLOUR = 0x2A373EFF;
/** @brief Polyline half-width passed to field_draw_segment_aa. */
constexpr float FIELD_ENV_LINE_WIDTH = 1.0f;
/** @brief Grab radius around a control point centre, px. */
constexpr float FIELD_ENV_GRAB = 6.0f;

/** @brief Change callback: fired whenever a drag moves a control point (and
 *         once more on release). The host reads the points back with
 *         field_env_get_points(). */
typedef void (*FieldEnvChangedFn)(Entity* restrict, void* user);

/**
 * @brief Extension data for envelope entities.
 * @details Control points are normalised (t, v) fractions in [0,1]^2, kept
 *          sorted by t. @c frame is the persistent border, @c trace the
 *          per-draw scratch both widget-sized.
 */
typedef struct Envelope {
    float pt[FIELD_ENV_MAX_POINTS][2];  ///< normalised control points (t, v)
    uint32_t n;                         ///< control point count (0..MAX)
    Frame* frame;                       ///< persistent border frame (widget-sized)
    Frame* trace;                       ///< per-draw scratch (widget-sized)
    uint32_t col_line;                  ///< polyline colour
    uint32_t col_pt;                    ///< control point colour
    uint32_t col_frame;                 ///< border colour
    int    drag_idx;                    ///< dragged point index, -1 when idle
    FieldEnvChangedFn changed;          ///< host write-back hook (may be null)
    void*  changed_user;
} Envelope;

/** @brief The sector type id returned by field_plugin_envelope_register(). */
static uint32_t field_env_type = FIELD_SECTOR_INVALID;

/** @brief Number of control points of an envelope entity. */
[[nodiscard]] static inline uint32_t field_env_count(const Entity* restrict entity) {
    if (!entity || !entity->extension) return 0;
    return ((const Envelope*)entity->extension)->n;
}

/** @brief Copy the normalised control points out: @p out_tv receives n * 2
 *         floats (t, v pairs), @p n the count (clamped to FIELD_ENV_MAX_POINTS). */
static inline void field_env_get_points(const Entity* restrict entity, float* restrict out_tv,
                                        uint32_t* restrict n) {
    const Envelope* ext = entity ? (const Envelope*)entity->extension : nullptr;
    if (!ext) { if (n) *n = 0; return; }
    if (n) *n = ext->n;
    if (out_tv)
        for (uint32_t i = 0; i < ext->n; ++i) {
            out_tv[2 * i]     = ext->pt[i][0];
            out_tv[2 * i + 1] = ext->pt[i][1];
        }
}

/** @brief Push normalised control points in: @p tv = n * (t, v) fractions.
 *         Values are clamped to [0,1] and sorted by t (insertion, tiny n).
 *         Marks the widget for repaint. */
static inline void field_env_set_points(Entity* restrict entity, const float* restrict tv,
                                        uint32_t n) {
    Envelope* ext = entity ? (Envelope*)entity->extension : nullptr;
    if (!ext) return;
    if (n > FIELD_ENV_MAX_POINTS) n = FIELD_ENV_MAX_POINTS;
    ext->n = n;
    for (uint32_t i = 0; i < n; ++i) {
        float t = tv ? tv[2 * i]     : 0.0f;
        float v = tv ? tv[2 * i + 1] : 0.0f;
        ext->pt[i][0] = fminf(fmaxf(t, 0.0f), 1.0f);
        ext->pt[i][1] = fminf(fmaxf(v, 0.0f), 1.0f);
    }
    for (uint32_t i = 1; i < n; ++i) {           /* sort by t */
        float kt = ext->pt[i][0], kv = ext->pt[i][1];
        int j = (int)i - 1;
        while (j >= 0 && ext->pt[j][0] > kt) {
            ext->pt[j + 1][0] = ext->pt[j][0];
            ext->pt[j + 1][1] = ext->pt[j][1];
            --j;
        }
        ext->pt[j + 1][0] = kt;
        ext->pt[j + 1][1] = kv;
    }
    entity->repaint = true;
    entity->parent->parent->repaint = true;
}

/** @brief Set line / point / frame colours (defaults: FIELD_ENV_COLOUR for
 *         line and points, FIELD_ENV_FRAME_COLOUR for the border). */
static inline void field_env_set_colours(Entity* restrict entity, uint32_t col_line,
                                         uint32_t col_pt, uint32_t col_frame) {
    Envelope* ext = entity ? (Envelope*)entity->extension : nullptr;
    if (!ext) return;
    ext->col_line  = col_line;
    ext->col_pt    = col_pt;
    ext->col_frame = col_frame;
    /* the border lives in the persistent frame — repaint it lazily on the
     * next draw by flagging the widget; the border is redrawn in draw() */
    entity->repaint = true;
}

/** @brief Install the change callback fired on every drag move and on release. */
static inline void field_env_set_changed(Entity* restrict entity, FieldEnvChangedFn fn, void* user) {
    Envelope* ext = entity ? (Envelope*)entity->extension : nullptr;
    if (!ext) return;
    ext->changed = fn;
    ext->changed_user = user;
}

/** @brief Evaluate the envelope at t in [0,1] (normalised v out).
 *  @details Catmull-Rom cubic Hermite between control points, clamped at the
 *           ends — the same shape the host evaluates on real values, because
 *           the [0,1] <-> [vmin,vmax] map is affine. */
static inline float field_env_eval(const Envelope* restrict ext, float t) {
    const uint32_t n = ext->n;
    if (n <= 1 || t <= ext->pt[0][0]) return ext->pt[0][1];
    if (t >= ext->pt[n - 1][0]) return ext->pt[n - 1][1];
    uint32_t i = 0;
    while (i < n - 2 && t > ext->pt[i + 1][0]) ++i;
    const float t0 = ext->pt[i][0],     t1 = ext->pt[i + 1][0];
    const float v0 = ext->pt[i][1],     v1 = ext->pt[i + 1][1];
    const float v_m = i > 0         ? ext->pt[i - 1][1] : v0;
    const float v_p = i + 2 < n     ? ext->pt[i + 2][1] : v1;
    const float t_m = i > 0         ? ext->pt[i - 1][0] : 2.0f * t0 - t1;
    const float t_p = i + 2 < n     ? ext->pt[i + 2][0] : 2.0f * t1 - t0;
    const float h = t1 - t0;
    const float s = (t - t0) / (h > 1e-12f ? h : 1e-12f);
    const float m0 = (v1 - v_m) / (t1 - t_m > 1e-12f ? (t1 - t_m) : 1e-12f) * h;
    const float m1 = (v_p - v0) / (t_p - t0 > 1e-12f ? (t_p - t0) : 1e-12f) * h;
    const float s2 = s * s, s3 = s2 * s;
    return (2.0f * s3 - 3.0f * s2 + 1.0f) * v0 + (s3 - 2.0f * s2 + s) * m0
         + (-2.0f * s3 + 3.0f * s2) * v1 + (s3 - s2) * m1;
}

/* control point i in ABSOLUTE field pixels */
static inline void field_env_pt_pos(const Entity* restrict e, const Envelope* restrict ext,
                                    uint32_t i, float* restrict sx, float* restrict sy) {
    const float w = (float)e->bounds.r - (float)e->bounds.l + 1.0f;
    const float h = (float)e->bounds.b - (float)e->bounds.t + 1.0f;
    *sx = (float)e->bounds.l + 1.0f + ext->pt[i][0] * (w - 2.0f);
    *sy = (float)e->bounds.b - 1.0f - ext->pt[i][1] * (h - 2.0f);
}

/** @brief Hit-test a control point: returns its index or -1. */
static inline int field_env_hit(const Entity* restrict e, int mx, int my) {
    const Envelope* ext = e ? (const Envelope*)e->extension : nullptr;
    if (!ext) return -1;
    for (uint32_t i = 0; i < ext->n; ++i) {
        float sx, sy;
        field_env_pt_pos(e, ext, i, &sx, &sy);
        if (fabsf((float)mx - sx) <= FIELD_ENV_GRAB && fabsf((float)my - sy) <= FIELD_ENV_GRAB)
            return (int)i;
    }
    return -1;
}

/* --- sector handlers ---------------------------------------------------------- */

static inline void* field_env_create(Entity* restrict entity, const SectorDescriptor* d) {
    (void)d; (void)entity;
    auto ext = (Envelope*)calloc(1, sizeof(Envelope));
    ext->n = 0;
    ext->col_line  = FIELD_ENV_COLOUR;
    ext->col_pt    = FIELD_ENV_COLOUR;
    ext->col_frame = FIELD_ENV_FRAME_COLOUR;
    ext->drag_idx  = -1;
    return ext;
}

static inline void field_env_free(Entity* restrict entity) {
    auto ext = (Envelope*)entity->extension;
    if (ext->frame) { field_frame_flush(ext->frame); free(ext->frame); }
    if (ext->trace) { field_frame_flush(ext->trace); free(ext->trace); }
}

static inline void field_env_init(Entity* restrict entity) {
    auto ext = (Envelope*)entity->extension;
    auto field = entity->parent->parent;
    const size_t cap = (size_t)entity->width * entity->height * field->policy_scale_init;
    ext->frame = (Frame*)malloc(sizeof(Frame));
    field_frame_init_cap(ext->frame, entity->width, entity->height, cap);
    ext->trace = (Frame*)malloc(sizeof(Frame));
    field_frame_init_cap(ext->trace, entity->width, entity->height, cap);
}

/** @brief Sector press: grab a control point if the cursor is on one. */
static inline void field_env_set(Entity* restrict entity, int x, int y) {
    auto ext = (Envelope*)entity->extension;
    ext->drag_idx = field_env_hit(entity, x, y);
    if (ext->drag_idx >= 0) entity->repaint = true;
}

/** @brief Sector drag: move the grabbed point to (x, y), clamped to the widget
 *         and to a t strictly between its neighbours (sorted). */
static inline void field_env_drag(Entity* restrict entity, int mx, int my) {
    auto ext = (Envelope*)entity->extension;
    const int i = ext->drag_idx;
    if (i < 0 || (uint32_t)i >= ext->n) return;
    const float w = (float)entity->bounds.r - (float)entity->bounds.l + 1.0f;
    const float h = (float)entity->bounds.b - (float)entity->bounds.t + 1.0f;
    float tf = ((float)mx - (float)entity->bounds.l - 1.0f) / (w - 2.0f);
    float vf = ((float)entity->bounds.b - 1.0f - (float)my) / (h - 2.0f);
    tf = fminf(fmaxf(tf, 0.0f), 1.0f);
    vf = fminf(fmaxf(vf, 0.0f), 1.0f);
    if (i > 0 && tf <= ext->pt[i - 1][0]) tf = ext->pt[i - 1][0] + 1e-4f;
    if ((uint32_t)i < ext->n - 1 && tf >= ext->pt[i + 1][0]) tf = ext->pt[i + 1][0] - 1e-4f;
    ext->pt[i][0] = fminf(fmaxf(tf, 0.0f), 1.0f);
    ext->pt[i][1] = vf;
    entity->repaint = true;
    entity->parent->parent->repaint = true;
    if (ext->changed) ext->changed(entity, ext->changed_user);
}

/** @brief Sector release: end the drag, fire the change hook once more. */
static inline void field_env_release(Entity* restrict entity, [[maybe_unused]] int x,
                                     [[maybe_unused]] int y) {
    auto ext = (Envelope*)entity->extension;
    if (ext->drag_idx >= 0) {
        ext->drag_idx = -1;
        entity->repaint = true;
        if (ext->changed) ext->changed(entity, ext->changed_user);
    }
}

/** @brief Sector draw: erase the widget rect, composite the border frame, then
 *         the antialiased polyline + control points from the scratch frame.
 *  @details The erase (field_draw_ltrb_f with BUTTONS) is what keeps repaints
 *           clean: without it the previous polyline stays on the FG layer and
 *           every drag duplicates the line and smears the background. */
static inline void field_env_draw(Entity* restrict entity) {
    auto field = entity->parent->parent;
    auto ext = (Envelope*)entity->extension;
    field_draw_ltrb_f(field->layer[FG], &entity->bounds, BUTTONS);

    /* persistent border (repainted every draw so field_env_set_colours works) */
    field_frame_clr(ext->frame);
    const uint32_t w = entity->width, h = entity->height;
    if (w >= 2 && h >= 2) {
        for (uint32_t x = 0; x < w; ++x) {
            field_frame_set(ext->frame, x, 0, ext->col_frame);
            field_frame_set(ext->frame, x, h - 1, ext->col_frame);
        }
        for (uint32_t y = 0; y < h; ++y) {
            field_frame_set(ext->frame, 0, y, ext->col_frame);
            field_frame_set(ext->frame, w - 1, y, ext->col_frame);
        }
    }
    field_frame_copy_at(field->layer[FG], ext->frame, entity->bounds.l, entity->bounds.t);

    if (ext->n >= 1 && ext->trace && w >= 3 && h >= 3) {
        /* Fill the scratch with the widget background instead of clearing to
         * transparent black: field_frame_copy_at copies non-zero pixels OPAQUELY,
         * so AA fringes blended against 0 would land on FG pre-darkened (the
         * visible dark notches along the line). Blending against the real bg
         * colour gives correct coverage. */
        field_frame_fill(ext->trace, BUTTONS);
        /* polyline: per-column vertical-span rasterizer. The envelope is a
         * function of x, so for each pixel column we take the curve's y-span
         * over that column and fill rows with analytic coverage
         * (clamp(hw - dist_to_span)). Chaining short AA segments instead makes
         * the fringe accumulate with a per-segment period — the "braid" visible
         * at shallow angles. Column spans share endpoints, so the line is
         * continuous across columns. */
        const int iw = (int)w - 2;             /* inner width in px (x = 1 .. w-2) */
        if (iw >= 1) {
            const float hw = FIELD_ENV_LINE_WIDTH + 0.5f;   /* core + AA fringe, as segment_aa */
            for (int cx = 0; cx < iw; ++cx) {
                const float ta = (float)cx / (float)iw;
                const float tb = (float)(cx + 1) / (float)iw;
                const float tm = 0.5f * (ta + tb);
                float ylo = 1e30f, yhi = -1e30f;
                for (int s2 = 0; s2 < 3; ++s2) {
                    const float t = s2 == 0 ? ta : (s2 == 1 ? tb : tm);
                    const float vf = fminf(fmaxf(field_env_eval(ext, t), 0.0f), 1.0f);
                    const float cy = (float)(h - 1) - vf * (float)(h - 2);
                    if (cy < ylo) ylo = cy;
                    if (cy > yhi) yhi = cy;
                }
                const int py0 = (int)floorf(ylo - hw), py1 = (int)ceilf(yhi + hw);
                const uint32_t px = (uint32_t)(1 + cx);
                for (int py = py0; py <= py1; ++py) {
                    if (py < 0 || py >= (int)h) continue;
                    const float ccy = (float)py + 0.5f;
                    float d = 0.0f;
                    if (ccy < ylo) d = ylo - ccy;
                    else if (ccy > yhi) d = ccy - yhi;
                    const float cov = hw - d;
                    if (cov <= 0.0f) continue;
                    uint32_t* p = &ext->trace->data[(size_t)py * w + px];
                    *p = cov >= 1.0f ? ext->col_line : field_blend_coverage(*p, ext->col_line, cov);
                }
            }
        }
        /* control points: (2*radius+1)^2 filled squares, widget-local */
        for (uint32_t i = 0; i < ext->n; ++i) {
            const float sx = 1.0f + ext->pt[i][0] * (float)(w - 2);
            const float sy = (float)(h - 1) - ext->pt[i][1] * (float)(h - 2);
            const uint32_t col = ((int)i == ext->drag_idx) ? ext->col_frame : ext->col_pt;
            const int32_t r = (int32_t)FIELD_ENV_POINT_RADIUS;
            field_draw_rect_f(ext->trace,
                              (uint32_t)fmaxf(0.0f, floorf(sx) - r),
                              (uint32_t)fmaxf(0.0f, floorf(sy) - r),
                              (uint32_t)floorf(sx) + r,
                              (uint32_t)floorf(sy) + r,
                              col);
        }
        field_frame_copy_at(field->layer[FG], ext->trace, entity->bounds.l, entity->bounds.t);
    }

    entity->repaint = false;
}

/** @brief Register the envelope plugin: register the sector type.
 *  @param field  Field (unused beyond API symmetry with other plugins; may be
 *                nullptr to register the type only).
 *  @return The plugin's sector type id (bind to Scheme as ST_ENVELOPE), or
 *          FIELD_SECTOR_INVALID on failure.
 */
static inline uint32_t field_plugin_envelope_register([[maybe_unused]] Field* field) {
    if (field_env_type != FIELD_SECTOR_INVALID) return field_env_type;
    const SectorHandlers h = {
        .create   = field_env_create,
        .free     = field_env_free,
        .init     = field_env_init,
        .set      = field_env_set,
        .draw     = field_env_draw,
        .drag     = field_env_drag,
        .release  = field_env_release,
        /* scroll/enter/leave default to no-ops */
    };
    field_env_type = field_register_sector(&h);
    return field_env_type;
}

/* --- s7 bindings ---------------------------------------------------------- */

/** @brief Bind the plugin's Scheme surface: the ST_ENVELOPE type constant (the
 *         id returned by field_plugin_envelope_register()), so module scripts
 *         keep using Type: ST_ENVELOPE in sector descriptors.
 *  @param s7  s7 interpreter (call field_s7_bind() first, and register the
 *             plugin before this so ST_ENVELOPE has a value). */
static inline void field_plugin_envelope_s7_bind(s7_scheme* s7) {
    if (field_env_type != FIELD_SECTOR_INVALID)
        s7_define_variable(s7, "ST_ENVELOPE", s7_make_integer(s7, (s7_int)field_env_type));
}
