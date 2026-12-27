/**
 * @file field.h
 * @brief field — standalone immediate-mode 2-D UI library (header-only, backend-free).
 *
 * @details field renders into CPU-side @ref Frame layers (32-bit RGBA) and knows
 * nothing about GPUs, windows, or event loops: it is meant to be attached to any
 * host program (imgui-style), alongside GPU-rendered content. The host feeds it
 * input events and per frame reads back either the individual layers (GPU hosts
 * upload them as textures and composite at @ref Field::bounds) or a single
 * flattened image via field_composite() (software hosts blit it into their framebuffer).
 *
 * It provides:
 * - A layered @ref Field with hit-test stencil buffers for mouse interaction.
 * - @ref Node containers that own arrays of @ref Entity widgets.
 * - Core widget types: sliders, encoders, rotaries, checkboxes, buttons, sockets,
 *   textboxes, canvas, and nested nodes. Domain widgets (e.g. the oscillograph
 *   display) are NOT part of the core — plugins live in plugins/ and register
 *   their own sector type at runtime via field_register_sector() plus an optional
 *   per-frame hook via field_add_frame_hook(); no core edits needed.
 * - Dispatch tables for per-type create/free/init/set/draw/drag/scroll/
 *   enter/leave/release, sized FIELD_SECTOR_MAX (core types occupy [0, ST_LIMIT)).
 *
 * Attach flow (per frame):
 *   1. field_new_frame(field) — runs plugin frame hooks (once per frame)
 *   2. forward input:  field_hit_test / field_hit_test_down / field_hit_test_up /
 *                      field_hit_test_drag / field_scroll / field_resize_field
 *   3. paint:          field_draw_scene(field)
 *   4. present:        field_layer(field, i) + dirty rects for GPU hosts, or
 *                      field_composite(field, out, x, y) for software hosts
 * Construction (C API or s7 script via field_s7.h): fieldCreateField → fieldCreateNode →
 * fieldCreateEntity(SectorDescriptor) → fieldPlaceNode.
 *
 * Primitive drawing types and functions (Frame, Sprite, shapes, text, colour
 * utilities) live in geometry.h, which is included below. Scripting bindings
 * live in field_s7.h (requires the host to provide s7).
 *
 * The design is header-only: all functions are defined inline in this file.
 *
 * @note The frame loop is expected to be allocation-free; this file allocates
 *       only during entity/field/node creation and teardown.
 */

#pragma  once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <stdatomic.h>

#include "geometry.h"

/** @brief Enables the debug overlay layer (extra @ref FieldLayer::DO frame). */
//#define DEBUG_OVERLAY
#ifdef DEBUG_OVERLAY
    /** @brief Atomic flag set by the debug overlay to request a forced repaint. */
    static atomic_bool force_repaint = false;
#endif

/** @brief Number of segments used when drawing Bezier spline cords between sockets. */
constexpr uint_fast32_t SPLINE_SEGMENTS = 32;
/** @brief Fixed size of the text buffer inside a @ref Textbox extension. */
constexpr uint_fast32_t TEXTBOX_SIZE = 32;
/** @brief Capacity of the sector dispatch tables — core types use [0, ST_LIMIT),
 *         plugins register additional types via field_register_sector(). */
constexpr uint32_t FIELD_SECTOR_MAX = 32;
/** @brief Invalid sector type id (returned by field_register_sector on failure). */
constexpr uint32_t FIELD_SECTOR_INVALID = 0xFFFFFFFFu;
/** @brief Capacity of the per-frame plugin hook list. */
constexpr uint32_t FIELD_FRAME_HOOKS_MAX = 8;

/** @brief Root field container — owns layers, nodes, and interaction state. */
typedef struct Field Field;
/** @brief A single widget/entity on the canvas (slider, socket, button, …). */
typedef struct Entity Entity;
/** @brief Extension data for checkbox entities. */
typedef struct Checkbox Checkbox;
/** @brief Extension data for slider entities. */
typedef struct Slider Slider;
/** @brief Extension data for encoder entities. */
typedef struct Encoder Encoder;
/** @brief Extension data for momentary button entities. */
typedef struct Momentary Momentary;
/** @brief Extension data for rotary / infinite-slider entities. */
typedef struct Rotary Rotary;
/** @brief Extension data for socket (patch-cable) entities. */
typedef struct Socket Socket;
/** @brief Extension data for textbox (label) entities. */
typedef struct Textbox Textbox;
/** @brief Extension data for nested-node entities. */
typedef struct EntityNode EntityNode;
/** @brief Extension data for sprite-button entities. */
typedef struct SpriteButton SpriteButton;
/** @brief A container node holding an array of entities. */
typedef struct Node Node;
/** @brief Blueprint used to instantiate an @ref Entity via fieldCreateEntity(). */
typedef struct SectorDescriptor SectorDescriptor;

/**
 * @brief Widget type — indexes into the dispatch tables.
 * @note ST_LIMIT must remain the last entry; it is the table size.
 */
typedef enum {
    ST_SLIDER,                  ///< Linear slider (horizontal or vertical; visual
                                ///< style in SubType: SS_GRIP / SS_RIBBON / SS_BIPOLAR).
    ST_ENCODER,                 ///< Endless rotary encoder with wrap-around.
    ST_ROTARY,                  ///< Rotary knob with sprite frames.
    ST_SPRITE_INF_SLIDER,       ///< Infinite slider rendered via sprite frames.
    ST_SOCKET,                  ///< Patch-cable socket (input or output).
    ST_CHECKBOX,                ///< Toggle checkbox.
    ST_MOMENTARY,               ///< Momentary push button.
    ST_SPRITE_CHECKBOX,         ///< Checkbox rendered with sprite frames.
    ST_SPRITE_BUTTON,           ///< Button rendered with sprite frames.
    ST_CANVAS,                  ///< Background canvas (grid drawing).
    ST_TEXTBOX,                 ///< Read-only text label.
    ST_NODE,                    ///< Nested node (sub-patch container).

    ST_LIMIT                    ///< Sentinel — number of CORE sector types; plugins register ids >= ST_LIMIT.

} SectorType;

/**
 * @brief Visual subtype for sliders and encoders (see field_draw_slider).
 */
typedef enum {
    SS_GRIP,                       ///< GRIP: a narrow highlighted thumb drawn AT the
                                ///< value (horizontal slider: vertical bar at value x).
                                ///< For sliders that TUNE a parameter (rates, steps,
                                ///< directions, colours, seeds).
    SS_RIBBON,                       ///< RIBBON: the track is FILLED from the range start
                                ///< up to the value. For sliders representing an
                                ///< AMOUNT (sizes, counts, positions, indices).
    SS_BIPOLAR,                       ///< BIPOLAR: track filled from the zero point to the
                                ///< value (range must span zero; the fill side shows
                                ///< the sign).

    SS_LIMIT                    ///< Sentinel — number of subtypes.

} SubType;

/**
 * @brief Core role of an entity in the data-flow graph.
 */
typedef enum: uint8_t {
    F_CT_STATIC,                ///< Purely visual; no data flow.
    F_CT_CONTROL,               ///< User-adjustable control (slider, knob, …).
    F_CT_INPUT,                 ///< Data input (receives a value via a socket).
    F_CT_OUTPUT                 ///< Data output (provides a value via a socket).
} CoreType;

/**
 * @brief Callback event types — indexes into Entity::callback and Entity::target.
 */
typedef enum {
    F_CE_PRESS,                 ///< Fired on mouse-button press.
    F_CE_RELEASE,               ///< Fired on mouse-button release.
    F_CE_VALUE,                 ///< Fired when the entity value changes.
    F_CE_REPAINT,               ///< Fired after the entity is redrawn.

    F_CE_LIMIT                  ///< Sentinel — number of callback events.

} CallbackEvent;

/**
 * @brief Index positions for hit-test results stored in Field::current / Field::prior.
 */
typedef enum {
    IP_NODE,                    ///< Index into the node array.
    IP_ENTITY,                  ///< Index into the entity array of that node.

    IP_LIMIT                    ///< Sentinel — number of index positions.

} IndexPosition;

/**
 * @brief Mouse button and keyboard modifier bitmask values.
 * @note Combine with bitwise OR to test for multiple modifiers.
 */
typedef enum: uint32_t {
    LMB     = 1 << 0,           ///< Left mouse button.
    MMB     = 1 << 1,           ///< Middle mouse button.
    RMB     = 1 << 2,           ///< Right mouse button.
    LCTRL   = 1 << 3,           ///< Left Ctrl key.
    RCTRL   = 1 << 4,           ///< Right Ctrl key.
    LSHIFT  = 1 << 5,           ///< Left Shift key.
    RSHIFT  = 1 << 6,           ///< Right Shift key.

} ControlModifier;

/**
 * @brief Value precision modes — coarse (integer) and fine (fractional).
 * @note Entity::value and Slider::step / Encoder::step are indexed by this enum.
 */
typedef enum {
    CP_COARSE,                  ///< Coarse (integer) component of the value.
    CP_FINE,                    ///< Fine (fractional) component of the value.

    CP_LIMIT                    ///< Sentinel — number of precision modes.

} ControlPrecision;

/**
 * @brief Saved cursor positions in Field::memory — used during drag operations.
 */
typedef enum {
    SP_CURSOR_PRESS,            ///< Cursor position at mouse-button press.
    SP_CURSOR_PRIOR,            ///< Cursor position at the previous frame (drag delta source).
    SP_LT_PRESS,                ///< Entity bounds left/top at press time (for snap-back).

    SP_LIMIT                    ///< Sentinel — number of saved positions.

} SavedPosition;

/**
 * @brief Render layer indices — each layer is a full-field @ref Frame.
 * @note Layer order (bottom to top): BG, NG, TL, FG, SC, SN, [DO], ST.
 *       CC is the total count (sentinel).
 */
typedef enum: uint32_t {
    BG,                         ///< Background grid.
    NG,                         ///< Node backgrounds.
    TL,                         ///< Text layer.
    FG,                         ///< Foreground (widget drawing).
    SC,                         ///< Stencil — entity hit-test IDs (controls).
    SN,                         ///< Stencil — node hit-test IDs.
    ST,                         ///< Staging layer (drag preview).
    #ifdef DEBUG_OVERLAY
        DO,                     ///< Debug overlay layer.
    #endif
    CC,                         ///< Sentinel — total layer count.

} FieldLayer;

/**
 * @brief Per-entity behaviour flags — combine with bitwise OR.
 */
typedef enum: uint32_t {
    VERTICAL    = 1 << 0,       ///< Widget is oriented vertically.
    MOVEABLE    = 1 << 1,       ///< Entity can be dragged to a new position.
    INTERCON    = 1 << 2,       ///< Entity participates in socket connections.
    TRANSPARENT = 1 << 3,       ///< Entity is transparent to hit-testing (no stencil fill).
    RADIO       = 1 << 4,       ///< Entity is part of a radio group (checkbox).

} SectorFlags;

/**
 * @brief Node anchor flags — which field (window) borders a node is glued to.
 * @details Combine with bitwise OR and assign to @ref Node::anchors. When the
 *          field is resized (see field_resize_field()), an anchored edge is pinned
 *          to the corresponding window border: the node stretches between two
 *          anchored edges or translates with a single one. NONE keeps the
 *          node's position and size unchanged.
 */
typedef enum: uint32_t {
    NONE        = 0,
    LEFT        = 1 << 0,       ///< Node's left edge follows the window's left border.
    TOP         = 1 << 1,       ///< Node's top edge follows the window's top border.
    RIGHT       = 1 << 2,       ///< Node's right edge follows the window's right border.
    BOTTOM      = 1 << 3,       ///< Node's bottom edge follows the window's bottom border.
    ALL         = LEFT | TOP | RIGHT | BOTTOM   ///< Node fills the window.

} ResizeFlags;

/**
 * @brief Per-field behaviour flags.
 */
typedef enum {
    ROOT        = 1 << 0,   ///< This field is the root field.

} FieldFlags;

/**
 * @brief Blueprint describing an entity to be created via fieldCreateEntity().
 * @details Fill this struct and pass it to fieldCreateEntity() to instantiate
 *          a widget inside a @ref Node. Most fields map directly to @ref Entity
 *          or extension-struct fields.
 */
struct SectorDescriptor {
    uint32_t    id;                 ///< Unique entity identifier (uid).
    uint32_t    node_id;            ///< Target node identifier.
    ltwh32u     bounds;             ///< Position and size within the node.
    CoreType    core_type;          ///< Data-flow role (static / control / input / output).
    SectorType  type;               ///< Widget type (determines extension struct).
    SubType     subtype;            ///< Visual subtype (for sliders / encoders).
    float       default_value;      ///< Initial value.
    float       range[2];           ///< [0] = minimum, [1] = maximum.
    float       step[CP_LIMIT];     ///< Step size per precision mode (coarse / fine).
    uint32_t    radio_id;           ///< Radio group ID (only when RADIO flag is set).
    char*       label;              ///< Label text (used by ST_TEXTBOX).
    uint32_t    flags;              ///< Behaviour flags (@ref SectorFlags).
    uint32_t    callback_target_id; ///< UID of the entity to receive callbacks.
    uint32_t    aux_x;              ///< Auxiliary UID #1 — interpreted by the plugin that owns this type.
    uint32_t    aux_y;              ///< Auxiliary UID #2 — interpreted by the plugin that owns this type.
    CallbackEvent callback_event;   ///< Which event triggers the callback.
};

/** @brief Per-frame plugin hook — called once per field_new_frame(), never per node
 *         or per pixel. @p data is the opaque pointer passed to field_add_frame_hook(). */
typedef void (*FieldFrameHook)(Field* restrict, void* data);

/** @brief Handlers for one sector (widget) type — pass to field_register_sector().
 *  @details Any handler left NULL becomes a no-op. create/free allocate and
 *           release the type-specific extension struct. */
typedef struct SectorHandlers {
    void* (*create)(Entity* restrict, const SectorDescriptor*);
    void  (*free)(Entity* restrict);
    void  (*init)(Entity* restrict);
    void  (*set)(Entity* restrict, int, int);
    void  (*draw)(Entity* restrict);
    void  (*drag)(Entity* restrict, int, int);
    void  (*scroll)(Entity* restrict, int, int);
    void  (*enter)(Entity* restrict, int, int);
    void  (*leave)(Entity* restrict, int, int);
    void  (*release)(Entity* restrict, int, int);
} SectorHandlers;


/**
 * @brief A single widget / entity on the canvas.
 * @details Entities are stored in contiguous arrays inside @ref Node.
 *          Type-specific data lives in the @c extension pointer (see the
 *          extension structs below). The @c type field indexes into the
 *          dispatch tables (init_entity, set_entity, …).
 */
struct Entity {
    uint32_t    index;              ///< Position in parent node's entity array.
    uint32_t    uid;                ///< Unique identifier.
    ltrb32u     bounds;             ///< Screen-space bounding box.
    uint32_t    width;              ///< Cached bounds width.
    uint32_t    height;             ///< Cached bounds height.
    CoreType    core_type;          ///< F_CT_STATIC / F_CT_CONTROL / F_CT_INPUT / F_CT_OUTPUT.
    SectorType  type;               ///< Widget type (dispatch table index).
    float       value[CP_LIMIT];    ///< Current value (coarse integer + fine fractional).
    bool        visible;            ///< Render visibility.
    bool        hovered;            ///< Cursor hover state.
    bool        repaint;            ///< Dirty flag for redraw.
    uint32_t    flags;              ///< VERTICAL, MOVEABLE, INTERCON, TRANSPARENT, RADIO.
    void*       extension;          ///< Type-specific extension struct.
    void        (*callback[F_CE_LIMIT])(Entity*, Entity*); ///< Event callbacks.
    Entity*     target[F_CE_LIMIT]; ///< Callback target entities.
    Node*       parent;             ///< Owning node.
};

/** @name Extension structs
 * @brief Type-specific data lives here, not in Entity.
 * @{ */

/**
 * @brief Extension data for checkbox entities (ST_CHECKBOX, ST_SPRITE_CHECKBOX).
 */
struct Checkbox {
    uint32_t    radio_id;       ///< Radio group identifier (RADIO flag).
    Sprite*     sprite;         ///< Sprite frames (ST_SPRITE_CHECKBOX only).
};

/**
 * @brief Extension data for slider entities (ST_SLIDER).
 */
struct Slider {
    SubType     type;           ///< Visual subtype (SS_GRIP / SS_RIBBON / SS_BIPOLAR).
    float       default_value;  ///< Default value at reset.
    float       step[CP_LIMIT]; ///< Step size per precision mode.
    float       memory[CP_LIMIT]; ///< Value snapshot at drag start.
    float       range[2];       ///< Min / max value.
    bool        inverse;        ///< Inverted drag direction.
};

/**
 * @brief Extension data for encoder entities (ST_ENCODER).
 * @details Unlike a slider, an encoder wraps around at range edges by
 *          toggling the @c inverse flag.
 */
struct Encoder {
    SubType     type;           ///< Visual subtype.
    float       default_value;  ///< Default value at reset.
    float       step[CP_LIMIT]; ///< Step size per precision mode.
    float       memory[CP_LIMIT]; ///< Value snapshot at drag start.
    float       range[2];       ///< Min / max value.
    bool        inverse;        ///< Inverted drag direction (toggles at range edges).
};

/**
 * @brief Extension data for rotary knob and infinite-slider entities
 *        (ST_ROTARY, ST_SPRITE_INF_SLIDER).
 */
struct Rotary {
    float       default_value;  ///< Default value at reset.
    float       step[CP_LIMIT]; ///< Step size per precision mode.
    float       range[2];       ///< Min / max value.
    Sprite*     sprite;         ///< Sprite frames for rendering.
};

/**
 * @brief Extension data for socket entities (ST_SOCKET).
 * @details Sockets form patch-cable connections between modules.
 *          An input socket receives a pointer to the connected output's value.
 */
struct Socket {
    float*      input;          ///< Input value pointer (from connected output socket).
    float*      output;         ///< Output value pointer (owned by core module).
    float const** input_link;   ///< Bound module's icv slot for this input (set by bridge, updated on connect/disconnect).
    float*      cord;           ///< Bezier spline control points (SPLINE_SEGMENTS * 2 floats).
    Entity*     connection;     ///< Connected socket entity.
    bool        connected;      ///< Has active connection.
    bool        has_data;       ///< Cord spline data is valid.
};

/**
 * @brief Extension data for textbox / label entities (ST_TEXTBOX).
 */
struct Textbox {
    char        text[TEXTBOX_SIZE]; ///< Display text buffer (fixed size).
};

/**
 * @brief Extension data for nested-node entities (ST_NODE).
 */
struct EntityNode {
    Frame*      frame;          ///< Node frame buffer (render target for child entities).
    bool        staging;        ///< Drag staging state (rendered to staging layer).
};

/**
 * @brief Extension data for sprite-button entities (ST_SPRITE_BUTTON).
 */
struct SpriteButton {
    Sprite*     sprite;         ///< Sprite frames (on/off states).
};

/**
 * @brief Extension data for momentary button entities (ST_MOMENTARY).
 * @note Currently empty — reserved for future use.
 */
struct Momentary {
};

/** @} */

/**
 * @brief A container node holding a contiguous array of @ref Entity objects.
 * @details Nodes are the patcher's modules. Each node has its own @ref Frame
 *          buffer that child entities render into. Node 0 is the root canvas.
 */
struct Node {
    uint32_t    index;              ///< Position in the parent field's node array.
    uint32_t    uid;                ///< Unique node identifier.
    uint32_t    width;              ///< Node width in pixels.
    uint32_t    height;             ///< Node height in pixels.
    uint32_t    entities;           ///< Entity count in this node.
    uint32_t    capacity;           ///< Allocated capacity of the @c at array.
    uint32_t    anchors;            ///< Window-border anchors (@ref ResizeFlags).
    Entity*     at;                 ///< Entity array (contiguous, index-based).
    Field*      parent;             ///< Owning field.
    Frame       buffer;             ///< Off-screen render target for child entities.
    bool        visible;            ///< Whether the node is visible on the canvas.
};

/**
 * @brief The root field — owns all layers, nodes, and global interaction state.
 * @details A field is a rectangular canvas area. It maintains multiple
 *          @ref Frame layers for compositing, a stencil-based hit-test
 *          system, and the current drag / connection state.
 */
struct Field {
    ltrb32u     bounds;             ///< Field bounding box in screen coordinates.
    uint32_t    width;              ///< Field width in pixels.
    uint32_t    height;             ///< Field height in pixels.
    point32s    memory[SP_LIMIT];   ///< Saved cursor positions (see @ref SavedPosition).
    Frame*      layer[CC];          ///< Render layers (see @ref FieldLayer).
    Node*       node;               ///< Node array (node 0 is the root canvas).
    Entity*     pressed;            ///< Currently pressed entity (drag source).
    uint32_t    current[IP_LIMIT];  ///< Current hit-test result.
    bool        repaint;            ///< Global repaint flag.
    bool        drag;               ///< Sector (node) drag in progress.
    bool        move;               ///< Window move in progress.
    bool        staging;            ///< Staging layer is active.
    bool        connecting;         ///< Socket connection drag in progress.
    uint32_t    nodes;              ///< Number of nodes in the @c node array.
    uint32_t    capacity;           ///< Allocated capacity of the @c node array.
    uint32_t    flags;              ///< Field-level flags (@ref FieldFlags).
    uint32_t    step;               ///< Grid snap step in pixels.
    uint32_t    policy_scale_init;  ///< Initial frame-heap capacity multiplier (2 = 2x).
    uint32_t    policy_scale_num;   ///< Frame-heap grow-step numerator (1).
    uint32_t    policy_scale_den;   ///< Frame-heap grow-step denominator (8 = +1/8).
    FieldFrameHook frame_hook[FIELD_FRAME_HOOKS_MAX]; ///< Plugin per-frame hooks (run by field_new_frame).
    void*       frame_hook_data[FIELD_FRAME_HOOKS_MAX]; ///< Opaque data for each frame hook.
    uint32_t    frame_hooks;        ///< Number of registered frame hooks.
    uint32_t    min_frame_ms;       ///< Backend wake hint: max frame interval while a plugin is ACTIVELY streaming (0 = wait indefinitely).
};

/** @brief Register a plugin sector type: appends @p h to the dispatch tables.
 *  @details Call once at startup, before any entity of the type is created.
 *           Init-time only — never called from the frame loop, so the table
 *           mutation is not on a hot path. NULL handlers become no-ops.
 *  @param h  Handler vtable (read-only).
 *  @return The new sector type id (>= ST_LIMIT), or FIELD_SECTOR_INVALID if the
 *          table is full (FIELD_SECTOR_MAX) or @p h is NULL.
 */
uint32_t field_register_sector(const SectorHandlers* h);

/** @brief Register a per-frame plugin hook, run once per field_new_frame().
 *  @param field  Target field.
 *  @param hook   Hook function (NULL is ignored).
 *  @param data   Opaque pointer passed back to the hook.
 *  @return true on success, false if the hook list is full.
 */
bool field_add_frame_hook(Field* restrict, FieldFrameHook, void*);

/** @brief Begin a frame: run all registered plugin frame hooks.
 *  @details Hosts call this once per frame before input/draw (imgui's NewFrame).
 *           Hooks are one call per frame per plugin — never per node/pixel —
 *           and may set entity/field repaint flags to schedule a redraw.
 *  @param field  Target field.
 */
void field_new_frame(Field* restrict);

/** @brief Create an entity inside a node from a descriptor.
 *  @param node        Target node.
 *  @param descriptor  Entity blueprint (see @ref SectorDescriptor, read-only).
 *  @return Pointer to the newly created entity, or @c NULL on failure.
 */
[[nodiscard]] Entity* fieldCreateEntity(Node* restrict, const SectorDescriptor*);

/** @brief Create a new field (canvas).
 *  @param x      Left position in screen coordinates.
 *  @param y      Top position in screen coordinates.
 *  @param w      Width in pixels.
 *  @param h      Height in pixels.
 *  @param size   Initial node capacity.
 *  @param flags  Field flags (@ref FieldFlags).
 *  @return Pointer to the newly created field.
 */
[[nodiscard]] Field*  fieldCreateField(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

/** @brief Destroy a field and free all associated resources.
 *  @param field  Field to destroy.
 */
void    fieldDestroyField(Field* restrict);

/** @brief Create a new node inside a field.
 *  @param field  Owning field.
 *  @param w      Node width in pixels.
 *  @param h      Node height in pixels.
 *  @param size   Initial entity capacity.
 *  @return Pointer to the newly created node.
 */
[[nodiscard]] static Node* fieldCreateNode(Field* restrict, uint32_t, uint32_t, size_t);

/** @brief Place a node on the canvas at the given position (makes it visible).
 *  @param field  Owning field.
 *  @param node   Node to place.
 *  @param x      Left position in screen coordinates.
 *  @param y      Top position in screen coordinates.
 */
static void  fieldPlaceNode(Field* restrict, Node* restrict, uint32_t, uint32_t);

/** @brief Show or hide a node, erasing/restoring its screen rectangle in all
 *  visual and stencil layers (no stale pixels or hit areas when hidden). */
void    field_set_node_visible(Field* restrict, Node* restrict, bool);
void    field_rebuild_stencils(Field* restrict);

/** @brief Resize the field to new dimensions and re-anchor its nodes.
 *  @details Resizes every render layer (and the root canvas buffer) to the new
 *           size, then resizes/moves every visible node whose
 *           @ref Node::anchors is not NONE so its anchored edges sit on the
 *           corresponding window borders. Called when the window is resized.
 *  @param field  Field to resize.
 *  @param w      New width in pixels.
 *  @param h      New height in pixels.
 */
void    field_resize_field(Field* restrict, uint32_t, uint32_t);

/** @brief Resize/move a node so its anchored edges sit on the field borders.
 *  @details Computes the node's new screen rectangle from @ref Node::anchors
 *           and the field bounds, then resizes the node's buffers and
 *           stencils and translates its child entities. Anchored edges are
 *           glued to their borders; the opposite edge keeps the node's size.
 *  @param field  Owning field.
 *  @param node   Node to re-anchor (must be visible and have an ST_NODE entity).
 */
static void field_anchor_node(Field* restrict, Node* restrict);

/** @brief Find an entity by its unique ID across all nodes.
 *  @param field  Field to search.
 *  @param id     Entity UID to find (0 returns @c NULL).
 *  @return Pointer to the entity, or @c NULL if not found.
 */
[[nodiscard]] Entity* field_find_entity_by_id(Field* restrict, uint32_t);

/** @brief No-op placeholder (reserved). */
void    field_empty(void);

/** @brief No-op callback — default link fuse for unused callback slots.
 *  @param a  Ignored.
 *  @param b  Ignored.
 */
void    field_fuse_link([[maybe_unused]] Entity*, [[maybe_unused]] Entity*);

/** @brief Move an entity to new bounds, updating stencil layers.
 *  @param entity  Entity to move.
 *  @param bounds  New bounding box (read-only).
 */
void    field_move_entity(Entity* restrict, const ltrb32u* restrict);

/** @brief Erase an entity (removes from stencil; does not free).
 *  @param entity  Entity to erase.
 */
void    field_erase_entity(Entity* restrict);

/** @brief Register a modular link (callback) from source to target.
 *  @param source  Source entity (fires the callback).
 *  @param target  Target entity (receives the callback).
 *  @param type    Callback event type (@ref CallbackEvent).
 *  @param fn      Callback function.
 */
void    field_add_mod_link(Entity*, Entity*, CallbackEvent, void (*)(Entity*, Entity*));

/** @brief Set the text content of a textbox entity.
 *  @param entity  Textbox entity.
 *  @param text    Null-terminated text (truncated to TEXTBOX_SIZE-1).
 */
void    field_set_text_data(Entity* restrict, const char* restrict);

/** @brief Copy a slider's value into a textbox as a formatted string.
 *  @param slider  Source slider entity (read-only).
 *  @param tbox    Target textbox entity.
 */
static void field_value_to_textbox(Entity* restrict slider, Entity* restrict tbox);

/** @brief Mark the target entity for repaint.
 *  @param _src    Ignored source entity.
 *  @param target  Entity to mark dirty.
 */
static void field_set_repaint([[maybe_unused]] Entity* restrict _src, Entity* restrict target);

/** @brief Draw all dirty entities across all visible nodes.
 *  @param field  Field to render.
 */
void    field_draw_scene(Field* restrict);

/** @brief Handle mouse-button press (hit test + dispatch).
 *  @param field   Target field.
 *  @param x       Mouse X.
 *  @param y       Mouse Y.
 *  @param button  Button/modifier bitmask (@ref ControlModifier).
 */
void field_hit_test_down(Field* restrict, int, int, uint32_t);

/** @brief Handle mouse drag (forwarded to the pressed entity's drag handler).
 *  @param field  Target field.
 *  @param x      Mouse X.
 *  @param y      Mouse Y.
 */
void field_hit_test_drag(Field* restrict, int, int);

/** @brief Handle mouse-button release.
 *  @param field   Target field.
 *  @param x       Mouse X.
 *  @param y       Mouse Y.
 *  @param button  Button/modifier bitmask (@ref ControlModifier).
 */
void field_hit_test_up  (Field* restrict, int, int, uint32_t);

/** @brief Handle mouse move (hover enter/leave detection).
 *  @param field  Target field.
 *  @param x      Mouse X.
 *  @param y      Mouse Y.
 */
void field_hit_test     (Field* restrict, int, int);

/** @brief Handle mouse-wheel scroll over the field.
 *  @details Hit-tests at (x, y) and forwards the scroll delta to the entity
 *           under the cursor via its scroll_entity[] handler. This is the
 *           input-side half of scrolling — backends just forward wheel events
 *           here.
 *  @param field  Target field.
 *  @param x      Mouse X.
 *  @param y      Mouse Y.
 *  @param dx     Scroll delta X.
 *  @param dy     Scroll delta Y.
 */
void field_scroll       (Field* restrict, int, int, int, int);

/** @brief Access a render layer for presentation (GPU hosts upload it as a
 *         texture; layer order is the @ref FieldLayer enum, bottom to top).
 *  @param field  Target field.
 *  @param layer  Layer index (@ref FieldLayer).
 *  @return The layer's @ref Frame (field-sized; dirty rect in @c frame->dirty
 *          tells a GPU host which region changed since the last upload).
 */
[[nodiscard]] Frame* field_layer(Field* restrict, uint32_t);

/** @brief Flatten all visible layers into a single RGBA frame (software hosts).
 *  @details Composites layers bottom-to-top (BG, NG, FG, TL, ST, [DO]),
 *           skipping transparent (zero) pixels, into @p out at offset
 *           (@p xo, @p yo). @p out may be larger than the field — field content
 *           lands at the given offset, so the field can sit anywhere inside a
 *           larger host framebuffer. Use for CPU backends; GPU hosts should
 *           upload field_layer() frames instead (per-layer dirty rects).
 *  @param field  Source field.
 *  @param out    Destination frame (must be initialised; not resized).
 *  @param xo     X offset of the field inside @p out.
 *  @param yo     Y offset of the field inside @p out.
 */
void field_composite(Field* restrict, Frame* restrict, uint32_t, uint32_t);

/** @brief Disconnect a socket entity from its current connection.
 *  @param entity  Socket entity to disconnect.
 */
static void field_disconnect(Entity* restrict);

#ifdef DEBUG_OVERLAY
/** @brief Draw the debug overlay with entity diagnostic information.
 *  @param field   Target field.
 *  @param entity  Entity under the cursor (may be @c NULL, read-only).
 */
static void field_draw_debug_overlay(Field* restrict, const Entity* restrict);
#endif
/** @name Dispatch tables
 * @brief Function pointer arrays indexed by sector type id, sized FIELD_SECTOR_MAX.
 * @details Core types occupy [0, ST_LIMIT); plugins append via field_register_sector()
 *          (see plugins/) — no core changes needed.
 * @{ */
extern void* (*create_entity[FIELD_SECTOR_MAX])(Entity* restrict, const SectorDescriptor*); ///< Per-type extension allocator/filler.
extern void  (*free_entity[FIELD_SECTOR_MAX])(Entity* restrict);             ///< Per-type extension destructor.
extern void  (*init_entity[FIELD_SECTOR_MAX])(Entity* restrict);           ///< Per-type initialisation.
extern void  (*set_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int);     ///< Per-type press handler.
extern void  (*draw_entity[FIELD_SECTOR_MAX])(Entity* restrict);              ///< Per-type draw handler.
extern void  (*drag_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int);    ///< Per-type drag handler.
extern void  (*scroll_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int);  ///< Per-type scroll handler.
extern void  (*enter_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int);   ///< Per-type hover-enter handler.
extern void  (*leave_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int);   ///< Per-type hover-leave handler.
extern void  (*release_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int); ///< Per-type release handler.
extern uint32_t field_sector_count;  ///< Number of registered sector types (core + plugins).
/** @} */

/* No-op handlers (defined with the tables at the bottom of this file; prototypes
 * here so field_sector_tables_init can fill the unused tail slots). */
static void* field_create_none(Entity* restrict, const SectorDescriptor*);
static void  field_free_none(Entity* restrict);
static void  field_init_none(Entity* restrict);
static void  field_set_none(Entity* restrict, int, int);
static void  field_draw_none(Entity* restrict);
static void  field_drag_none(Entity* restrict, int, int);
static void  field_scroll_none(Entity* restrict, int, int);
static void  field_enter_none(Entity* restrict, int, int);
static void  field_leave_none(Entity* restrict, int, int);
static void  field_release_none(Entity* restrict, int, int);

/** @brief Fill the unused dispatch-table tail [ST_LIMIT, FIELD_SECTOR_MAX) with
 *         no-ops (idempotent). Called by fieldCreateField() and field_register_sector(). */
static void field_sector_tables_init(void) {
    static bool ready = false;
    if (ready) return;
    for (uint32_t t = ST_LIMIT; t < FIELD_SECTOR_MAX; ++t) {
        create_entity[t]  = field_create_none;
        free_entity[t]    = field_free_none;
        init_entity[t]    = field_init_none;
        set_entity[t]     = field_set_none;
        draw_entity[t]     = field_draw_none;
        drag_entity[t]     = field_drag_none;
        scroll_entity[t]   = field_scroll_none;
        enter_entity[t]    = field_enter_none;
        leave_entity[t]    = field_leave_none;
        release_entity[t]  = field_release_none;
    }
    ready = true;
}

/**
 * @brief Register a plugin sector type (see the declaration above).
 */
uint32_t field_register_sector(const SectorHandlers* h) {
    field_sector_tables_init();
    if (!h || field_sector_count >= FIELD_SECTOR_MAX) return FIELD_SECTOR_INVALID;
    const uint32_t t = field_sector_count++;
    create_entity[t]  = h->create  ? h->create  : field_create_none;
    free_entity[t]    = h->free    ? h->free    : field_free_none;
    init_entity[t]    = h->init    ? h->init    : field_init_none;
    set_entity[t]     = h->set     ? h->set     : field_set_none;
    draw_entity[t]    = h->draw    ? h->draw    : field_draw_none;
    drag_entity[t]    = h->drag    ? h->drag    : field_drag_none;
    scroll_entity[t]  = h->scroll  ? h->scroll  : field_scroll_none;
    enter_entity[t]   = h->enter   ? h->enter   : field_enter_none;
    leave_entity[t]   = h->leave   ? h->leave   : field_leave_none;
    release_entity[t] = h->release ? h->release : field_release_none;
    return t;
}

/**
 * @brief Register a per-frame plugin hook (see the declaration above).
 */
bool field_add_frame_hook(Field* restrict field, FieldFrameHook hook, void* data) {
    if (!hook || field->frame_hooks >= FIELD_FRAME_HOOKS_MAX) return false;
    field->frame_hook[field->frame_hooks]      = hook;
    field->frame_hook_data[field->frame_hooks] = data;
    ++field->frame_hooks;
    return true;
}

/**
 * @brief Begin a frame: run all registered plugin frame hooks once.
 */
void field_new_frame(Field* restrict field) {
    for (uint32_t i = 0; i < field->frame_hooks; ++i)
        field->frame_hook[i](field, field->frame_hook_data[i]);
}

/** Entity Lifecycle **********************************************************************************************************/

/** @name Per-type extension creators
 * @brief Registered into create_entity[] — plugins override their own slot.
 * @{ */

/** @brief Create the extension for checkbox entities. */
static void* field_create_checkbox([[maybe_unused]] Entity* restrict entity, const SectorDescriptor* d) {
    auto ext = (Checkbox*)calloc(1, sizeof(Checkbox));
    ext->radio_id = d->radio_id;
    return ext;
}

/** @brief Create the extension for slider entities. */
static void* field_create_slider([[maybe_unused]] Entity* restrict entity, const SectorDescriptor* d) {
    auto ext = (Slider*)calloc(1, sizeof(Slider));
    ext->type = d->subtype;
    ext->default_value = d->default_value;
    ext->step[CP_COARSE] = d->step[CP_COARSE];
    ext->step[CP_FINE] = d->step[CP_FINE];
    ext->range[0] = d->range[0];
    ext->range[1] = d->range[1];
    ext->inverse = false;
    return ext;
}

/** @brief Create the extension for encoder entities. */
static void* field_create_encoder([[maybe_unused]] Entity* restrict entity, const SectorDescriptor* d) {
    auto ext = (Encoder*)calloc(1, sizeof(Encoder));
    ext->type = d->subtype;
    ext->default_value = d->default_value;
    ext->step[CP_COARSE] = d->step[CP_COARSE];
    ext->step[CP_FINE] = d->step[CP_FINE];
    ext->range[0] = d->range[0];
    ext->range[1] = d->range[1];
    ext->inverse = false;
    return ext;
}

/** @brief Create the extension for rotary / infinite-slider entities. */
static void* field_create_rotary([[maybe_unused]] Entity* restrict entity, const SectorDescriptor* d) {
    auto ext = (Rotary*)calloc(1, sizeof(Rotary));
    ext->default_value = d->default_value;
    ext->step[CP_COARSE] = d->step[CP_COARSE];
    ext->step[CP_FINE] = d->step[CP_FINE];
    ext->range[0] = d->range[0];
    ext->range[1] = d->range[1];
    return ext;
}

/** @brief Create the extension for socket entities. */
static void* field_create_socket([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] const SectorDescriptor* d) {
    auto ext = (Socket*)calloc(1, sizeof(Socket));
    ext->input = nullptr;
    ext->output = nullptr;
    ext->cord = nullptr;
    ext->connection = nullptr;
    ext->connected = false;
    ext->has_data = false;
    return ext;
}

/** @brief Create the extension for textbox entities (buffer is embedded). */
static void* field_create_textbox([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] const SectorDescriptor* d) {
    return calloc(1, sizeof(Textbox));
}

/** @brief Create the extension for nested-node entities (frame allocated in init). */
static void* field_create_node_ext([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] const SectorDescriptor* d) {
    return calloc(1, sizeof(EntityNode));
}

/** @brief Create the extension for momentary button entities. */
static void* field_create_momentary([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] const SectorDescriptor* d) {
    return calloc(1, sizeof(Momentary));
}

/** @brief Create the extension for sprite-button entities. */
static void* field_create_sprite_button([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] const SectorDescriptor* d) {
    return calloc(1, sizeof(SpriteButton));
}

/** @brief Default creator — no extension (canvas, and plugin types before registration). */
static void* field_create_none([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] const SectorDescriptor* d) {
    return nullptr;
}

/** @brief Default destructor — extension freed by fieldDestroyField itself. */
static void field_free_none([[maybe_unused]] Entity* restrict entity) {}

/** @brief Free a socket's cord spline buffer. */
static void field_free_socket(Entity* restrict entity) {
    auto ext = (Socket*)entity->extension;
    if(ext->cord) free(ext->cord);
}

/** @brief Free a nested node's frame buffer. */
static void field_free_node_ext(Entity* restrict entity) {
    auto ext = (EntityNode*)entity->extension;
    if(ext->frame) {
        field_frame_flush(ext->frame);
        free(ext->frame);
    }
}

/** @} */

/**
 * @brief Create an entity inside a node from a @ref SectorDescriptor.
 * @details Allocates the entity in the node's contiguous array, initialises
 *          the type-specific extension struct via create_entity[] (plugins
 *          hook their own sector type), registers the entity in the
 *          stencil layer, and wires up any callback links.
 * @param node        Target node (must have capacity).
 * @param descriptor  Entity blueprint.
 * @return Pointer to the newly created entity.
 */
[[nodiscard]] Entity* fieldCreateEntity(Node* restrict node, const SectorDescriptor* descriptor) {
    if (node->entities >= node->capacity) {
        node->capacity = node->capacity * 2 + 4;
        node->at = realloc(node->at, node->capacity * sizeof(Entity));
    }
    auto pos = node->entities++;
    auto entity = &node->at[pos];

    entity->index                    = pos;
    entity->uid                      = descriptor->id;
    entity->type                     = descriptor->type;
    entity->core_type                = descriptor->core_type;
    entity->bounds.l                 = descriptor->bounds.l;
    entity->bounds.t                 = descriptor->bounds.t;
    entity->bounds.r                 = descriptor->bounds.l + descriptor->bounds.w;
    entity->bounds.b                 = descriptor->bounds.t + descriptor->bounds.h;
    entity->width                    = descriptor->bounds.w;
    entity->height                   = descriptor->bounds.h;
    entity->value[CP_COARSE]         = (float)(int)descriptor->default_value;
    entity->value[CP_FINE]           = descriptor->default_value - (float)(int)descriptor->default_value;
    entity->repaint                  = true;
    entity->flags                    = descriptor->flags;
    entity->visible                  = true;
    /* The Entity array comes from malloc (fieldCreateNode) — every field must be
     * initialised here; field_draw_button reads hovered before the first hit
     * test pass can set it. */
    entity->hovered                  = false;
    entity->extension                = nullptr;
    entity->parent                   = node;

    /* Extension allocation is dispatch-table driven so plugins can hook their
     * own registered sector type without touching this code. */
    entity->extension = create_entity[entity->type](entity, descriptor);

    for(uint32_t i = 0; i < F_CE_LIMIT; ++i) {
        entity->callback[i] = &field_fuse_link;
    }

    if(!(descriptor->flags & TRANSPARENT)) {
        field_draw_ltrb_f (
            &node->buffer,
            &entity->bounds,
            entity->index
        );
    }

    init_entity[entity->type](entity);
    if(descriptor->type == ST_TEXTBOX && descriptor->label) {
        auto ext = (Textbox*)entity->extension;
        strncpy(ext->text, descriptor->label, TEXTBOX_SIZE - 1);
        ext->text[TEXTBOX_SIZE - 1] = '\0';
    }

    if(descriptor->callback_target_id) {
        auto target = field_find_entity_by_id(node->parent, descriptor->callback_target_id);
        if(target) {

            if(descriptor->callback_event == F_CE_REPAINT)
                field_add_mod_link(entity, target, descriptor->callback_event, field_set_repaint);
            else
                field_add_mod_link(entity, target, descriptor->callback_event, field_value_to_textbox);
        }
    }

    return entity;
}

/**
 * @brief Create a new field (canvas) with all render layers initialised.
 * @details Allocates the field struct, all @ref FieldLayer frame buffers,
 *          the node array (with node 0 as the root canvas entity), and
 *          initialises interaction state.
 * @param x      Left position in screen coordinates.
 * @param y      Top position in screen coordinates.
 * @param w      Width in pixels.
 * @param h      Height in pixels.
 * @param size   Initial node capacity.
 * @param flags  Field flags (@ref FieldFlags).
 * @return Pointer to the newly created field.
 */
[[nodiscard]] Field* fieldCreateField(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t size, uint32_t flags) {
    field_sector_tables_init();
    Field *field = malloc(sizeof(Field));

    field->bounds.l     = x;
    field->bounds.t     = y;
    field->bounds.r     = x + w;
    field->bounds.b     = y + h;
    field->width        = w;
    field->height       = h;

    for(int i = 0; i < SP_LIMIT; ++i) {
        field->memory[i] = (point32s) { .x = 0, .y = 0 };
    }

    field->drag         = false;
    field->move         = false;
    field->capacity     = size + 1u;
    field->repaint      = true;
    field->flags        = flags;
    field->step         = 25;
    field->policy_scale_init = 2;
    field->policy_scale_num  = 1;
    field->policy_scale_den  = 8;
    field->staging      = false;
    field->connecting   = false;
    field->current[IP_NODE] = 0;
    field->current[IP_ENTITY] = 0;
    field->pressed      = nullptr;
    field->frame_hooks  = 0;
    field->min_frame_ms = 0;

    if(true) {
        for(uint32_t i = 0; i < CC; ++i) {
            field->layer[i] = malloc(sizeof(Frame));
            /* Window heap policy: policy_scale_init x the window size at creation
               — resizes within the headroom never reallocate (see
               field_frame_resize). */
            field_frame_init_cap(field->layer[i], w, h, (size_t)w * h * field->policy_scale_init);
        }

        field_frame_clr(field->layer[SC]);
        field_frame_clr(field->layer[SN]);
        field_frame_fill(field->layer[BG], BACKGROUND);
    }

    /* capacity is size + 1 (root node + size module nodes) — allocate to match,
       otherwise fieldCreateNode writes past the array once all slots are used. */
    field->node = malloc(field->capacity * sizeof(Node));
    /* Root canvas buffer is window-sized — same policy_scale_init policy as the layers. */
    field_frame_init_cap(&field->node->buffer, w, h, (size_t)w * h * field->policy_scale_init);
    field->nodes = 1;
    field->node[0].entities = 1;
    field->node[0].capacity = size;
    field->node[0].at = malloc(field->node[0].capacity * sizeof(Entity));
    field->node[0].parent = field;
    for(uint32_t i = 0; i < field->node[0].capacity; i++) field->node[0].at[i].index = i;
    field->node[0].index = 0;
    field->node[0].visible = true;
    field->node[0].anchors = NONE;

    auto canvas = &field->node[0].at[0];
    /* The canvas entity is built by hand on malloc'd memory, not via
     * fieldCreateEntity — zero it so extension is NULL (field_release_socket and
     * fieldDestroyField both inspect it) and flags/target[] are defined. */
    memset(canvas, 0, sizeof(Entity));

    canvas->type = ST_CANVAS;
    canvas->parent = &field->node[0];
    canvas->repaint = true;

    for(uint32_t i = 0; i < F_CE_LIMIT; ++i) {
        canvas->callback[i] = &field_fuse_link;
    }

    return field;
}

/**
 * @brief Destroy a field and free all associated resources.
 * @details Frees all layer frames, all entity extensions (including
 *          type-specific allocations like socket cords, CRT buffers),
 *          node arrays, and the field struct itself.
 * @param field  Field to destroy (must not be used after this call).
 */
void fieldDestroyField(Field* restrict field) {
    for(uint32_t i = 0; i < CC; ++i) {
        field_frame_flush(field->layer[i]);
        free(field->layer[i]);
    }
    for(uint32_t n = 0; n < field->nodes; ++n) {
        for(uint32_t i = 0; i < field->node[n].entities; ++i) {
            auto s = &field->node[n].at[i];
            if(!s->extension) continue;

            /* Type-specific teardown is dispatch-table driven — plugins free
             * their own resources via free_entity[their type]. */
            free_entity[s->type](s);
            free(s->extension);
        }
        free(field->node[n].at);
        /* The node-local stencil buffer (resized by field_anchor_node) is owned
         * by the node — release it here. */
        field_frame_flush(&field->node[n].buffer);
    }
    free(field->node);
    free(field);
}


/**
 * @brief Create a new (hidden) node inside a field.
 * @details The node is created invisible; call fieldPlaceNode() to position
 *          and show it on the canvas.
 * @param field  Owning field.
 * @param w      Node width in pixels.
 * @param h      Node height in pixels.
 * @param size   Initial entity capacity.
 * @return Pointer to the newly created node.
 */
[[nodiscard]] static inline Node* fieldCreateNode(Field* restrict field, uint32_t w, uint32_t h, size_t size) {

    auto index = field->nodes;

    if (index >= field->capacity) {
        field->capacity = field->capacity * 2 + 4;
        field->node = realloc(field->node, field->capacity * sizeof(Node));
    }

    field->node[index].width = w;
    field->node[index].height = h;
    field->node[index].capacity = size;
    field->node[index].entities = 0;
    field->node[index].parent = field;
    field->node[index].index = index;
    field->node[index].visible = false;
    field->node[index].anchors = NONE;
    
    field->node[index].at = malloc(size * sizeof(Entity));
    /* Node buffers resize with anchored nodes — same policy_scale_init policy. */
    field_frame_init_cap(&field->node[index].buffer, w, h, (size_t)w * h * field->policy_scale_init);
    
    ++field->nodes;
    return &field->node[index];
}

/**
 * @brief Place a node on the canvas at the given position (makes it visible).
 * @details Copies the node's buffer into the stencil layers, translates
 *          all child entity bounds to screen space, and marks everything
 *          for repaint.
 * @param field  Owning field.
 * @param node   Node to place.
 * @param x      Left position in screen coordinates.
 * @param y      Top position in screen coordinates.
 */
static inline void fieldPlaceNode(Field* restrict field, Node* restrict node, uint32_t x, uint32_t y) {
    node->visible = true;
    field_draw_ltrb_f(node->parent->layer[SN], &(ltrb32u) { .l = x, .t = y, x + node->width, y + node->height }, node->index);
    /* The node OWNS its whole SC rect: clear it first, then copy the local
     * entity buffer. copy_at skips zero pixels, so without the clear the
     * bare frame (and TRANSPARENT entities) would leak the SC value of the
     * node beneath, and the hit test would resolve that leaked value as a
     * node-local entity index of THIS node — a wrong entity. With the
     * clear, SC 0 inside the node rect means the node's carrier (at[0]). */
    field_draw_ltrb_f(node->parent->layer[SC], &(ltrb32u) { .l = x, .t = y, x + node->width, y + node->height }, 0);
    field_frame_copy_at(node->parent->layer[SC], &node->buffer, x, y);
    /* SN changed — the canvas grid is drawn around node areas and must be
     * redrawn. Node 0, entity 0 is the root canvas (see fieldCreateField). */
    field->node[0].at[0].repaint = true;

    for(uint32_t i = 0; i < node->entities; ++i) {
        auto bounds = &node->at[i].bounds;
        bounds->l += x;
        bounds->t += y;
        bounds->r += x;
        bounds->b += y;

        node->at[i].repaint = true;
    }
    field->repaint = true;

    /* Anchored nodes snap to the window borders immediately at placement. */
    if(node->anchors != NONE)
        field_anchor_node(field, node);
}

/** @brief Rebuild the hit-test stencils (SC/SN) from all visible nodes.
 *  @details SC/SN are a pure function of the visible nodes: SN is each node's
 *           ST_NODE frame rect stamped with the node index, SC is the
 *           node-local entity stencil (node->buffer) copied at the frame
 *           position — the same stamping fieldPlaceNode/field_anchor_node do.
 *           Nodes are stamped in index order, so a later (higher) node wins
 *           where rects overlap. Each node's SC rect is CLEARED before its
 *           local entity buffer is copied (copy_at skips zero pixels): the
 *           topmost node owns its WHOLE rect — bare frame and TRANSPARENT
 *           entities read SC 0, which the hit test resolves to the node's
 *           carrier entity (at[0], ST_NODE), never to a node beneath.
 *           Node 0 is the canvas and is not stamped: SC/SN value 0 outside
 *           every visible node means "no entity/node". */
void field_rebuild_stencils(Field* restrict field) {
    field_frame_clr(field->layer[SC]);
    field_frame_clr(field->layer[SN]);
    for(uint32_t n = 1; n < field->nodes; ++n) {
        if(!field->node[n].visible) continue;

        /* The ST_NODE (frame) entity's bounds are the node's screen rect. */
        Entity* frame_entity = nullptr;
        for(uint32_t i = 0; i < field->node[n].entities; ++i) {
            if(field->node[n].at[i].type == ST_NODE) {
                frame_entity = &field->node[n].at[i];
                break;
            }
        }
        if(!frame_entity) continue;

        field_draw_ltrb_f(field->layer[SN], &frame_entity->bounds, n);
        /* own the whole SC rect before copying the local entity stencil
         * (same as fieldPlaceNode) */
        field_draw_ltrb_f(field->layer[SC], &frame_entity->bounds, 0);
        field_frame_copy_at(field->layer[SC], &field->node[n].buffer,
                        frame_entity->bounds.l, frame_entity->bounds.t);
    }
}

/** @brief Show or hide a node on the canvas.
 *  @details Hiding erases the node's screen rectangle from the visual layers
 *           (NG/TL/FG/ST), so no stale pixels remain — the node covering that
 *           region (e.g. the viewport) must repaint it, which the host triggers
 *           via the covering node's repaint flag. Both directions then rebuild
 *           the SC/SN stencils from the visible nodes (field_rebuild_stencils):
 *           a hidden node's rect falls through to the node beneath it, and a
 *           shown node re-stamps its entity stencil — a plain buffer copy alone
 *           cannot restore it, because field_frame_copy_at skips zero pixels
 *           (TRANSPARENT labels would leave holes in SC). Showing also marks
 *           all child entities for repaint. */
void field_set_node_visible(Field* restrict field, Node* restrict node, bool visible) {
    if (node->visible == visible) return;
    if (node->entities == 0) { node->visible = visible; return; }
    const ltrb32u r = node->at[0].bounds;   /* the ST_NODE carrier entity, screen space */
    if (!visible) {
        static constexpr uint32_t layers[] = { NG, TL, FG, ST };
        for (uint32_t i = 0; i < (uint32_t)(sizeof(layers) / sizeof(layers[0])); ++i)
            field_draw_ltrb_f(field->layer[layers[i]], &r, 0x0);
    } else {
        for (uint32_t i = 0; i < node->entities; ++i)
            node->at[i].repaint = true;
    }
    node->visible = visible;
    field_rebuild_stencils(field);
    field->repaint = true;
}

/** Entity Utility ************************************************************************************************************/

/**
 * @brief Find an entity by its unique ID across all nodes in a field.
 * @param field  Field to search.
 * @param id     Entity UID to find (0 returns @c NULL immediately).
 * @return Pointer to the entity, or @c NULL if not found.
 */
[[nodiscard]] Entity* field_find_entity_by_id(Field* restrict field, uint32_t id) {
    if(!id) return nullptr;

    for(uint32_t n = 0; n < field->nodes; ++n) {
        for(uint32_t i = 0; i < field->node[n].entities; ++i) {
            if(field->node[n].at[i].uid == id) return &field->node[n].at[i];
        }
    }
    return nullptr;
}
/** @brief No-op placeholder (reserved for future use). */
void field_empty() {}

/** @brief No-op callback — default fuse for unused callback slots.
 *  @param a  Ignored.
 *  @param b  Ignored.
 */
void field_fuse_link([[maybe_unused]] Entity* a, [[maybe_unused]] Entity* b) {}

/**
 * @brief Move an entity to new bounds, updating the foreground and stencil layers.
 * @param entity  Entity to move.
 * @param bounds  New screen-space bounding box.
 */
void field_move_entity(Entity* restrict entity, const ltrb32u* restrict bounds) {
    auto field = entity->parent->parent;
    field_draw_ltrb_f(field->layer[FG], &entity->bounds, 0x0);
    if(!(entity->flags & TRANSPARENT)) {
        field_draw_ltrb_f(field->layer[SC], &entity->bounds, 0x0);
        field_draw_ltrb_f(field->layer[SC], bounds, entity->index);
    }
    entity->bounds = *bounds;
}

/**
 * @brief Register a modular link (callback) from source to target entity.
 * @param source  Source entity (fires the callback).
 * @param target  Target entity (receives the callback).
 * @param type    Callback event type (@ref CallbackEvent).
 * @param fn      Callback function pointer.
 */
void field_add_mod_link(Entity* source, Entity* target, CallbackEvent type, void (*fn)(Entity*, Entity*)) {
    source->callback[type] = fn;
    source->target[type] = target;
}

/**
 * @brief Set the text content of a textbox entity.
 * @param entity  Textbox entity (must be of type ST_TEXTBOX).
 * @param text    Null-terminated text (truncated to TEXTBOX_SIZE-1 chars).
 */
void field_set_text_data(Entity* restrict entity, const char* restrict text) {
    auto ext = (Textbox*)entity->extension;
    strncpy(ext->text, text, TEXTBOX_SIZE - 1);
    ext->text[TEXTBOX_SIZE - 1] = '\0';
    entity->repaint = true;
}

/** @brief Copy a slider's value into a textbox as a formatted string (2 decimal places).
 *  @param slider  Source slider/encoder entity.
 *  @param tbox    Target textbox entity.
 */
static void field_value_to_textbox(Entity* restrict slider, Entity* restrict tbox) {
    int precision = 2;
    auto ext = (Textbox*)tbox->extension;
    char *text = ext->text;
    float val = slider->value[CP_COARSE] + slider->value[CP_FINE];
    snprintf(text, TEXTBOX_SIZE, "%.*f", precision, val);
    tbox->repaint = true;
}

/** @brief Mark the target entity for repaint (callback helper).
 *  @param _src    Ignored source entity.
 *  @param target  Entity to mark dirty.
 */
static inline void field_set_repaint([[maybe_unused]] Entity* restrict _src, Entity* restrict target) {
    target->repaint = true;
}

/** Hit Test ******************************************************************************************************************/

/**
 * @brief Handle mouse-button press: hit-test, snapshot state, dispatch press.
 * @details Reads the stencil layers to find the entity under the cursor,
 *          stores cursor positions in Field::memory, snapshots slider/encoder
 *          values, and dispatches the type-specific press handler.
 * @param field   Target field.
 * @param x       Mouse X coordinate.
 * @param y       Mouse Y coordinate.
 * @param button  Button/modifier bitmask (@ref ControlModifier).
 */
void field_hit_test_down(Field* restrict field, int x, int y, uint32_t button) {
    auto uide = field_frame_get(field->layer[SC], x, y);
    auto uidn = field_frame_get(field->layer[SN], x, y);
    field->current[IP_NODE] = uidn;
    field->current[IP_ENTITY] = uide;
    if(uidn >= field->nodes || uide >= field->node[uidn].entities) return;
    auto p = &field->node[uidn].at[uide];
    if(!p) return;

    field->pressed = p;
    field->memory[SP_LT_PRESS].x = p->bounds.l;
    field->memory[SP_LT_PRESS].y = p->bounds.t;

    field->memory[SP_CURSOR_PRESS].x = x;
    field->memory[SP_CURSOR_PRESS].y = y;

    field->memory[SP_CURSOR_PRIOR].x = x;
    field->memory[SP_CURSOR_PRIOR].y = y;

    // Snapshot value at drag start for slider/encoder types
    switch(p->type) {
        case ST_SLIDER: {
            auto ext = (Slider*)p->extension;
            ext->memory[CP_COARSE] = p->value[CP_COARSE];
            ext->memory[CP_FINE] = p->value[CP_FINE];
        }
        break;
        case ST_ENCODER: {
            auto ext = (Encoder*)p->extension;
            ext->memory[CP_COARSE] = p->value[CP_COARSE];
            ext->memory[CP_FINE] = p->value[CP_FINE];
        }
        break;
        default:
        break;
    }

    if(p->flags & INTERCON) {
        if(button == RMB) {
            field_disconnect(field->pressed);
        }
        else
            field->connecting = true;
    }

    if (p->flags & MOVEABLE) {
        if (button == LMB) field->drag = true;
        field->staging = true;
        if(p->type == ST_NODE) {
            auto ext = (EntityNode*)p->extension;
            ext->staging = true;
            field_draw_ltrb_f(
                p->parent->parent->layer[SN],
                &p->bounds,
                0x0
            );
            /* SN changed — restore the canvas grid under the node's old area. */
            field->node[0].at[0].repaint = true;
        }

    }
    else {
        set_entity[p->type](field->pressed, x, y);
    }
    field->repaint = true;

    p->callback[F_CE_PRESS](p, p->target[F_CE_PRESS]);
}

/** Debug Overlay *************************************************************************************************************/

#ifdef DEBUG_OVERLAY
/** @brief Draw the debug overlay with entity diagnostic information.
 *  @details Renders entity bounds, type, UID, value, flags, and socket/CRT
 *           state as text on the DO layer.
 *  @param field   Target field.
 *  @param entity  Entity under the cursor (may be @c NULL).
 */
static inline void field_draw_debug_overlay(Field* restrict field, const Entity* restrict entity) {
    constexpr uint32_t colour = 0xFF'FF'FF'90;
    field_frame_fill(field->layer[DO], 0);
    uint32_t voffset = 10;
    uint32_t vstep = 12;
    uint32_t row = 0;

    fieldDrawTextLabel(field->layer[DO], gtFont, 8,    "#", 10, voffset + vstep * row++, 100, 10, colour);

    if(!entity) return;

    // field_frame_copy_with_alpha(field->layer[DO], field->layer[SC], 0x30);

    field_draw_rect_o(field->layer[DO], 
            entity->bounds.l,
            entity->bounds.t, 
            entity->bounds.r,
            entity->bounds.b, 
            ERROR);

    char buffer[128];
    snprintf(buffer, 128, "CONTROL INDEX: %u", entity->index);
    fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
    snprintf(buffer, 128, "CORE TYPE    : %u", entity->core_type);
    fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
    snprintf(buffer, 128, "CONTROL UID  : %x", entity->uid);
    fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
    snprintf(buffer, 128, "NODE INDEX   : %u", entity->parent->index);
    fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
    snprintf(buffer, 128, "NODE UID     : %x", entity->parent->uid);
    fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
    if(entity->type == ST_SOCKET) {
        auto ext = (Socket*)entity->extension;
        snprintf(buffer, 128, "IS CONNECTED : %d", ext->connected);
        fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
        snprintf(buffer, 128, "CONNECTION   : %p", (void*)ext->connection);
        fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
        snprintf(buffer, 128, "HAS DATA     : %d", ext->has_data);
        fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
        if(ext->input) {
            snprintf(buffer, 128, "INPUT        : %f", *ext->input);
            fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
        }
        if(ext->output) {
            snprintf(buffer, 128, "OUTPUT       : %f", *ext->output);
            fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
        }
    }
    snprintf(buffer, 128, "VALUE COARSE : %f", entity->value[0]);
    fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
    snprintf(buffer, 128, "VALUE FINE   : %f", entity->value[1]);
    fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
    snprintf(buffer, 128, "FLAGS        : %b", entity->flags);
    fieldDrawTextLabel(field->layer[DO], gtFont, 8, buffer, 10, voffset + vstep * row++, 100, 10, colour);
    atomic_store_explicit(&force_repaint, true, memory_order_release);
}
#endif
/**
 * @brief Handle mouse move: detect hover enter/leave and update cursor state.
 * @details Compares the stencil hit with the currently hovered entity and
 *          dispatches enter/leave handlers when it changes. The leave target
 *          is the previous @c current[] entry — the entity that was actually
 *          hovered — so it is always un-hovered (the old prior[] copy lagged
 *          one change behind and left stale hover highlights).
 * @param field  Target field.
 * @param x      Mouse X coordinate.
 * @param y      Mouse Y coordinate.
 */
void field_hit_test(Field* restrict field, int x, int y) {
    auto uid_e = field_frame_get(field->layer[SC], x, y);
    auto uid_n = field_frame_get(field->layer[SN], x, y);

    if(field->current[IP_ENTITY] != uid_e || field->current[IP_NODE] != uid_n) {
        auto prev_node = field->current[IP_NODE];
        auto prev_uid  = field->current[IP_ENTITY];
        if(prev_node >= field->nodes || prev_uid >= field->node[prev_node].entities) return;
        if(uid_n >= field->nodes || uid_e >= field->node[uid_n].entities) return;
        auto prev    = &field->node[prev_node].at[prev_uid];
        auto current = &field->node[uid_n].at[uid_e];

        #ifdef DEBUG_OVERLAY
            field_draw_debug_overlay(field, current);
        #endif

        field->current[IP_ENTITY] = uid_e;
        field->current[IP_NODE]   = uid_n;

        prev->hovered = false;
        prev->repaint = true;
        leave_entity[prev->type](prev, x, y);

        current->hovered = true;
        current->repaint = true;
        enter_entity[current->type](current, x, y);

        field->repaint = true;
    }
}

/**
 * @brief Handle mouse-wheel scroll over the field.
 *  @details Hit-tests at (x, y) and forwards the scroll delta to the entity
 *           under the cursor via its scroll_entity[] handler. The hover state
 *           (@c current[], the entity's @c hovered flag) is deliberately LEFT
 *           as the hit test set it: clearing it here would make the next
 *           field_hit_test at the same pixel see a phantom hover transition,
 *           repaint the node's carrier (at[0]) — which paints its grey panel
 *           over the whole node rect in NG — while a fullscreen custom sector
 *           covering the frame (e.g. a viewport) skips its NG refill when its
 *           own signature is unchanged, leaving the panel grey on screen.
 *  @param field  Target field.
 *  @param x      Mouse X coordinate.
 *  @param y      Mouse Y coordinate.
 *  @param dx     Scroll delta X.
 *  @param dy     Scroll delta Y.
 */
void field_scroll(Field* restrict field, int x, int y, int dx, int dy) {
    field_hit_test(field, x, y);
    if(field->current[IP_ENTITY] != 0) {
        auto cn = field->current[IP_NODE];
        auto ce = field->current[IP_ENTITY];
        if(cn < field->nodes && ce < field->node[cn].entities)
            scroll_entity[field->node[cn].at[ce].type](&field->node[cn].at[ce], dx, dy);
    }
    field->repaint = true;
}

/** Present ******************************************************************************************************************/

/**
 * @brief Access a render layer for presentation.
 *  @param field  Target field.
 *  @param layer  Layer index (@ref FieldLayer).
 *  @return The layer's @ref Frame (field-sized, with a dirty rect).
 */
[[nodiscard]] Frame* field_layer(Field* restrict field, uint32_t layer) {
    return field->layer[layer];
}

/**
 * @brief Flatten all layers into a single RGBA frame at the given offset.
 *  @details Composites layers bottom-to-top (BG, NG, FG, TL, ST, [DO]),
 *           skipping transparent (zero) pixels. Zero pixels are the "no draw"
 *           convention of every layer primitive (see field_frame_copy_at), and
 *           all palette colours are opaque, so a non-zero copy is exact.
 *  @param field  Source field.
 *  @param out    Destination frame (must be initialised; not resized).
 *  @param xo     X offset of the field inside @p out.
 *  @param yo     Y offset of the field inside @p out.
 */
void field_composite(Field* restrict field, Frame* restrict out, uint32_t xo, uint32_t yo) {
    static constexpr uint32_t order[] = { BG, NG, FG, TL, ST
        #ifdef DEBUG_OVERLAY
            , DO
        #endif
    };
    for(uint32_t li = 0; li < sizeof(order) / sizeof(order[0]); ++li) {
        const Frame* restrict f = field->layer[order[li]];
        for(uint32_t y = 0; y < f->height; ++y) {
            for(uint32_t x = 0; x < f->width; ++x) {
                const uint32_t px = f->data[x + y * f->width];
                if(px)
                    field_frame_set(out, xo + x, yo + y, px);
            }
        }
    }
    field_frame_mark(out, (int32_t)xo, (int32_t)yo,
                  (int32_t)(xo + field->width - 1), (int32_t)(yo + field->height - 1));
}

/**
 * @brief Handle mouse drag: forward to the pressed entity's drag handler.
 * @details Only MOVEABLE entities actually move: a pressed ST_NODE without the
 *          MOVEABLE flag (e.g. a docked panel's carrier) must NOT drag — its
 *          drag handler would stage/move the whole node. Control types
 *          (sliders, encoders, …) drag via their own handlers while pressed,
 *          so only the node case is gated here.
 * @param field  Target field.
 * @param x      Mouse X coordinate.
 * @param y      Mouse Y coordinate.
 */
void field_hit_test_drag(Field* restrict field, int x, int y) {
    if (!field->pressed) return;
    if (field->pressed->type == ST_NODE && !(field->pressed->flags & MOVEABLE)) return;
    drag_entity[field->pressed->type](field->pressed, x, y);
    field->repaint = true;
}

/**
 * @brief Handle mouse-button release: dispatch release handler and clear drag state.
 * @param field   Target field.
 * @param x       Mouse X coordinate.
 * @param y       Mouse Y coordinate.
 * @param button  Button/modifier bitmask (@ref ControlModifier).
 */
void field_hit_test_up(Field* restrict field, int x, int y, uint32_t button) {
    auto uid_e = field_frame_get(field->layer[SC], x, y);
    auto uid_n = field_frame_get(field->layer[SN], x, y);
    field->current[IP_NODE] = uid_n;
    field->current[IP_ENTITY] = uid_e;

    if(field->pressed) {
        release_entity[field->pressed->type](field->pressed, x, y);
        field->pressed = nullptr;
    }
    else {
 //       if(uid_n >= field->nodes || uid_e >= field->node[uid_n].entities) return;
        auto s = &field->node[uid_n].at[uid_e];
        if(!s) return;
        release_entity[s->type](s, x, y);
    }

    field->drag = false;
    field->move = false;
    field->connecting = false;
    field->repaint = true;

    switch (button) {
        case LMB:
            break;
        case MMB:
            break;
        case RMB:
            break;
        default:
            break; 
    } 
}

/** Entity Handlers ***********************************************************************************************************/

/** @brief Draw a checkbox widget (filled when checked).
 *  @param entity  Checkbox entity to draw.
 */
static void field_draw_checkbox(Entity* restrict entity) {
    auto field = entity->parent->parent;
    field_draw_ltrb_f(field->layer[FG], &entity->bounds, BUTTONS);
    field_draw_ltrb_o(field->layer[FG], &entity->bounds, BORDER);
    if(entity->value[CP_COARSE] > 0.5f)
        field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, entity->bounds.t + GAP, entity->bounds.r - GAP, entity->bounds.b - GAP, SELECTIONBACKGROUND);
    entity->repaint = false;
}

/**
 * @brief Draw all dirty entities across all visible nodes.
 * @details Iterates every node and entity, calling the type-specific draw
 *          handler for entities with the repaint flag set, then fires the
 *          F_CE_REPAINT callback. Clears the global repaint flag afterwards.
 * @param field  Field to render.
 */
void field_draw_scene(Field* restrict field) {
    for(uint32_t n = 0; n < field->nodes; ++n) {
        if(!field->node[n].visible) continue;
        for(uint32_t i = 0; i < field->node[n].entities; ++i) {
            auto entity = &field->node[n].at[i];
            if(entity->repaint) {
                draw_entity[entity->type](entity);
                entity->callback[F_CE_REPAINT](entity, entity->target[F_CE_REPAINT]);
            }
        }
    }
    field->repaint = false;
}

/** @brief Toggle a checkbox on press (handles radio-group exclusivity).
 *  @param entity  Checkbox entity.
 *  @param x       Mouse X (unused).
 *  @param y       Mouse Y (unused).
 */
static void field_set_checkbox(Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {
    auto coarse = &entity->value[CP_COARSE];
    auto ext = (Checkbox*)entity->extension;
    if(entity->flags & RADIO) {
        auto id = ext->radio_id;
        if(*coarse > 0.5f) return;
        else {
            *coarse = 1.0f;
            entity->repaint = true;
            auto field = entity->parent->parent;
            for(uint32_t n = 0; n < field->nodes; ++n) {
                for(uint32_t i = 0; i < field->node[n].entities; ++i) {
                    auto r = &field->node[n].at[i];
                    /* compare the CANDIDATE's group, not the pressed entity's —
                     * ext->radio_id == id is always true (id IS ext->radio_id);
                     * without r's own radio_id every radio in the field would be
                     * cleared on any radio click, across groups */
                    if((r->flags & RADIO) && r != entity &&
                       ((Checkbox*)r->extension)->radio_id == id) {
                        r->value[CP_COARSE] = 0.0f;
                        r->repaint = true;
                    }
                }
            }
        }
    }
    else {
        if (*coarse < 0.5f) *coarse = 1.0f;
        else *coarse = 0.0f;
    }
    entity->repaint = true;
}

/*** Slider *******************************************************************************************************************/

/** @brief Set a slider's value from a mouse drag position.
 *  @details Uses the cursor delta since the last event, scaled by the step size,
 *          and clamps to the configured range.
 *  @param entity  Slider entity.
 *  @param x       Mouse X coordinate.
 *  @param y       Mouse Y coordinate.
 */
static void field_set_slider(Entity* restrict entity, int x, int y) {
    const float v = 0.1f;
    const auto coarse = &entity->value[CP_COARSE];
    const auto fine = &entity->value[CP_FINE];
    auto ext = (Slider*)entity->extension;
    auto field = entity->parent->parent;

    float value = {};

    if(entity->flags & VERTICAL) {
        const int dy = field->memory[SP_CURSOR_PRIOR].y - y;
        const float inverse = ext->inverse ? -1.0f : 1.0f;
        const auto step = ext->step[CP_COARSE] * inverse;
        value = step * roundf((float)dy * v) + ext->memory[CP_COARSE];
    }
    else {
        const int dx = field->memory[SP_CURSOR_PRIOR].x - x;
        const float inverse = ext->inverse ? -1.0f : 1.0f;
        const auto step = ext->step[CP_COARSE] * inverse;
        value = - step * roundf((float)dx * v) + ext->memory[CP_COARSE];
    }

    if(value < ext->range[0]) {
        /* Rebase the drag base at the limit: the delta is measured from
         * SP_CURSOR_PRIOR, so without this the over-drag distance past the
         * limit would stay banked and the value would not leave the limit
         * until the cursor paid that distance back (hysteresis). */
        ext->memory[CP_COARSE] = ext->range[0];
        field->memory[SP_CURSOR_PRIOR].x = x;
        field->memory[SP_CURSOR_PRIOR].y = y;
        *coarse = ext->range[0];
        *fine = 0.0f;
    }
    else if(value > ext->range[1]) {
        ext->memory[CP_COARSE] = ext->range[1];
        field->memory[SP_CURSOR_PRIOR].x = x;
        field->memory[SP_CURSOR_PRIOR].y = y;
        *coarse = ext->range[1];
        *fine = 0.0f;
    }
    else *coarse = value;

    entity->repaint = true;
    entity->callback[F_CE_VALUE](entity, entity->target[F_CE_VALUE]);
}

/** @brief Draw a slider widget (supports subtypes SS_GRIP, SS_RIBBON, SS_BIPOLAR).
 *  @param entity  Slider entity to draw.
 */
static void field_draw_slider(Entity* restrict entity) {
    auto ext = (Slider*)entity->extension;
    auto coarse = &entity->value[CP_COARSE];
    auto fine = &entity->value[CP_FINE];
    auto field = entity->parent->parent;
    field_draw_ltrb_f(field->layer[FG], &entity->bounds, BUTTONS);
    field_draw_ltrb_o(field->layer[FG], &entity->bounds, BORDER);

    float frac = (*coarse - ext->range[0]) / (ext->range[1] - ext->range[0]);

    switch(ext->type) {
        case SS_GRIP:
            if(entity->flags & VERTICAL) {
                int h   = entity->bounds.b - entity->bounds.t - GRIP * 2 - GAP * 2;
                int pos = (int)((1.0f - frac) * (float)h) + entity->bounds.t + GRIP + GAP;
                field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, pos - GRIP,
                            entity->bounds.r - GAP, pos + GRIP, HIGHLIGHT);
            } else {
                int w   = entity->bounds.r - entity->bounds.l - GRIP * 2 - GAP * 2;
                int pos = (int)(frac * (float)w) + entity->bounds.l + GRIP + GAP;
                field_draw_rect_f(field->layer[FG], pos - GRIP, entity->bounds.t + GAP,
                            pos + GRIP, entity->bounds.b - GAP, HIGHLIGHT);
            }
            break;

        case SS_RIBBON:
            if(entity->flags & VERTICAL) {
                int h   = entity->bounds.b - entity->bounds.t - GAP * 2;
                int pos = (int)((1.0f - frac) * (float)h) + entity->bounds.t + GAP;
                field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, pos,
                            entity->bounds.r - GAP, entity->bounds.b - GAP, HIGHLIGHT);
            } else {
                int w   = entity->bounds.r - entity->bounds.l - GAP * 2;
                int pos = (int)(frac * (float)w) + entity->bounds.l + GAP;
                field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, entity->bounds.t + GAP,
                            pos, entity->bounds.b - GAP, HIGHLIGHT);
            }
            break;

        case SS_BIPOLAR: {
            float range_span = ext->range[1] - ext->range[0];
            float zero_frac = (0.0f - ext->range[0]) / range_span;
            float frac = (*coarse - ext->range[0]) / range_span;
            if(entity->flags & VERTICAL) {
                int h   = entity->bounds.b - entity->bounds.t - GAP * 2;
                int cy = entity->bounds.t + GAP + (int)((1.0f - zero_frac) * (float)h);
                int vy = entity->bounds.t + GAP + (int)((1.0f - frac) * (float)h);
                if(vy < cy) {
                    field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, vy,
                                entity->bounds.r - GAP, cy, HIGHLIGHT);
                } 
                else if(vy > cy) {
                    field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, cy,
                                entity->bounds.r - GAP, vy, HIGHLIGHT);
                }
            } 
            else {
                int w   = entity->bounds.r - entity->bounds.l - GAP * 2;
                int cx = entity->bounds.l + GAP + (int)(zero_frac * (float)w);
                int vx = entity->bounds.l + GAP + (int)(frac * (float)w);
                if(vx > cx) {
                    field_draw_rect_f(field->layer[FG], cx + 1, entity->bounds.t + GAP,
                                vx, entity->bounds.b - GAP, HIGHLIGHT);
                } 
                else if(vx < cx) {
                    field_draw_rect_f(field->layer[FG], vx, entity->bounds.t + GAP,
                                cx - 1, entity->bounds.b - GAP, HIGHLIGHT);
                }
            }
            break;
        }

        case SS_LIMIT:
        default:
            break;
    }
    entity->repaint = false;
}

/** @brief Adjust a slider's fine value via mouse scroll.
 *  @param entity  Slider entity.
 *  @param x       Scroll delta X (unused).
 *  @param y       Scroll delta Y.
 */
static void field_scroll_slider(Entity* restrict entity, [[maybe_unused]] int x, int y) {
    auto fine = &entity->value[CP_FINE];
    auto coarse = &entity->value[CP_COARSE];
    auto ext = (Slider*)entity->extension;
    const float inverse = ext->inverse ? -1.0f : 1.0f;
    const auto df = (float)y * ext->step[CP_FINE] * inverse;

    if((*coarse + df < ext->range[1]) && (*coarse + df > ext->range[0])) {
        *fine += df;
    }

    if((int)*fine != 0) {
        *coarse += (int)*fine;
        *fine = 0.0f;
    };

    entity->repaint = true;
    entity->callback[F_CE_VALUE](entity, entity->target[F_CE_VALUE]);
}

/*** Slider *******************************************************************************************************************/

/** @brief Set an encoder's value from a mouse drag (wraps at range edges).
 *  @param entity  Encoder entity.
 *  @param x       Mouse X coordinate.
 *  @param y       Mouse Y coordinate.
 */
static void field_set_encoder(Entity* restrict entity, int x, int y) {
    const float v = 0.1f;
    const auto coarse = &entity->value[CP_COARSE];
    const auto fine = &entity->value[CP_FINE];
    auto ext = (Encoder*)entity->extension;
    auto field = entity->parent->parent;

    float value = {};

    if(entity->flags & VERTICAL) {
        const int dy = field->memory[SP_CURSOR_PRIOR].y - y;
        const float inverse = ext->inverse ? -1.0f : 1.0f;
        const auto step = ext->step[CP_COARSE] * inverse;
        value = step * roundf((float)dy * v) + ext->memory[CP_COARSE];
    }
    else {
        const int dx = field->memory[SP_CURSOR_PRIOR].x - x;
        const float inverse = ext->inverse ? -1.0f : 1.0f;
        const auto step = ext->step[CP_COARSE] * inverse;
        value = - step * roundf((float)dx * v) + ext->memory[CP_COARSE];
    }

    if(value < ext->range[0]) {
        ext->inverse = !ext->inverse;
        ext->memory[CP_COARSE] = ext->range[0];
        field->memory[SP_CURSOR_PRIOR].x = x;
        field->memory[SP_CURSOR_PRIOR].y = y;
        *coarse = ext->range[0];
    }
    else if(value > ext->range[1]) {
        ext->inverse = !ext->inverse;
        ext->memory[CP_COARSE] = ext->range[1];
        field->memory[SP_CURSOR_PRIOR].x = x;
        field->memory[SP_CURSOR_PRIOR].y = y;
        *coarse = ext->range[1];
    }
    else *coarse = value;

    entity->repaint = true;
    entity->callback[F_CE_VALUE](entity, entity->target[F_CE_VALUE]);
}

/** @brief Draw an encoder widget (bar fill, respecting inverse state).
 *  @param entity  Encoder entity to draw.
 */
static void field_draw_encoder(Entity* restrict entity) {
    auto ext = (Encoder*)entity->extension;
    auto coarse = &entity->value[CP_COARSE];
    auto fine = &entity->value[CP_FINE];
    auto field = entity->parent->parent;
    field_draw_ltrb_f(field->layer[FG], &entity->bounds, BUTTONS);
    field_draw_ltrb_o(field->layer[FG], &entity->bounds, BORDER);

    float frac = (*coarse - ext->range[0]) / (ext->range[1] - ext->range[0]);

    if(entity->flags & VERTICAL) {
        int h   = entity->bounds.b - entity->bounds.t - GAP * 2;
        if(ext->inverse) {
            frac = 1.0f - frac;
            int pos = (int)((1.0f - frac) * (float)h) + entity->bounds.t + GAP;
            field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, entity->bounds.t + GAP,
                        entity->bounds.r - GAP, pos, HIGHLIGHT);
        } else {
            int pos = (int)((1.0f - frac) * (float)h) + entity->bounds.t + GAP;
            field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, pos,
                        entity->bounds.r - GAP, entity->bounds.b - GAP, HIGHLIGHT);
        }
    } 
    else {
        int w   = entity->bounds.r - entity->bounds.l - GAP * 2;
        int pos = (int)(frac * (float)w) + entity->bounds.l + GAP;
        if(ext->inverse) {
            frac = 1.0f - frac;
            pos = (int)(frac * (float)w) + entity->bounds.l + GAP;
            field_draw_rect_f(field->layer[FG], 
                        pos, 
                        entity->bounds.t + GAP,
                        entity->bounds.r - GAP, 
                        entity->bounds.b - GAP,
                        HIGHLIGHT);
        }
        else {
            field_draw_rect_f(field->layer[FG], 
                        entity->bounds.l + GAP, 
                        entity->bounds.t + GAP,
                        pos, 
                        entity->bounds.b - GAP,
                        HIGHLIGHT);
        }
    }

    entity->repaint = false;
}

/** @brief Adjust an encoder's value via mouse scroll (wraps at range edges).
 *  @param entity  Encoder entity.
 *  @param x       Mouse X (used for cursor tracking).
 *  @param y       Scroll delta.
 */
static void field_scroll_encoder(Entity* restrict entity, int x, int y) {
    const auto coarse = &entity->value[CP_COARSE];
    const auto fine = &entity->value[CP_FINE];
    auto ext = (Encoder*)entity->extension;
    auto field = entity->parent->parent;

    float value = {};

    if(entity->flags & VERTICAL) {
        const int dy = y;
        const float inverse = ext->inverse ? -1.0f : 1.0f;
        const auto step = ext->step[CP_FINE] * inverse;
        value = step * dy + *coarse;
    }
    else {
        const int dx = y;
        const float inverse = ext->inverse ? -1.0f : 1.0f;
        const auto step = ext->step[CP_FINE] * inverse;
        value = step * dx + *coarse;
    }

    if(value < ext->range[0]) {
        ext->inverse = !ext->inverse;
        ext->memory[CP_COARSE] = ext->range[0];
        field->memory[SP_CURSOR_PRIOR].x = x;
        field->memory[SP_CURSOR_PRIOR].y = y;
        *coarse = ext->range[0];
    }
    else if(value > ext->range[1]) {
        ext->inverse = !ext->inverse;
        ext->memory[CP_COARSE] = ext->range[1];
        field->memory[SP_CURSOR_PRIOR].x = x;
        field->memory[SP_CURSOR_PRIOR].y = y;
        *coarse = ext->range[1];
    }
    else *coarse = value;

    entity->repaint = true;
    entity->callback[F_CE_VALUE](entity, entity->target[F_CE_VALUE]);
}

/** @brief Draw a button widget (highlights on hover, accent when active).
 *  @param entity  Button entity to draw.
 */
static void field_draw_button(Entity* restrict entity) {
    auto field = entity->parent->parent;
    field_draw_ltrb_f(field->layer[FG], &entity->bounds, BUTTONS);
    field_draw_ltrb_o(field->layer[FG], &entity->bounds, BORDER);

    if(entity->hovered)
        field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, entity->bounds.t + GAP, entity->bounds.r - GAP, entity->bounds.b - GAP, ACTIVE);

    if(entity->value[CP_COARSE] > 0.5f)
        field_draw_rect_f(field->layer[FG], entity->bounds.l + GAP, entity->bounds.t + GAP, entity->bounds.r - GAP, entity->bounds.b - GAP, ACCENT);

    entity->repaint = false;
}

/** @brief Draw a rotary knob (selects sprite frame based on value).
 *  @param entity  Rotary entity to draw.
 */
static void field_draw_rotary(Entity* restrict entity) {
    auto field = entity->parent->parent;
    auto ext = (Rotary*)entity->extension;
    const auto range = ext->range[1] - ext->range[0];
    Sprite* spr = ext->sprite;
    const int f = ((entity->value[CP_COARSE] - ext->range[0]) / range) * spr->nframes;
    field_frame_copy_at(field->layer[FG], &spr->data[f], entity->bounds.l, entity->bounds.t);

    entity->repaint = false;
}

/** @brief Set a rotary knob's value from mouse drag (clamped to range).
 *  @param entity  Rotary entity.
 *  @param x       Mouse X coordinate.
 *  @param y       Mouse Y coordinate.
 */
static void field_set_rotary(Entity* restrict entity, int x, int y) {
    auto field = entity->parent->parent;
    auto coarse = &entity->value[CP_COARSE];
    auto ext = (Rotary*)entity->extension;
    const int dy = roundf((field->memory[SP_CURSOR_PRIOR].y - y)/ext->step[CP_COARSE]);
    const int dx = roundf((x - field->memory[SP_CURSOR_PRIOR].x)/ext->step[CP_COARSE]);

    *coarse += (dy + dx);

    if(*coarse < ext->range[0]) *coarse = ext->range[0];
    else if(*coarse > ext->range[1]) *coarse = ext->range[1];
    entity->repaint = true;

    field->memory[SP_CURSOR_PRIOR].x = (float)x;
    field->memory[SP_CURSOR_PRIOR].y = (float)y;
}

/** @brief Set an infinite slider's value from mouse drag (wraps around range).
 *  @param entity  Infinite-slider entity.
 *  @param x       Mouse X coordinate.
 *  @param y       Mouse Y coordinate.
 */
static void field_set_sprite_inf_slider(Entity* restrict entity, int x, int y) {
    auto field = entity->parent->parent;
    auto coarse = &entity->value[CP_COARSE];
    auto ext = (Rotary*)entity->extension;
    const int dy = roundf((y - field->memory[SP_CURSOR_PRIOR].y)/ext->step[CP_COARSE]);
    const int dx = roundf((field->memory[SP_CURSOR_PRIOR].x - x)/ext->step[CP_COARSE]);

    *coarse += (dy + dx);

    if(*coarse < ext->range[0]) *coarse += ext->range[0];
    else if(*coarse > ext->range[1]) *coarse -= ext->range[1];

    entity->repaint = true;
    field->memory[SP_CURSOR_PRIOR].x = (float)x;
    field->memory[SP_CURSOR_PRIOR].y = (float)y;
}

/** @brief Toggle a momentary/sprite button on press.
 *  @param entity  Button entity.
 *  @param x       Mouse X (unused).
 *  @param y       Mouse Y (unused).
 */
static void field_set_button(Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {
    auto coarse = &entity->value[CP_COARSE];
    if(*coarse < 0.5f) *coarse = 1.0f;
    else *coarse = 0.0f;
    entity->repaint = true;
}

/** @brief Handle button release (only fires if the same button was pressed).
 *  @param entity  Button entity under the cursor at release.
 *  @param x       Mouse X (unused).
 *  @param y       Mouse Y (unused).
 */
static void field_release_button(Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {
    auto field = entity->parent->parent;
    auto pressed = field->pressed; 
    auto coarse = &pressed->value[CP_COARSE];
    if(pressed) {
        if(pressed == entity) {
            if(*coarse < 0.5f) *coarse = 1.0f;
            else *coarse = 0.0f;
        }
        else *coarse = 0.0f;

        pressed->repaint = true;
    }
}

/** @brief Draw a sprite button (selects frame based on on/off state).
 *  @param entity  Sprite-button or sprite-checkbox entity.
 */
static void field_draw_sprite_button(Entity* restrict entity) {
    auto field = entity->parent->parent;
    Sprite* spr;
    if(entity->type == ST_SPRITE_CHECKBOX)
        spr = ((Checkbox*)entity->extension)->sprite;
    else
        spr = ((SpriteButton*)entity->extension)->sprite;

    /* The sprite is drawn centred inside the widget's bounds, so an icon can
     * be a couple of px smaller than the button it belongs to (offset 0 when
     * they are the same size). */
    int32_t ox = ((int32_t)entity->width  - (int32_t)spr->width)  / 2;
    int32_t oy = ((int32_t)entity->height - (int32_t)spr->height) / 2;
    if(ox < 0) ox = 0;
    if(oy < 0) oy = 0;
    if(entity->value[CP_COARSE] > 0.5f)
        field_frame_copy_at(field->layer[FG], &spr->data[1], entity->bounds.l + (uint32_t)ox, entity->bounds.t + (uint32_t)oy);
    else
        field_frame_copy_at(field->layer[FG], &spr->data[0], entity->bounds.l + (uint32_t)ox, entity->bounds.t + (uint32_t)oy);

    entity->repaint = false;
}

/** @brief Initialise a socket entity (allocates the Bezier cord buffer).
 *  @param entity  Socket entity to initialise.
 */
static void field_init_socket(Entity* restrict entity) {
    auto ext = (Socket*)entity->extension;
    ext->cord = (float*)calloc(SPLINE_SEGMENTS * 2, sizeof(float));
}

/** @brief Toggle a socket on press (starts a connection drag).
 *  @param entity  Socket entity.
 *  @param x       Mouse X (unused).
 *  @param y       Mouse Y (unused).
 */
static void field_set_socket(Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {
    auto coarse = &entity->value[CP_COARSE];
    if(*coarse < 0.5f) *coarse = 1.0f;
    else *coarse = 0.0f;
    entity->repaint = true;
}

/** @brief Draw a socket as a coloured circle (teal=input, red=output).
 *  @param entity  Socket entity to draw.
 */
static void field_draw_socket(Entity* restrict entity) {
    auto field = entity->parent->parent;
    // Continuous-space centre — pixel i spans [i, i+1), so the geometric
    // centre of [bounds.l, bounds.r) is their midpoint. This gives the AA
    // circle sub-pixel accuracy even when width is odd.
    const float cx = ((float)entity->bounds.l + (float)entity->bounds.r) * 0.5f;
    const float cy = ((float)entity->bounds.t + (float)entity->bounds.b) * 0.5f;
    const float r_outer = (float)entity->width * 0.5f;
    const float r_inner = (float)entity->width * 0.25f;
    const auto color = entity->core_type == F_CT_OUTPUT ? SOCKET_OUT : SOCKET_IN;

    field_draw_sdf_circle_fill(field->layer[FG], cx, cy, r_outer, color);
    field_draw_sdf_circle_fill(field->layer[FG], cx, cy, r_inner, BUTTONS);
    entity->repaint = false;
}

/** @brief Evaluate a cubic Bezier curve at parameter @c t.
 *  @param a  Start point (t=0).
 *  @param b  First control point.
 *  @param c  Second control point.
 *  @param d  End point (t=1).
 *  @param t  Parameter (0.0–1.0).
 *  @return Interpolated point on the curve.
 */
[[nodiscard]] static inline point field_interpolate_bezier(point a, point b, point c, point d, float t) [[reproducible]]
{
    const float ti = 1.0f - t;
    const float tsq = t * t;
    const float isq = ti * ti;

    const float fa = isq * ti;
    const float fb = 3.0f * t * isq;
    const float fc = 3.0f * tsq * ti;
    const float fd = tsq * t;

    point o = {
        .x = fa * a.x + fb * b.x + fc * c.x + fd * d.x,
        .y = fa * a.y + fb * b.y + fc * c.y + fd * d.y
    };

    return o;
}

/** @brief Drag a socket: update the Bezier cord spline to the cursor.
 *  @details If the socket is already connected, disconnects first.
 *           Computes a cubic Bezier from the socket centre to the cursor.
 *  @param entity  Socket entity being dragged.
 *  @param x       Mouse X coordinate.
 *  @param y       Mouse Y coordinate.
 */
static void field_drag_socket(Entity* restrict entity, int x, int y)
{
    auto field = entity->parent->parent;
    auto ext = (Socket*)entity->extension;
    if(ext->connected) {
        entity = ext->connection;
        ext = (Socket*)entity->extension;
        field->pressed = entity;
        field->current[IP_ENTITY] = entity->index;
        field->current[IP_NODE] = entity->parent->index;

        auto entity_ext = (Socket*)entity->extension;
        auto conn_ext = (Socket*)entity_ext->connection->extension;

        if(entity_ext->has_data) {
            memset(entity_ext->cord, 0, SPLINE_SEGMENTS * 2 * sizeof(float));
        }
        if(conn_ext->has_data) {
            memset(conn_ext->cord, 0, SPLINE_SEGMENTS * 2 * sizeof(float));
        }
        entity_ext->has_data = false;
        conn_ext->has_data = false;
        conn_ext->connected = false;
        entity_ext->connected = false;

    }

    auto o = entity->parent->parent;

    float xe = (float)x;
    float ye = (float)y;

    if(xe > o->width) xe = (float)o->width;
    else if(xe < 0.0f) xe = 0.0f;

    if(ye > o->height) ye = (float)o->height;
    else if(ye < 0.0f) ye = 0.0f;

    point a, b, c, d;

    const float xo = (float)entity->bounds.l + 0.5f * (float)entity->width;
    const float yo = (float)entity->bounds.t + 0.5f * (float)entity->height;

    a.x = xo;
    a.y = yo;

    b.x = (xe - xo) * (1.0f/3.0f) + xo;
    c.x = (xe - xo) * (2.0f/3.0f) + xo;

    if(ye < yo) {
        b.y = fabs(yo - ye) * (1.0f - 1.0E-6f) + ye;
        c.y = fabs(yo - ye) * (1.0E-6f) + ye;
    }
    else {
        b.y = fabs(yo - ye) * (1.0E-6f) + yo;
        c.y = fabs(yo - ye) * (1.0f - 1.0E-6f) + yo;
    }

    d.x = xe;
    d.y = ye;

    const float inc = 1.0f / (float)(SPLINE_SEGMENTS - 1) ;
    float t = 0.0;

    const auto uva = field_screen_to_uv(a.x, a.y, o->width, o->height);
    const auto uvb = field_screen_to_uv(b.x, b.y, o->width, o->height);
    const auto uvc = field_screen_to_uv(c.x, c.y, o->width, o->height);
    const auto uvd = field_screen_to_uv(d.x, d.y, o->width, o->height);

    for(uint32_t i = 0, j = 0; i < SPLINE_SEGMENTS; i++) {
        point uvp = field_interpolate_bezier(uva, uvb, uvc, uvd, t);

        ext->cord[j++] = uvp.x;
        ext->cord[j++] = uvp.y;

        t += inc;
    }

    ext->has_data = true;
}

/** @brief Drag a connected socket's cord to a new target position.
 *  @details Recomputes the Bezier spline for an already-connected socket pair.
 *  @param entity  Socket entity (one end of the connection).
 *  @param x       Target X coordinate.
 *  @param y       Target Y coordinate.
 */
static void field_drag_cord(Entity* restrict entity, int x, int y)
{
    auto ext = (Socket*)entity->extension;
    if(ext->connected) {
        if(ext->has_data) {
            memset(ext->cord, 0, SPLINE_SEGMENTS * 2 * sizeof(float));
        }
        auto conn_ext = (Socket*)ext->connection->extension;
        if(conn_ext->has_data) {
            memset(conn_ext->cord, 0, SPLINE_SEGMENTS * 2 * sizeof(float));
            conn_ext->has_data = false;
            conn_ext->connected = false;
        }
    }

    auto o = entity->parent->parent;

    float xe = (float)x;
    float ye = (float)y;

    if(xe > o->width) xe = (float)o->width;
    else if(xe < 0.0f) xe = 0.0f;

    if(ye > o->height) ye = (float)o->height;
    else if(ye < 0.0f) ye = 0.0f;

    point a, b, c, d;

    const float xo = (float)entity->bounds.l + 0.5f * (float)entity->width;
    const float yo = (float)entity->bounds.t + 0.5f * (float)entity->height;

    a.x = xo;
    a.y = yo;

    b.x = (xe - xo) * (1.0f/3.0f) + xo;
    c.x = (xe - xo) * (2.0f/3.0f) + xo;

    if(ye < yo) {
        b.y = fabs(yo - ye) * (1.0f - 1.0E-6f) + ye;
        c.y = fabs(yo - ye) * (1.0E-6f) + ye;
    }
    else {
        b.y = fabs(yo - ye) * (1.0E-6f) + yo;
        c.y = fabs(yo - ye) * (1.0f - 1.0E-6f) + yo;
    }

    d.x = xe;
    d.y = ye;

    const float inc = 1.0f / (float)(SPLINE_SEGMENTS - 1) ;
    float t = 0.0;

    const auto uva = field_screen_to_uv(a.x, a.y, o->width, o->height);
    const auto uvb = field_screen_to_uv(b.x, b.y, o->width, o->height);
    const auto uvc = field_screen_to_uv(c.x, c.y, o->width, o->height);
    const auto uvd = field_screen_to_uv(d.x, d.y, o->width, o->height);

    for(uint32_t i = 0, j = 0; i < SPLINE_SEGMENTS; i++) {
        point uvp = field_interpolate_bezier(uva, uvb, uvc, uvd, t);

        ext->cord[j++] = uvp.x;
        ext->cord[j++] = uvp.y;

        t += inc;
    }

    ext->has_data = true;
}

/** @brief Connect two socket entities (input ↔ output).
 *  @details Wires the input socket's @c input pointer to the output socket's
 *           @c output pointer. If the target was already connected, the old
 *           connection is cleaned up first.
 *  @param source  Source socket entity.
 *  @param target  Target socket entity.
 *  @return @c true if the connection was established, @c false if the
 *          core types are incompatible (e.g. input→input).
 */
[[nodiscard]] inline static bool field_connect(Entity* restrict source, Entity* restrict target) {
    auto ext_s = (Socket*)source->extension;
    auto ext_t = (Socket*)target->extension;

    if(source->core_type == F_CT_INPUT && target->core_type == F_CT_OUTPUT) {
        ext_s->input = ext_t->output;
        if(ext_s->input_link) *ext_s->input_link = ext_t->output;
    }
    else if(source->core_type == F_CT_OUTPUT && target->core_type == F_CT_INPUT) {
        ext_t->input = ext_s->output;
        if(ext_t->input_link) *ext_t->input_link = ext_s->output;
    }
    else return false;

    if(ext_t->connected) {
        if(ext_t->has_data) {
            memset(ext_t->cord, 0, SPLINE_SEGMENTS * 2 * sizeof(float));
            ext_t->has_data = false;
            ext_t->connected = false;
        }
        auto prev_conn_ext = (Socket*)ext_t->connection->extension;
        if(prev_conn_ext->has_data) {
            memset(ext_s->cord, 0, SPLINE_SEGMENTS * 2 * sizeof(float));
            prev_conn_ext->has_data = false;
            prev_conn_ext->connected = false;
        }
    }
    field_drag_cord(source, target->bounds.l + target->width / 2, target->bounds.t + target->height / 2);
    ext_s->connected = true;
    ext_t->connected = true;
    ext_s->connection = target;
    ext_t->connection = source;
    source->hovered = false;
    target->hovered = true;
    source->parent->parent->connecting = false;

    return true;
}

/** @brief Disconnect a socket entity from its current connection.
 *  @details Clears the input pointer (if input socket), resets connection
 *           state on both ends, and frees cord spline data.
 *  @param entity  Socket entity to disconnect.
 */
inline static void field_disconnect(Entity* restrict entity) {
    auto ext = (Socket*)entity->extension;
    auto target = ext->connection;

    if(entity->core_type == F_CT_INPUT) {
        ext->input = nullptr;
        if(ext->input_link) *ext->input_link = nullptr;
    }
    else if(target && target->core_type == F_CT_INPUT) {
        auto target_ext = (Socket*)target->extension;
        target_ext->input = nullptr;
        if(target_ext->input_link) *target_ext->input_link = nullptr;
    }

    if(ext->has_data) {
        memset(ext->cord, 0, SPLINE_SEGMENTS * 2 * sizeof(float));
        ext->has_data = false;
    }
    ext->connected = false;

    if(target) {
        auto target_ext = (Socket*)target->extension;
        if(target_ext->has_data) {
            memset(target_ext->cord, 0, SPLINE_SEGMENTS * 2 * sizeof(float));
        }

        target_ext->connected = false;
        target_ext->has_data = false;
        target_ext->connection = nullptr;
        ext->connection = nullptr;
    }
}

/** @brief Handle socket release: attempt to connect to the entity under the cursor.
 *  @param entity  Socket entity being released.
 *  @param x       Mouse X coordinate.
 *  @param y       Mouse Y coordinate.
 */
static void field_release_socket(Entity* restrict entity, int x, int y) {
    auto field = entity->parent->parent;
    auto target_uid = field_frame_get(field->layer[SC], x, y);
    auto target_nid = field_frame_get(field->layer[SN], x, y);
    if(target_nid >= field->nodes || target_uid >= field->node[target_nid].entities) return;
    auto target = &field->node[target_nid].at[target_uid];

    if(target->type != ST_SOCKET) {
        field_disconnect(entity);
        return;
    }

    auto target_ext = (Socket*)target->extension;
    if(target_ext->connected) field_disconnect(target);
    if(field_connect(entity, target)) return;
    field_disconnect(entity);
}

/** @brief Initialise a nested-node entity (allocates the node's frame buffer).
 *  @param entity  Node entity to initialise.
 */
static void field_init_node(Entity* restrict entity) {
    auto ext = (EntityNode*)entity->extension;
    auto field = entity->parent->parent;
    ext->frame = (Frame*)calloc(1, sizeof(Frame));
    /* Resized by field_anchor_node with the window — policy_scale_init policy. */
    field_frame_init_cap(ext->frame, entity->width, entity->height,
                      (size_t)entity->width * entity->height * field->policy_scale_init);
}

/** @brief Handle node press (prepares for potential drag).
 *  @param entity  Node entity.
 *  @param x       Mouse X (unused).
 *  @param y       Mouse Y (unused).
 */
static void field_set_node(Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {
    entity->repaint = true;
}

/** @brief Check whether an entity's bounds overlap another node in the stencil.
 *  @param entity  Entity to test.
 *  @return @c true if any pixel in the entity's bounds belongs to a different node.
 */
[[nodiscard]] static inline bool field_has_overlap(const Entity* restrict entity) {
    auto field = entity->parent->parent;
    const auto l = field->layer[SN];
    for(uint32_t y = entity->bounds.t; y < entity->bounds.b; ++y) {
        for(uint32_t x = entity->bounds.l; x < entity->bounds.r; ++x) {
            auto v = field_frame_get(l, x, y);
            if(v && v != entity->parent->index)
                return true;
        }
    }
    return false;
}

/** @brief Draw a node background (filled rect with border, or staging outline).
 *  @param entity  Node entity to draw.
 */
static void field_draw_node(Entity* restrict entity) {
    if(entity->visible) {
        auto field = entity->parent->parent;
        auto ext = (EntityNode*)entity->extension;
        auto l = ext->staging ? ST : NG;

        if(l == ST) {
            field_frame_clr(field->layer[l]);
            field_draw_ltrb_o(field->layer[l], &entity->bounds, field_has_overlap(entity) ? ERROR : HIGHLIGHT);
        }
        else {
            field_draw_ltrb_f(field->layer[l], &entity->bounds, SECONDBACKGROUND);
            field_draw_ltrb_o(field->layer[l], &entity->bounds, BORDER);
        }
        entity->repaint = false;
    }
}

/** @brief Drag a node on the canvas (grid-snapped movement).
 *  @param entity  Node entity being dragged.
 *  @param x       Mouse X coordinate.
 *  @param y       Mouse Y coordinate.
 */
static void field_drag_node(Entity* restrict entity, int x, int y)
{
    auto field = entity->parent->parent;
    bool moved = false;

    int dx = ((x - field->memory[SP_CURSOR_PRIOR].x) / field->step) * field->step;
    {
        int l = ((entity->bounds.l + dx) / field->step) * field->step;
        if((l >= 0) && (l + entity->width <= field->width)) {
            entity->bounds.l = l;
            entity->bounds.r = l + entity->width;
            moved = true;
        }
    }

    int dy = ((y - field->memory[SP_CURSOR_PRIOR].y) / field->step) * field->step;
    {
        int t = ((entity->bounds.t + dy) / field->step) * field->step;
        if((t >= 0) && (t + entity->height <= field->height)) {
            entity->bounds.t = t; 
            entity->bounds.b = t + entity->height;
            moved = true;
        }
    }

    if (moved) {
        
        field->memory[SP_CURSOR_PRIOR].x += dx;
        field->memory[SP_CURSOR_PRIOR].y += dy;
        
        entity->repaint = true;
        field->repaint = true;
    }
}

/** @brief Handle node release: snap back if overlapping, otherwise commit move.
 *  @details If the node overlaps another node, it snaps back to its original
 *           position. Otherwise, all child entities are translated to the
 *           new position and the move is committed.
 *  @param entity  Node entity being released.
 *  @param x       Mouse X (unused).
 *  @param y       Mouse Y (unused).
 */
static void field_release_node(Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y)
{
    auto field = entity->parent->parent;
    auto overlap = field_has_overlap(entity);

    ltrb32u ir = {
        .l = field->memory[SP_LT_PRESS].x, 
        .t = field->memory[SP_LT_PRESS].y, 
        .r = field->memory[SP_LT_PRESS].x + entity->width, 
        .b = field->memory[SP_LT_PRESS].y + entity->height
    };

    if(overlap) { 
        entity->bounds = ir;
        field_draw_ltrb_f(field->layer[SN], &ir, entity->parent->index);
        field_draw_ltrb_f(field->layer[NG], &ir, 0x0);

        for(uint32_t i = 0; i < entity->parent->entities; ++i) {
            entity->parent->at[i].repaint = true;
        }
    }
    else {
        field_draw_ltrb_f(field->layer[SN], &ir, 0x0);
        field_draw_ltrb_f(field->layer[SN], &entity->bounds, entity->parent->index);

        field_draw_ltrb_f(field->layer[NG], &ir, 0x0);
        field_draw_ltrb_f(field->layer[TL], &ir, 0x0);

        int dx = entity->bounds.l - field->memory[SP_LT_PRESS].x;
        int dy = entity->bounds.t - field->memory[SP_LT_PRESS].y;

        for(uint32_t i = 0; i < entity->parent->entities; ++i) {
            auto child = &entity->parent->at[i];
            if(child == entity) continue;

            ltrb32u r = {
                .l = child->bounds.l + dx,
                .t = child->bounds.t + dy,
                .r = child->bounds.r + dx,
                .b = child->bounds.b + dy
            };

            field_move_entity(child, &r); 

            if(child->type == ST_SOCKET) {
                auto child_ext = (Socket*)child->extension;
                if(child_ext->connected) {
                    auto target = child_ext->connection;
                    auto target_ext = (Socket*)target->extension;
                    if(child_ext->has_data) {
                        field_drag_cord(child, target->bounds.l + target->width / 2, target->bounds.t + target->height / 2);
                    }
                    else if(target_ext->has_data) {
                        field_drag_cord(target, child->bounds.l + child->width / 2, child->bounds.t + child->height / 2);
                    }
                }
            }

            child->repaint = true;
        }
    }

    field_frame_clr(field->layer[ST]);
    field->staging = false;
    auto ext = (EntityNode*)entity->extension;
    ext->staging = false;
    /* SN changed (node committed or snapped back) — redraw the canvas grid. */
    field->node[0].at[0].repaint = true;
    entity->repaint = true;
    field->repaint = true;
}

/** Field Resize / Anchoring **************************************************************************************************/

/**
 * @brief Resize/move a node so its anchored edges sit on the field borders.
 * @details The node's screen rectangle is the bounds of its ST_NODE (frame)
 *          entity. Anchor semantics: an anchored edge is glued to its window
 *          border; the opposite edge keeps the node's size. A node therefore
 *          stretches only between two opposing anchors (e.g. a menu bar with
 *          LEFT|RIGHT|TOP spans the window but keeps its height) and
 *          translates when a single edge is anchored (a RIGHT-anchored panel
 *          sticks to the right border without growing). Axes without any
 *          anchor keep the node's position and size.
 *          The node's local layout is unchanged — only the frame grows or the
 *          whole node translates — so child entities keep their positions
 *          relative to the node and are translated by the move delta.
 *          Stencil layers (SN/SC) and the visible layers (NG/TL/FG) are
 *          repaired over the union of the old and new rectangles.
 * @param field  Owning field.
 * @param node   Node to re-anchor (visible, with an ST_NODE entity).
 */
static void field_anchor_node(Field* restrict field, Node* restrict node) {
    /* The ST_NODE (frame) entity's bounds are the node's screen rectangle. */
    Entity* frame_entity = nullptr;
    for(uint32_t i = 0; i < node->entities; ++i) {
        if(node->at[i].type == ST_NODE) {
            frame_entity = &node->at[i];
            break;
        }
    }
    if(!frame_entity) return;

    const uint32_t a = node->anchors;
    const ltrb32u old = frame_entity->bounds;

    /* Anchored edge → glued to its border; opposite edge → keeps the node's
     * size. 64-bit intermediates keep a shrink from wrapping the unsigned
     * screen coordinates. */
    const uint32_t w = old.r - old.l;
    const uint32_t h = old.b - old.t;

    int64_t nl = old.l;
    int64_t nr = old.r;
    if (a & LEFT)       nl = field->bounds.l;
    else if (a & RIGHT) nl = (int64_t)field->bounds.r - (int64_t)w;
    if (a & RIGHT)      nr = field->bounds.r;
    else if (a & LEFT)  nr = (int64_t)field->bounds.l + (int64_t)w;

    int64_t nt = old.t;
    int64_t nb = old.b;
    if (a & TOP)         nt = field->bounds.t;
    else if (a & BOTTOM) nt = (int64_t)field->bounds.b - (int64_t)h;
    if (a & BOTTOM)      nb = field->bounds.b;
    else if (a & TOP)    nb = (int64_t)field->bounds.t + (int64_t)h;

    /* Anchored axes stay inside the field and non-empty (a node wider/taller
     * than the window is cropped to it). Free axes are not clamped — a shrink
     * may leave the node offscreen, which the bounds-checked draw/stencil
     * primitives handle safely. */
    if (a & (LEFT | RIGHT)) {
        if (nl < (int64_t)field->bounds.l) nl = field->bounds.l;
        if (nr > (int64_t)field->bounds.r) nr = field->bounds.r;
        if (nr <= nl) nr = nl + 1;
    }
    if (a & (TOP | BOTTOM)) {
        if (nt < (int64_t)field->bounds.t) nt = field->bounds.t;
        if (nb > (int64_t)field->bounds.b) nb = field->bounds.b;
        if (nb <= nt) nb = nt + 1;
    }

    const ltrb32u rect = {
        .l = (uint32_t)nl,
        .t = (uint32_t)nt,
        .r = (uint32_t)nr,
        .b = (uint32_t)nb,
    };
    if(rect.l == old.l && rect.t == old.t && rect.r == old.r && rect.b == old.b) return;

    const uint32_t new_w = rect.r - rect.l;
    const uint32_t new_h = rect.b - rect.t;
    const int32_t dx = (int32_t)rect.l - (int32_t)old.l;
    const int32_t dy = (int32_t)rect.t - (int32_t)old.t;
    const bool moved = dx != 0 || dy != 0;

    /* Union of old and new rectangles — cleared in every layer so no stale
     * pixels survive the resize/move. BG is fully redrawn via the canvas. */
    const ltrb32u uni = {
        .l = old.l < rect.l ? old.l : rect.l,
        .t = old.t < rect.t ? old.t : rect.t,
        .r = old.r > rect.r ? old.r : rect.r,
        .b = old.b > rect.b ? old.b : rect.b,
    };
    field_draw_ltrb_f(field->layer[NG], &uni, 0x0);
    field_draw_ltrb_f(field->layer[TL], &uni, 0x0);
    field_draw_ltrb_f(field->layer[FG], &uni, 0x0);
    field_draw_ltrb_f(field->layer[SC], &uni, 0x0);
    field_draw_ltrb_f(field->layer[SN], &uni, 0x0);
    if(field->staging)
        field_draw_ltrb_f(field->layer[ST], &uni, 0x0);

    /* Resize the node's local stencil buffer (entity indices are node-local and
     * unaffected by the resize) and the frame entity's own buffer. */
    field_frame_resize(&node->buffer, new_w, new_h, field->policy_scale_num, field->policy_scale_den);
    auto frame_ext = (EntityNode*)frame_entity->extension;
    if(frame_ext && frame_ext->frame)
        field_frame_resize(frame_ext->frame, new_w, new_h, field->policy_scale_num, field->policy_scale_den);

    node->width  = new_w;
    node->height = new_h;

    /* Stencils: node id over the new rectangle, entity ids re-copied from the
     * resized local buffer (covers both the moved and grown/shrunk cases). */
    field_draw_ltrb_f(field->layer[SN], &rect, node->index);
    field_frame_copy_at(field->layer[SC], &node->buffer, rect.l, rect.t);

    /* The frame entity takes the new rectangle; children follow the delta. */
    frame_entity->bounds  = rect;
    frame_entity->width   = new_w;
    frame_entity->height  = new_h;
    frame_entity->repaint = true;

    for(uint32_t i = 0; i < node->entities; ++i) {
        auto child = &node->at[i];
        if(child == frame_entity) continue;

        if(moved) {
            child->bounds.l = (uint32_t)((int64_t)child->bounds.l + dx);
            child->bounds.t = (uint32_t)((int64_t)child->bounds.t + dy);
            child->bounds.r = (uint32_t)((int64_t)child->bounds.r + dx);
            child->bounds.b = (uint32_t)((int64_t)child->bounds.b + dy);

            /* Sockets moved with the node — re-drag their cords. */
            if(child->type == ST_SOCKET) {
                auto child_ext = (Socket*)child->extension;
                if(child_ext->connected) {
                    auto target = child_ext->connection;
                    auto target_ext = (Socket*)target->extension;
                    if(child_ext->has_data)
                        field_drag_cord(child, target->bounds.l + target->width / 2,
                                     target->bounds.t + target->height / 2);
                    else if(target_ext->has_data)
                        field_drag_cord(target, child->bounds.l + child->width / 2,
                                     child->bounds.t + child->height / 2);
                }
            }
        }
        child->repaint = true;
    }

    /* SN changed — the canvas grid is drawn around node areas and must be
     * redrawn (same as fieldPlaceNode / field_release_node). */
    field->node[0].at[0].repaint = true;
    field->repaint = true;
}

/**
 * @brief Resize the field to new dimensions and re-anchor its nodes.
 * @details Resizes every render layer and the root canvas buffer (content is
 *          preserved, grown area cleared), then re-anchors every visible node
 *          with @ref Node::anchors != NONE to the new window borders. The
 *          hit-test stencils (SC/SN) are then rebuilt from the nodes' local
 *          stencil buffers, because field_frame_resize crops on shrink — a node
 *          that was off-screen loses its stencil IDs and field_draw_scene never
 *          re-stamps them. Cord splines and oscillograph trace points are
 *          stored in window-normalised UVs, so they are re-dragged / rescaled
 *          into the new window space to keep their screen positions. All
 *          entities are marked for repaint and every layer is fully dirty, so
 *          the backend re-uploads it. Resize is a rare event — the reallocs
 *          here are not on the per-frame path.
 * @param field  Field to resize.
 * @param w      New width in pixels (0 is ignored).
 * @param h      New height in pixels (0 is ignored).
 */
void field_resize_field(Field* restrict field, uint32_t w, uint32_t h) {
    if(w == 0 || h == 0) return;

    field->width     = w;
    field->height    = h;
    field->bounds.r  = field->bounds.l + w;
    field->bounds.b  = field->bounds.t + h;

    for(uint32_t i = 0; i < CC; ++i)
        field_frame_resize(field->layer[i], w, h, field->policy_scale_num, field->policy_scale_den);
    field_frame_resize(&field->node[0].buffer, w, h, field->policy_scale_num, field->policy_scale_den);

    /* Node 0 is the root canvas — never anchored. */
    for(uint32_t n = 1; n < field->nodes; ++n) {
        if(!field->node[n].visible) continue;
        if(field->node[n].anchors == NONE) continue;
        field_anchor_node(field, &field->node[n]);
    }

    /* Rebuild the hit-test stencils (SC/SN are a pure function of the
     * visible nodes — see field_rebuild_stencils). */
    field_rebuild_stencils(field);

    /* Re-drag established cords. Splines are stored in window-normalised UVs
     * (field_screen_to_uv at drag time), so after a resize they map to different
     * screen positions and detach from their sockets. Recompute from the
     * current socket centres with the new window size — the same re-drag
     * field_anchor_node/field_release_node do when a node moves. A connection owns
     * exactly one cord (the has_data end); re-drag from that end. */
    for(uint32_t n = 0; n < field->nodes; ++n) {
        if(!field->node[n].visible) continue;
        for(uint32_t i = 0; i < field->node[n].entities; ++i) {
            auto entity = &field->node[n].at[i];
            if(entity->type != ST_SOCKET) continue;
            auto ext = (Socket*)entity->extension;
            if(!ext->connected) continue;
            auto target = ext->connection;
            auto target_ext = (Socket*)target->extension;
            if(ext->has_data)
                field_drag_cord(entity, target->bounds.l + target->width / 2,
                             target->bounds.t + target->height / 2);
            else if(target_ext->has_data)
                field_drag_cord(target, entity->bounds.l + entity->width / 2,
                             entity->bounds.t + entity->height / 2);
        }
    }

    /* Everything redraws: canvas grid, node frames, and all entities. */
    for(uint32_t n = 0; n < field->nodes; ++n) {
        if(!field->node[n].visible) continue;
        for(uint32_t i = 0; i < field->node[n].entities; ++i)
            field->node[n].at[i].repaint = true;
    }
    field->repaint = true;
}

/** @brief Initialise a textbox entity (no-op — buffer is embedded in the struct).
 *  @param entity  Textbox entity (unused).
 */
static void field_init_textbox([[maybe_unused]] Entity* restrict entity) {
    // Text buffer is embedded in the Textbox extension, nothing to allocate
    (void)entity;
}

/** @brief Handle textbox press (marks for repaint).
 *  @param entity  Textbox entity.
 *  @param x       Mouse X (unused).
 *  @param y       Mouse Y (unused).
 */
static void field_set_textbox(Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {
    entity->repaint = true;
}

/** @brief Draw a textbox: renders the text label on the text layer.
 *  @param entity  Textbox entity to draw.
 */
static void field_draw_textbox(Entity* restrict entity) {
    auto field = entity->parent->parent;
    field_draw_ltrb_f(field->layer[TL], &entity->bounds, 0);
    auto ext = (Textbox*)entity->extension;
    char *text = ext->text;
    auto offset_y = (entity->height - 8) / 2;

    fieldDrawTextLabel(
        field->layer[TL],
        gtFont,
        8,
        text,
        entity->bounds.l,
        entity->bounds.t + offset_y,
        0,
        0,
        TEXT
    );

    entity->repaint = false;
}

/** @brief Draw the canvas background grid (minor and major lines).
 *  @param entity  Canvas entity (node 0, entity 0).
 */
static void field_draw_canvas(Entity* restrict entity)
{
    auto field = entity->parent->parent;
    field_frame_fill(field->layer[BG], BACKGROUND);
    uint32_t major = 4;
    if(true) {
            
        for(uint32_t x = field->step, l = 1; x < field->layer[BG]->width; x += field->step) {
            for(uint32_t y = 0; y < field->layer[BG]->height; ++y) {
                if(!field_frame_get(field->layer[SN], x, y))
                    field_frame_set(field->layer[BG], x, y, l ? MINOR : MAJOR);
            }
            if(++l >= major) l = 0;
        }
   
        for(uint32_t y = field->step, l = 1; y < field->layer[BG]->height; y += field->step) {
            for(uint32_t x = 0; x < field->layer[BG]->width; ++x) {
                if(!field_frame_get(field->layer[SN], x, y))
                    field_frame_set(field->layer[BG], x, y, l ? MINOR : MAJOR);
            }
            if(++l >= major) l = 0;
        }
    }
    /* The grid depends only on the SN stencil, not on hover — it must be
     * redrawn only when SN changes (node placed / drag started / released).
     * Sites that modify SN set this flag; see fieldPlaceNode, field_hit_test_down
     * and field_release_node. */
    entity->repaint = false;
}

/** Dispatch Tables ***********************************************************************************************************/

/** @brief Number of registered sector types (core [0, ST_LIMIT) + plugin types). */
uint32_t field_sector_count = ST_LIMIT;

/**
 * @brief Dispatch table: per-type extension creators.
 * @details Indexed by sector type id. Called by fieldCreateEntity() to allocate
 *          and fill the type-specific extension. Types without a registered
 *          creator default to field_create_none.
 */
void* (*create_entity[FIELD_SECTOR_MAX])(Entity* restrict, const SectorDescriptor*) = {
    [ST_SLIDER]                 = field_create_slider,
    [ST_ENCODER]                = field_create_encoder,
    [ST_ROTARY]                 = field_create_rotary,
    [ST_SPRITE_INF_SLIDER]      = field_create_rotary,
    [ST_SOCKET]                 = field_create_socket,
    [ST_CHECKBOX]               = field_create_checkbox,
    [ST_MOMENTARY]              = field_create_momentary,
    [ST_SPRITE_CHECKBOX]        = field_create_checkbox,
    [ST_SPRITE_BUTTON]          = field_create_sprite_button,
    [ST_CANVAS]                 = field_create_none,
    [ST_TEXTBOX]                = field_create_textbox,
    [ST_NODE]                   = field_create_node_ext,
};

/**
 * @brief Dispatch table: per-type extension destructors.
 * @details Indexed by @ref SectorType. Called by fieldDestroyField() before the
 *          extension itself is freed.
 */
void (*free_entity[FIELD_SECTOR_MAX])(Entity* restrict) = {
    [ST_SLIDER]                 = field_free_none,
    [ST_ENCODER]                = field_free_none,
    [ST_ROTARY]                 = field_free_none,
    [ST_SPRITE_INF_SLIDER]      = field_free_none,
    [ST_SOCKET]                 = field_free_socket,
    [ST_CHECKBOX]               = field_free_none,
    [ST_MOMENTARY]              = field_free_none,
    [ST_SPRITE_CHECKBOX]        = field_free_none,
    [ST_SPRITE_BUTTON]          = field_free_none,
    [ST_CANVAS]                 = field_free_none,
    [ST_TEXTBOX]                = field_free_none,
    [ST_NODE]                   = field_free_node_ext,
};

/** @brief No-op init handler for entity types that need no initialisation. */
static inline void field_init_none([[maybe_unused]] Entity* restrict entity) {}

/**
 * @brief Dispatch table: per-type entity initialisation handlers.
 * @details Indexed by @ref SectorType. Called once when the entity is created.
 */
void (*init_entity[FIELD_SECTOR_MAX])(Entity* restrict)  = {
    [ST_SLIDER]                 = field_init_none,
    [ST_ENCODER]                = field_init_none,
    [ST_ROTARY]                 = field_init_none,  
    [ST_SPRITE_INF_SLIDER]      = field_init_none,  
    [ST_SOCKET]                 = field_init_socket,
    [ST_CHECKBOX]               = field_init_none,  
    [ST_MOMENTARY]              = field_init_none,  
    [ST_SPRITE_CHECKBOX]        = field_init_none,  
    [ST_SPRITE_BUTTON]          = field_init_none,  
    [ST_CANVAS]                 = field_init_none,  
    [ST_TEXTBOX]                = field_init_textbox,  
    [ST_NODE]                   = field_init_node,  
};

/** @brief No-op set handler for entity types without press behaviour. */
static inline void field_set_none([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {}

/**
 * @brief Dispatch table: per-type press (mouse-down) handlers.
 * @details Indexed by @ref SectorType.
 */
void (*set_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int) = {
    [ST_SLIDER]                 = field_set_slider,   
    [ST_ENCODER]                = field_set_encoder,   
    [ST_ROTARY]                 = field_set_rotary,     
    [ST_SPRITE_INF_SLIDER]      = field_set_sprite_inf_slider, 
    [ST_SOCKET]                 = field_set_socket,            
    [ST_CHECKBOX]               = field_set_checkbox,          
    [ST_MOMENTARY]              = field_set_button,            
    [ST_SPRITE_CHECKBOX]        = field_set_checkbox,          
    [ST_SPRITE_BUTTON]          = field_set_button,            
    [ST_CANVAS]                 = field_set_none,              
    [ST_TEXTBOX]                = field_set_textbox,
    [ST_NODE]                   = field_set_node,       
};

/**
 * @brief Dispatch table: per-type draw handlers.
 * @details Indexed by @ref SectorType. Called during field_draw_scene() for dirty entities.
 */

/** @brief No-op draw handler for entity types without visual output (plugin slots). */
static inline void field_draw_none([[maybe_unused]] Entity* restrict entity) {
    entity->repaint = false;
}

void (*draw_entity[FIELD_SECTOR_MAX])(Entity* restrict) = {
    [ST_SLIDER]                 = field_draw_slider,        
    [ST_ENCODER]                = field_draw_encoder,        
    [ST_ROTARY]                 = field_draw_rotary, 
    [ST_SPRITE_INF_SLIDER]      = field_draw_rotary, 
    [ST_SOCKET]                 = field_draw_socket,        
    [ST_CHECKBOX]               = field_draw_checkbox,      
    [ST_MOMENTARY]              = field_draw_button,        
    [ST_SPRITE_CHECKBOX]        = field_draw_sprite_button, 
    [ST_SPRITE_BUTTON]          = field_draw_sprite_button, 
    [ST_CANVAS]                 = field_draw_canvas,        
    [ST_TEXTBOX]                = field_draw_textbox,
    [ST_NODE]                   = field_draw_node,
};

/** @brief No-op drag handler for entity types that don't support dragging. */
static inline void field_drag_none([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {}

/**
 * @brief Dispatch table: per-type drag handlers.
 * @details Indexed by @ref SectorType. Called during field_hit_test_drag().
 */
void (*drag_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int) = {
    [ST_SLIDER]                 = field_set_slider,           
    [ST_ENCODER]                = field_set_encoder,           
    [ST_ROTARY]                 = field_set_rotary,    
    [ST_SPRITE_INF_SLIDER]      = field_set_sprite_inf_slider,
    [ST_SOCKET]                 = field_drag_socket,          
    [ST_CHECKBOX]               = field_drag_none,             
    [ST_MOMENTARY]              = field_drag_none,             
    [ST_SPRITE_CHECKBOX]        = field_drag_none,             
    [ST_SPRITE_BUTTON]          = field_drag_none,             
    [ST_CANVAS]                 = field_drag_none,             
    [ST_TEXTBOX]                = field_drag_none,  
    [ST_NODE]                   = field_drag_node,          
};

/** @brief No-op scroll handler for entity types that don't support scroll. */
static inline void field_scroll_none([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {}

/**
 * @brief Dispatch table: per-type scroll (mouse wheel) handlers.
 * @details Indexed by @ref SectorType.
 */
void (*scroll_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int) = {
    [ST_SLIDER]                 = field_scroll_slider,     
    [ST_ENCODER]                = field_scroll_encoder,     
    [ST_ROTARY]                 = field_scroll_slider,     
    [ST_SPRITE_INF_SLIDER]      = field_scroll_slider,     
    [ST_SOCKET]                 = field_scroll_none,          
    [ST_CHECKBOX]               = field_scroll_none,          
    [ST_MOMENTARY]              = field_scroll_none,          
    [ST_SPRITE_CHECKBOX]        = field_scroll_none,          
    [ST_SPRITE_BUTTON]          = field_scroll_none,          
    [ST_CANVAS]                 = field_scroll_none,          
    [ST_TEXTBOX]                = field_scroll_none,  
    [ST_NODE]                   = field_scroll_none,
};

/** @brief No-op hover-enter handler for entity types without hover behaviour. */
static inline void field_enter_none([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {}

/**
 * @brief Dispatch table: per-type hover-enter handlers.
 * @details Indexed by @ref SectorType. Called when the cursor enters an entity.
 */
void (*enter_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int) = {
    [ST_SLIDER]                 = field_enter_none,         
    [ST_ENCODER]                = field_enter_none,         
    [ST_ROTARY]                 = field_enter_none,         
    [ST_SPRITE_INF_SLIDER]      = field_enter_none,         
    [ST_SOCKET]                 = field_enter_none,         
    [ST_CHECKBOX]               = field_enter_none,         
    [ST_MOMENTARY]              = field_enter_none,   
    [ST_SPRITE_CHECKBOX]        = field_enter_none,         
    [ST_SPRITE_BUTTON]          = field_enter_none,   
    [ST_CANVAS]                 = field_enter_none,         
    [ST_TEXTBOX]                = field_enter_none,  
    [ST_NODE]                   = field_enter_none,
};

/** @brief No-op hover-leave handler for entity types without hover behaviour. */
static inline void field_leave_none([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {}

/**
 * @brief Dispatch table: per-type hover-leave handlers.
 * @details Indexed by @ref SectorType. Called when the cursor leaves an entity.
 */
void (*leave_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int) = {
    [ST_SLIDER]                 = field_leave_none,         
    [ST_ENCODER]                = field_leave_none,         
    [ST_ROTARY]                 = field_leave_none,         
    [ST_SPRITE_INF_SLIDER]      = field_leave_none,         
    [ST_SOCKET]                 = field_leave_none,         
    [ST_CHECKBOX]               = field_leave_none,         
    [ST_MOMENTARY]              = field_leave_none,   
    [ST_SPRITE_CHECKBOX]        = field_leave_none,         
    [ST_SPRITE_BUTTON]          = field_leave_none,   
    [ST_CANVAS]                 = field_leave_none,         
    [ST_TEXTBOX]                = field_leave_none,  
    [ST_NODE]                   = field_leave_none,
};

/** @brief No-op release handler for entity types without release behaviour. */
static inline void field_release_none([[maybe_unused]] Entity* restrict entity, [[maybe_unused]] int x, [[maybe_unused]] int y) {}

/**
 * @brief Dispatch table: per-type release (mouse-up) handlers.
 * @details Indexed by @ref SectorType. Called during field_hit_test_up().
 */
void (*release_entity[FIELD_SECTOR_MAX])(Entity* restrict, int, int) = {
    [ST_SLIDER]                 = field_release_none,
    [ST_ENCODER]                = field_release_none,
    [ST_ROTARY]                 = field_release_none,
    [ST_SPRITE_INF_SLIDER]      = field_release_none,
    [ST_SOCKET]                 = field_release_socket,
    [ST_CHECKBOX]               = field_release_none,
    [ST_MOMENTARY]              = field_release_button,
    [ST_SPRITE_CHECKBOX]        = field_release_none,
    [ST_SPRITE_BUTTON]          = field_release_button,
    [ST_CANVAS]                 = field_release_none,
    [ST_TEXTBOX]                = field_release_none,  
    [ST_NODE]                   = field_release_node,
}; 
