/**
 * @file geometry.h
 * @brief Software 2-D drawing primitives — pixel buffers, sprites, shapes, text, and colour utilities.
 *
 * @details This header provides the low-level rendering toolkit used by the
 * field framework:
 * - Geometric types: @ref point, @ref point32u, @ref point32s, @ref ltrb32u,
 *   @ref ltwh32u.
 * - Pixel containers: @ref Frame (CPU-side RGBA buffer) and @ref Sprite
 *   (multi-frame animation).
 * - Colour palette (@ref Palette) and colour-space helpers
 *   (HSVA→RGBA, index→colour).
 * - Frame operations: pixel get/set, clear, fill, copy, dirty-rect tracking.
 * - Draw primitives: rectangles, lines, antialiased SDF circles, glyphs, text.
 * - Sprite operations: allocate, free, load stripe.
 * - Embedded 8×8 bitmap font (@ref gtFont, defined in fonts.h).
 *
 * The design is header-only: all functions are defined inline in this file.
 * Rendering targets are @ref Frame buffers (32-bit RGBA pixel arrays).
 *
 * @note The frame loop and graph evaluation are expected to be allocation-free;
 *       this file allocates only during frame/sprite creation and teardown.
 */

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include "fonts.h"

/** @name Colour palette
 * @brief 32-bit RGBA colour constants (0xRRGGBBAA) used throughout the renderer.
 * @{ */
typedef enum
{
    BACKGROUND          = 0x263238FF,   ///< Default canvas background.
    MINOR               = 0x232935FF,   ///< Minor grid lines.
    MAJOR               = 0x162228FF,   ///< Major grid lines.
    FOREGROUND          = 0xB0BEC5FF,   ///< Default foreground / widget body.
    TEXT                = 0x607D8BFF,   ///< Text label colour.
    SELECTIONBACKGROUND = 0x546E7AFF,   ///< Selected-item background.
    SELECTIONFOREGROUND = 0xFFFFFFFF,   ///< Selected-item foreground.
    BUTTONS             = 0x2E3C43FF,   ///< Button / widget background.
    SECONDBACKGROUND    = 0x32424AFF,   ///< Secondary background (nodes).
    DISABLED            = 0x415967FF,   ///< Disabled widget colour.
    CONTRAST            = 0x1E272CFF,   ///< Contrast / shadow colour.
    ACTIVE              = 0x314549FF,   ///< Active / pressed state.
    BORDER              = 0x2A373EFF,   ///< Widget border colour.
    HIGHLIGHT           = 0x425B67FF,   ///< Slider fill / highlight colour.
    NOTIFICATIONS       = 0x1E272CFF,   ///< Notification background.
    ACCENT              = 0x009688FF,   ///< Accent colour (teal).
    EXCLUDED            = 0x2E3C43FF,   ///< Excluded / muted element.
    GREEN               = 0xC3E88DFF,   ///< Syntax: green.
    YELLOW              = 0xFFCB6BFF,   ///< Syntax: yellow.
    BLUE                = 0x82AAFFFF,   ///< Syntax: blue.
    RED                 = 0xF07178FF,   ///< Syntax: red.
    PURPLE              = 0xC792EAFF,   ///< Syntax: purple.
    ORANGE              = 0xF78C6CFF,   ///< Syntax: orange.
    CYAN                = 0x89DDFFFF,   ///< Syntax: cyan.
    GRAY                = 0x546E7AFF,   ///< Syntax: gray.
    ERROR               = 0xFF5370FF,   ///< Error / overlap indicator.
    COMMENTS            = 0x546E7AFF,   ///< Syntax: comments.
    VARIABLES           = 0xEEFFFFFF,   ///< Syntax: variables.
    LINKS               = 0x80CBC4FF,   ///< Syntax: links.
    FUNCTIONS           = 0x82AAFFFF,   ///< Syntax: functions.
    KEYWORDS            = 0xC792EAFF,   ///< Syntax: keywords.
    TAGS                = 0xF07178FF,   ///< Syntax: tags.
    STRINGS             = 0xC3E88DFF,   ///< Syntax: strings.
    OPERATORS           = 0x89DDFFFF,   ///< Syntax: operators.
    ATTRIBUTES          = 0xFFCB6BFF,   ///< Syntax: attributes.
    NUMBERS             = 0xF78C6CFF,   ///< Syntax: numbers.
    PARAMETERS          = 0xF78C6CFF,   ///< Syntax: parameters.
    SOCKET_IN           = 0x009688FF,   ///< Input socket colour.
    SOCKET_OUT          = 0xF07178FF,   ///< Output socket colour.

} Palette;
/** @} */

/**
 * @brief Layout constraint constants (pixel offsets).
 */
typedef enum {
    GRIP    = 3,    ///< Slider grip half-height in pixels.
    GAP     = 2,    ///< Inner padding between widget border and content.
    SOCKET_BORDER = 2,  ///< Socket border thickness.

} Constrain;

/** @name Primitive types
 * @{ */

/** @brief 2-D point with float coordinates (normalised UV or screen space). */
typedef struct
{
    float x;    ///< X coordinate.
    float y;    ///< Y coordinate.

} point;

/** @brief 2-D point with unsigned 32-bit integer coordinates (screen space). */
typedef struct
{
    uint32_t x; ///< X coordinate.
    uint32_t y; ///< Y coordinate.

} point32u;

/** @brief 2-D point with signed 32-bit integer coordinates. */
typedef struct
{
    int32_t x;  ///< X coordinate.
    int32_t y;  ///< Y coordinate.

} point32s;

/**
 * @brief Axis-aligned bounding box in screen coordinates (left, top, right, bottom).
 * @note @c r and @c b are inclusive pixel indices.
 */
typedef struct
{
    uint32_t l; ///< Left edge.
    uint32_t t; ///< Top edge.
    uint32_t r; ///< Right edge (inclusive).
    uint32_t b; ///< Bottom edge (inclusive).

} ltrb32u;

/**
 * @brief Rectangle defined by left, top, width, height.
 */
typedef struct
{
    uint32_t l; ///< Left edge.
    uint32_t t; ///< Top edge.
    uint32_t w; ///< Width in pixels.
    uint32_t h; ///< Height in pixels.

} ltwh32u;

/**
 * @brief A 2-D pixel buffer of 32-bit RGBA values.
 * @details Pixels are stored row-major: @c data[x + y * width].
 *          Use field_frame_init() / field_frame_flush() for allocation.
 */
typedef struct
{
    uint32_t* data;     ///< Pixel array (capacity entries; only width × height are used).
    uint32_t width;     ///< Buffer width in pixels.
    uint32_t height;    ///< Buffer height in pixels.
    size_t   capacity;  ///< Allocated pixels (>= width × height); grows on resize, never shrinks.
    ltrb32u  dirty;     ///< Union of modified regions since the last reset (inclusive bounds).
    bool     is_dirty;  ///< Whether @c dirty holds a valid region (false = nothing modified).

} Frame;

/**
 * @brief A sprite — an array of @ref Frame objects played back as animation frames.
 */
typedef struct
{
    Frame*   data;      ///< Array of @c nframes frames.
    uint32_t width;     ///< Frame width in pixels.
    uint32_t height;    ///< Frame height in pixels.
    uint32_t nframes;   ///< Number of frames in the sprite.

} Sprite;
/** @} */

/** @name Function prototypes
 * @{ */

/** @brief Extract a single byte from a 32-bit value.
 *  @param value  The 32-bit source value.
 *  @param byte   Byte index (0 = LSB, 3 = MSB).
 *  @return The extracted 8-bit value.
 */
[[nodiscard]] uint8_t     field_extract_byte(uint32_t, uint_fast8_t) [[reproducible]];

/** @brief Convert normalised UV coordinates to screen pixel coordinates.
 *  @param x  Normalised X (0.0–1.0).
 *  @param y  Normalised Y (0.0–1.0, top-down).
 *  @param w  Target width in pixels.
 *  @param h  Target height in pixels.
 *  @return Screen-space pixel coordinates.
 */
[[nodiscard]] point32u    field_uv_to_screen(float, float, uint32_t, uint32_t) [[reproducible]];

/** @brief Convert screen pixel coordinates to normalised UV coordinates.
 *  @param x  Screen X pixel.
 *  @param y  Screen Y pixel (top-down).
 *  @param w  Source width in pixels.
 *  @param h  Source height in pixels.
 *  @return Normalised UV coordinates (Y flipped: 0 at bottom).
 */
[[nodiscard]] point       field_screen_to_uv(uint32_t, uint32_t, uint32_t, uint32_t) [[reproducible]];

/** @brief Convert HSVA (0–255 each) to a packed 32-bit RGBA value.
 *  @param h  Hue (0–255).
 *  @param s  Saturation (0–255).
 *  @param v  Value / brightness (0–255).
 *  @param a  Alpha (0–255).
 *  @return Packed 0xRRGGBBAA colour.
 */
[[nodiscard]] static uint32_t field_hsva_to_rgba(uint8_t, uint8_t, uint8_t, uint8_t) [[reproducible]];

/** @brief Generate a deterministic colour from an index (golden-ratio hue spread).
 *  @param index  Unique index (e.g. entity index).
 *  @param alpha  Alpha value (0–255).
 *  @return Packed 0xRRGGBBAA colour.
 */
[[nodiscard]] uint32_t    field_index_to_hsv(uint32_t, uint8_t);

/** @brief Set a single pixel in a frame (bounds-checked).
 *  @param frame  Target frame.
 *  @param x      Pixel X.
 *  @param y      Pixel Y.
 *  @param value  32-bit RGBA value.
 */
static void     field_frame_set(Frame* restrict, uint32_t, uint32_t, uint32_t);

/** @brief Get a single pixel from a frame (bounds-checked, returns pixel 0 on OOB).
 *  @param frame  Source frame.
 *  @param x      Pixel X.
 *  @param y      Pixel Y.
 *  @return 32-bit RGBA value.
 */
[[nodiscard]] static uint32_t field_frame_get(const Frame* restrict, uint32_t, uint32_t);

/** @brief Clear the entire frame to zero (transparent black).
 *  @param frame  Target frame.
 */
static void     field_frame_clr(Frame* restrict);

/** @brief Fill the entire frame with a single colour.
 *  @param frame  Target frame.
 *  @param value  32-bit RGBA fill value.
 */
static void     field_frame_fill(Frame* restrict, uint32_t);

/** @brief Allocate a frame buffer of the given dimensions (exact capacity).
 *  @param frame  Frame to initialise.
 *  @param x      Width in pixels.
 *  @param y      Height in pixels.
 */
static void     field_frame_init(Frame* restrict, uint32_t, uint32_t);

/** @brief Allocate a frame buffer of the given dimensions with explicit capacity.
 *  @details Window/node resize heaps pass 2x the window size here: resizes
 *           within the headroom never reallocate (see field_frame_resize).
 *  @param frame     Frame to initialise.
 *  @param x         Width in pixels.
 *  @param y         Height in pixels.
 *  @param capacity  Allocated pixel count (must be >= x × y).
 */
static void     field_frame_init_cap(Frame* restrict, uint32_t, uint32_t, size_t);

/** @brief Resize a frame buffer, preserving the overlapping region.
 *  @details Heap policy: the pixel array is allocated at the owning field's
 *           heap_init_mult × the used size at creation; when a resize
 *           outgrows the heap it grows by +grow_num/grow_den of its capacity
 *           per step until it fits; shrinking NEVER reallocates — the slack
 *           stays allocated and is reused when the window grows back. The
 *           used region is re-packed in place (the row stride changes with
 *           the width): rows are moved with memmove (overlap-safe within a
 *           row) top-down when narrowing and bottom-up when widening, so no
 *           row is overwritten before it is read. The grown area is
 *           zero-filled. The whole frame is marked dirty so the backend
 *           re-uploads it.
 *  @param frame     Frame to resize.
 *  @param w         New width in pixels.
 *  @param h         New height in pixels.
 *  @param grow_num  Grow-step numerator (must be >= 1).
 *  @param grow_den  Grow-step denominator (must be >= 1).
 */
static void     field_frame_resize(Frame* restrict, uint32_t, uint32_t, uint32_t, uint32_t);

/** @brief Free a frame's pixel buffer.
 *  @param frame  Frame to release.
 */
static void     field_frame_flush(Frame* restrict);

/** @brief Copy all pixels from source to target (dimensions must match).
 *  @param target  Destination frame.
 *  @param source  Source frame (read-only).
 */
static void     field_frame_copy(Frame* restrict target, const Frame* restrict source);

/** @brief Copy source to target, recoloring each non-zero pixel via field_index_to_hsv.
 *  @param target  Destination frame.
 *  @param source  Source frame (read-only, used as stencil index).
 *  @param alpha   Alpha value for the recolored output.
 */
static void     field_frame_copy_with_alpha(Frame* restrict target, const Frame* restrict source, uint8_t);

/** @brief Copy source to target at a pixel offset, skipping zero (transparent) pixels.
 *  @param target  Destination frame.
 *  @param source  Source frame (read-only).
 *  @param xo      X offset in target.
 *  @param yo      Y offset in target.
 */
static void     field_frame_copy_at(Frame* restrict target, const Frame* restrict source, uint32_t, uint32_t);

/** @brief Union a modified region into a frame's dirty rectangle (clamped to bounds).
 *  @param frame  Target frame.
 *  @param l      Left edge (inclusive; negative values are clamped to 0).
 *  @param t      Top edge (inclusive; negative values are clamped to 0).
 *  @param r      Right edge (inclusive).
 *  @param b      Bottom edge (inclusive).
 */
static void     field_frame_mark(Frame* restrict, int32_t, int32_t, int32_t, int32_t);

/** @brief Reset a frame's dirty rectangle (call after the region was uploaded).
 *  @param frame  Target frame.
 */
static void     field_frame_dirty_reset(Frame* restrict);

/** @brief Allocate a sprite with @c nframes frames of size @c w × @c h.
 *  @param sprite   Sprite to initialise.
 *  @param w        Frame width in pixels.
 *  @param h        Frame height in pixels.
 *  @param nframes  Number of frames.
 */
static void field_sprite_init(Sprite* restrict, uint32_t, uint32_t, uint32_t);

/** @brief Free all frames and the sprite's frame array.
 *  @param sprite  Sprite to release.
 */
static void field_sprite_flush(Sprite* restrict);

/** @brief Load a horizontal stripe image into sprite frames.
 *  @details The source frame must be @c w × (h * nframes) pixels;
 *           each frame is extracted from a vertical slice.
 *  @param sprite  Target sprite.
 *  @param frame   Source stripe image (read-only).
 */
static void field_sprite_load_stripe(Sprite* restrict, const Frame* restrict);

/** @brief Draw a single glyph from a bitmap font.
 *  @param frame  Target frame.
 *  @param font   Font bitmap (size bytes per glyph, row-major).
 *  @param size   Glyph width/height in pixels (≤ 8, one byte per row).
 *  @param id     Glyph index.
 *  @param l      Left pixel position.
 *  @param t      Top pixel position.
 *  @param colour 32-bit RGBA colour.
 */
static void field_draw_glyph_core(Frame* restrict, const uint8_t* restrict, uint32_t, uint32_t, uint32_t, uint32_t, const uint32_t);
static void field_draw_glyph(Frame* restrict, const uint8_t* restrict, uint32_t, uint32_t, uint32_t, uint32_t, const uint32_t);

/** @brief Draw a text string using the embedded bitmap font.
 *  @param frame  Target frame.
 *  @param font   Font bitmap.
 *  @param size   Glyph width/height in pixels (character advance).
 *  @param text   Null-terminated string; each byte indexes the font directly
 *                (glyph id = (uint8_t)byte, so the full CP437 range 0–255 works).
 *  @param l      Left pixel position.
 *  @param t      Top pixel position.
 *  @param _w     Unused (reserved).
 *  @param _h     Unused (reserved).
 *  @param colour 32-bit RGBA colour.
 */
static void fieldDrawTextLabel(Frame* restrict, const uint8_t* restrict, uint32_t, const char* restrict, uint32_t, uint32_t, uint32_t, uint32_t, const uint32_t);

/** @brief Draw a rectangle outline (1-pixel border).
 *  @param frame  Target frame.
 *  @param l      Left edge.
 *  @param t      Top edge.
 *  @param r      Right edge.
 *  @param b      Bottom edge.
 *  @param colour 32-bit RGBA colour.
 */
static void field_draw_rect_o(Frame* restrict, uint32_t, uint32_t, uint32_t, uint32_t, const uint32_t);

/** @brief Draw a filled rectangle.
 *  @param frame  Target frame.
 *  @param l      Left edge.
 *  @param t      Top edge.
 *  @param r      Right edge.
 *  @param b      Bottom edge.
 *  @param colour 32-bit RGBA colour.
 */
static void field_draw_rect_f(Frame* restrict, uint32_t, uint32_t, uint32_t, uint32_t, const uint32_t);

/** @brief Draw a vertical line.
 *  @param frame  Target frame.
 *  @param x      X column.
 *  @param yo     Start Y (inclusive).
 *  @param ye     End Y (inclusive).
 *  @param value  32-bit RGBA colour.
 */
static void field_draw_line_v(Frame* restrict, uint32_t, uint32_t, uint32_t, const uint32_t);

/** @brief Draw a horizontal line.
 *  @param frame  Target frame.
 *  @param y      Y row.
 *  @param xo     Start X (inclusive).
 *  @param xe     End X (inclusive).
 *  @param value  32-bit RGBA colour.
 */
static void field_draw_line_h(Frame* restrict, uint32_t, uint32_t, uint32_t, const uint32_t);

/** @brief Alpha-blend a source colour over a destination pixel by coverage.
 *  @param dst       Destination pixel value (0xRRGGBBAA).
 *  @param src       Source colour (0xRRGGBBAA).
 *  @param coverage  Blend factor (0.0 = fully dst, 1.0 = fully src).
 *  @return Blended pixel value (0xRRGGBBAA).
 *  @note Assumes source is opaque (alpha = 0xFF); result alpha is 0xFF.
 *        All palette colours are opaque, so this covers every UI use case.
 */
[[nodiscard]] static inline uint32_t field_blend_coverage(uint32_t dst, uint32_t src, float coverage) [[reproducible]];

/** @brief Draw a filled antialiased circle (analytic SDF coverage).
 *  @param frame  Target frame.
 *  @param xc     Centre X (sub-pixel precision).
 *  @param yc     Centre Y (sub-pixel precision).
 *  @param r      Radius in pixels.
 *  @param value  32-bit RGBA colour.
 *  @note Uses a signed-distance field: interior pixels are written directly
 *        (squared-distance early-out, no sqrt); only the ~2πr boundary pixels
 *        compute sqrtf + alpha blend for perfect box-filtered antialiasing.
 */
static void field_draw_sdf_circle_fill(Frame* restrict, float, float, float, uint32_t);

/** @brief Draw an antialiased circle outline (analytic SDF ring).
 *  @param frame     Target frame.
 *  @param xc        Centre X (sub-pixel precision).
 *  @param yc        Centre Y (sub-pixel precision).
 *  @param r         Radius to the ring centreline in pixels.
 *  @param thickness Stroke thickness in pixels (1.0 = hairline).
 *  @param value     32-bit RGBA colour.
 *  @note Same SDF approach as field_draw_sdf_circle_fill; coverage falls off linearly
 *        across the ring band. Pixels in the hole (dist < r - thickness/2)
 *        and outside the outer edge are skipped via squared-distance tests.
 */
static void field_draw_sdf_circle_stroke(Frame* restrict, float, float, float, float, uint32_t);

/** @brief Draw an antialiased line segment (analytic SDF capsule coverage).
 *  @param frame      Target frame.
 *  @param x0,y0      Segment start (sub-pixel precision).
 *  @param x1,y1      Segment end.
 *  @param half_width Half stroke width in pixels.
 *  @param value      32-bit RGBA colour.
 */
static void field_draw_segment_aa(Frame* restrict, float, float, float, float, float, uint32_t);

/** @brief Draw a bounding-box outline from an @ref ltrb32u.
 *  @param canvas  Target frame.
 *  @param r       Bounding box (read-only).
 *  @param colour  32-bit RGBA colour.
 */
static void field_draw_ltrb_o(Frame* restrict, const ltrb32u* restrict, const uint32_t);

/** @brief Draw a filled bounding box from an @ref ltrb32u.
 *  @param canvas  Target frame.
 *  @param r       Bounding box (read-only).
 *  @param colour  32-bit RGBA colour.
 */
static void field_draw_ltrb_f(Frame* restrict, const ltrb32u* restrict, const uint32_t);

/** @} */

/** Color & Utility ***********************************************************************************************************/

/**
 * @brief Extract a single byte from a 32-bit value.
 * @details Data layout: 0x FF FF FF FF, index 3 2 1 0 (MSB→LSB).
 * @param value  The 32-bit source value.
 * @param byte   Byte index (0 = LSB, 3 = MSB).
 * @return The extracted 8-bit value.
 */
[[nodiscard]] uint8_t field_extract_byte(uint32_t value, uint_fast8_t byte) [[reproducible]] {
    return (value >> (byte * 8)) & 0xFF;
}

/** @brief Convert normalised UV coordinates to screen pixel coordinates.
 *  @param x  Normalised X (0.0–1.0).
 *  @param y  Normalised Y (0.0–1.0, top-down).
 *  @param w  Target width in pixels.
 *  @param h  Target height in pixels.
 *  @return Screen-space pixel coordinates.
 */
[[nodiscard]] point32u field_uv_to_screen(float x, float y, uint32_t w, uint32_t h) [[reproducible]] {
    point32u s = {
        .x = (uint32_t)(x * (float)w),
        .y = (uint32_t)(y * (float)h)
    };
    return s;
}

/** @brief Convert screen pixel coordinates to normalised UV coordinates (Y flipped).
 *  @param x  Screen X pixel.
 *  @param y  Screen Y pixel (top-down).
 *  @param w  Source width in pixels.
 *  @param h  Source height in pixels.
 *  @return Normalised UV coordinates (Y: 0 at bottom, 1 at top).
 */
[[nodiscard]] point field_screen_to_uv(uint32_t x, uint32_t y, uint32_t w, uint32_t h) [[reproducible]] {
    point n = {
        .x =  (float)x / (float)w,
        .y =  1.0f - (float)y / (float)h
    };
    return n;
}

/** @brief Convert HSVA (0–255 each) to a packed 32-bit RGBA value.
 *  @param h  Hue (0–255, wraps at 256).
 *  @param s  Saturation (0–255).
 *  @param v  Value / brightness (0–255).
 *  @param a  Alpha (0–255).
 *  @return Packed 0xRRGGBBAA colour.
 */
[[nodiscard]] static uint32_t field_hsva_to_rgba(uint8_t h, uint8_t s, uint8_t v, uint8_t a) [[reproducible]] {
    const uint8_t region = h / 43;
    const uint8_t remainder = (h - region * 43) * 6;

    const uint8_t p = (v * (255 - s)) >> 8;
    const uint8_t q = (v * (255 - ((s * remainder) >> 8))) >> 8;
    const uint8_t t = (v * (255 - ((s * (255 - remainder)) >> 8))) >> 8;

    uint8_t r, g, b;
    switch (region) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
    return (r << 24) | (g << 16) | (b << 8) | a;
}

/** @brief Generate a deterministic colour from an index (golden-ratio hue spread).
 *  @param index  Unique index (e.g. entity index for stencil colouring).
 *  @param alpha  Alpha value (0–255).
 *  @return Packed 0xRRGGBBAA colour.
 */
[[nodiscard]] uint32_t field_index_to_hsv(uint32_t index, uint8_t alpha) {
    const uint8_t hue = (index * 137) & 0xFF;
    constexpr uint8_t sat = 204;
    constexpr uint8_t val = 230;
    return field_hsva_to_rgba(hue, sat, val, alpha);
}

/** Frame Operations **********************************************************************************************************/

/** @brief Set a single pixel in a frame (bounds-checked, no-op if out of range).
 *  @param frame  Target frame.
 *  @param x      Pixel X coordinate.
 *  @param y      Pixel Y coordinate.
 *  @param value  32-bit RGBA pixel value.
 */
static inline void field_frame_set(Frame* restrict frame, uint32_t x, uint32_t y, uint32_t value) {
    if(x < frame->width && y < frame->height)
    frame->data[x + y * frame->width] = value;
}

/** @brief Get a single pixel from a frame (bounds-checked, returns pixel [0,0] if OOB).
 *  @param frame  Source frame.
 *  @param x      Pixel X coordinate.
 *  @param y      Pixel Y coordinate.
 *  @return 32-bit RGBA pixel value.
 */
[[nodiscard]] static inline uint32_t field_frame_get(const Frame* restrict frame, uint32_t x, uint32_t y) {
    if(x < frame->width && y < frame->height) return frame->data[x + y * frame->width];
    return frame->data[0];
}

/** @brief Clamp a [lo,hi] pixel range to [0, frame_max-1]; false when the range
 *         is empty after clamping. The rect/line draw helpers loop over uint32
 *         bounds, so an unclamped edge — in particular a negative (wrapped to
 *         ~2^32) value from an off-screen rect — would spin the loop ~2^32
 *         times (an effective hang). Always clamp before looping.
 *         field_frame_set/field_frame_get already no-op out of bounds, so
 *         clamping preserves the visible result exactly. */
static inline bool field_clamp_range(int32_t* restrict lo, int32_t* restrict hi, int32_t frame_max) {
    if(*lo < 0) *lo = 0;
    if(*hi > frame_max - 1) *hi = frame_max - 1;
    return *lo <= *hi;
}

/** @brief Clear the entire frame buffer to zero (transparent black).
 *  @param frame  Target frame.
 */
static inline void field_frame_clr(Frame* restrict frame) {
    memset(frame->data, 0, frame->height * frame->width * sizeof(uint32_t));
    field_frame_mark(frame, 0, 0, (int32_t)frame->width - 1, (int32_t)frame->height - 1);
}

/** @brief Fill the entire frame with a single colour value.
 *  @param frame  Target frame.
 *  @param value  32-bit RGBA fill value.
 */
static inline void field_frame_fill(Frame* restrict frame, uint32_t value) {
    for(uint32_t i = 0; i < (frame->height * frame->width); ++i) frame->data[i] = value;
    field_frame_mark(frame, 0, 0, (int32_t)frame->width - 1, (int32_t)frame->height - 1);
}

/** @brief Allocate and zero-initialise a frame buffer (exact capacity).
 *  @param frame  Frame to initialise.
 *  @param x      Width in pixels.
 *  @param y      Height in pixels.
 */
static inline void field_frame_init(Frame* restrict frame, uint32_t x, uint32_t y) {
    field_frame_init_cap(frame, x, y, (size_t)x * y);
}

/** @brief Allocate and zero-initialise a frame buffer with explicit capacity.
 *  @param frame     Frame to initialise.
 *  @param x         Width in pixels.
 *  @param y         Height in pixels.
 *  @param capacity  Allocated pixel count (must be >= x × y).
 */
static inline void field_frame_init_cap(Frame* restrict frame, uint32_t x, uint32_t y, size_t capacity) {
    frame->width     = x;
    frame->height    = y;
    frame->capacity  = capacity;
    frame->data      = (uint32_t*)calloc(capacity, sizeof(uint32_t));
    frame->is_dirty  = false;
}

/** @brief Resize a frame buffer, preserving the overlapping top-left region.
 *  @details Heap policy: the array grows by +grow_num/grow_den of its capacity
 *           per step when the new size outgrows it, and is never reallocated
 *           on shrink — the slack stays allocated and is reused on the next
 *           grow. The used region is re-packed in place because the row
 *           stride changes with the width: memmove is overlap-safe within a
 *           row, and the row order is chosen so no row is overwritten before
 *           it is read (top-down when narrowing, bottom-up when widening).
 *           Growing zero-fills, shrinking crops. The full frame is marked
 *           dirty so the backend re-uploads it.
 *  @param frame     Frame to resize.
 *  @param w         New width in pixels.
 *  @param h         New height in pixels.
 *  @param grow_num  Grow-step numerator (must be >= 1).
 *  @param grow_den  Grow-step denominator (must be >= 1).
 */
static inline void field_frame_resize(Frame* restrict frame, uint32_t w, uint32_t h,
                                   uint32_t grow_num, uint32_t grow_den) {
    if(w == 0 || h == 0) return;
    if(w == frame->width && h == frame->height) return;

    const uint32_t old_w = frame->width;
    const uint32_t old_h = frame->height;
    const size_t   needed = (size_t)w * h;

    if(needed > frame->capacity) {
        size_t capacity = frame->capacity;
        /* The +num/den steps only make progress once capacity >= den/num —
         * seed the denominator so a frame created zero-sized (an anchored
         * node whose width is only set by this first resize) still grows. */
        if(capacity < grow_den) capacity = grow_den;
        do { capacity += (size_t)capacity * grow_num / grow_den; } while(capacity < needed);
        frame->data     = (uint32_t*)realloc(frame->data, capacity * sizeof(uint32_t));
        frame->capacity = capacity;
    }

    const uint32_t copy_w = w < old_w ? w : old_w;
    const uint32_t copy_h = h < old_h ? h : old_h;

    if(w > old_w) {
        /* Widening: re-pack bottom-up so a row's new location never clobbers
         * a row that is still to be read, then zero the grown area (right
         * strip of the kept rows plus any new bottom rows). copy_w == 0 means
         * the frame had no width — nothing to re-pack, and the zero-fill
         * below already covers every row. */
        if(copy_w)
            for(uint32_t y = copy_h; y-- > 0;)
                memmove(frame->data + (size_t)y * w, frame->data + (size_t)y * old_w,
                        (size_t)copy_w * sizeof(uint32_t));
        for(uint32_t y = 0; y < copy_h; ++y)
            memset(frame->data + (size_t)y * w + copy_w, 0,
                   (size_t)(w - copy_w) * sizeof(uint32_t));
        for(uint32_t y = copy_h; y < h; ++y)
            memset(frame->data + (size_t)y * w, 0, (size_t)w * sizeof(uint32_t));
    }
    else {
        /* Narrowing (or same width, which needs no re-pack): top-down. Zero
         * any new bottom rows when the height grew. */
        if(w < old_w)
            for(uint32_t y = 0; y < copy_h; ++y)
                memmove(frame->data + (size_t)y * w, frame->data + (size_t)y * old_w,
                        (size_t)copy_w * sizeof(uint32_t));
        for(uint32_t y = copy_h; y < h; ++y)
            memset(frame->data + (size_t)y * w, 0, (size_t)w * sizeof(uint32_t));
    }

    frame->width  = w;
    frame->height = h;
    field_frame_mark(frame, 0, 0, (int32_t)w - 1, (int32_t)h - 1);
}

/** @brief Free the frame's pixel buffer (does not free the Frame struct itself).
 *  @param frame  Frame whose data to free.
 */
static inline void field_frame_flush(Frame* restrict frame) {
    free(frame->data);
}

/** @brief Union a modified region into a frame's dirty rectangle.
 *  @details The rectangle is clamped to the frame bounds; empty or fully
 *           out-of-range rectangles are ignored. The draw primitives call
 *           this so the backend can upload only the changed region
 *           (dirty-rect texturing) instead of the whole layer. Cost is a
 *           few integer compares per primitive — deliberately NOT per pixel
 *           in field_frame_set(), which stays mark-free.
 *  @param frame  Target frame.
 *  @param l      Left edge (inclusive).
 *  @param t      Top edge (inclusive).
 *  @param r      Right edge (inclusive).
 *  @param b      Bottom edge (inclusive).
 */
static inline void field_frame_mark(Frame* restrict frame, int32_t l, int32_t t, int32_t r, int32_t b) {
    /* Clamp to frame bounds. The post-clamp degenerate check below also
     * catches inputs that were degenerate before clamping (e.g. r < l),
     * so no separate pre-clamp check is needed — saves two compares on
     * every call. */
    const int32_t fw = (int32_t)frame->width;
    const int32_t fh = (int32_t)frame->height;
    if(l < 0) l = 0;
    if(t < 0) t = 0;
    if(r >= fw) r = fw - 1;
    if(b >= fh) b = fh - 1;
    if(l > r || t > b) return;

    /* After clamping all values are in [0, fw-1] / [0, fh-1] — convert
     * once to uint32_t so the union path avoids repeated sign-extension. */
    const uint32_t ul = (uint32_t)l;
    const uint32_t ut = (uint32_t)t;
    const uint32_t ur = (uint32_t)r;
    const uint32_t ub = (uint32_t)b;

    if(!frame->is_dirty) {
        frame->dirty.l = ul;
        frame->dirty.t = ut;
        frame->dirty.r = ur;
        frame->dirty.b = ub;
        frame->is_dirty = true;
        return;
    }
    if(ul < frame->dirty.l) frame->dirty.l = ul;
    if(ut < frame->dirty.t) frame->dirty.t = ut;
    if(ur > frame->dirty.r) frame->dirty.r = ur;
    if(ub > frame->dirty.b) frame->dirty.b = ub;
}

/** @brief Reset a frame's dirty rectangle (call after the region was uploaded).
 *  @param frame  Target frame.
 */
static inline void field_frame_dirty_reset(Frame* restrict frame) {
    frame->is_dirty = false;
}

/** @brief Copy all pixels from source to target (dimensions must match).
 *  @param target  Destination frame.
 *  @param source  Source frame.
 */
static inline void field_frame_copy(Frame* restrict target, const Frame* restrict source) {
    for(uint32_t i = 0; i < target->height * target->width; i++) target->data[i] = source->data[i];
    field_frame_mark(target, 0, 0, (int32_t)target->width - 1, (int32_t)target->height - 1);
}

/** @brief Copy source to target, recoloring each pixel via field_index_to_hsv.
 *  @param target  Destination frame.
 *  @param source  Source frame (used as stencil index).
 *  @param alpha   Alpha value for the recolored output.
 */
static void field_frame_copy_with_alpha(Frame* restrict target, const Frame* restrict source, uint8_t alpha) {
    for(uint32_t i = 0; i < target->height * target->width; ++i) {
        auto data = field_index_to_hsv(source->data[i] + 0x2, alpha);
        target->data[i] = data;
    }
    field_frame_mark(target, 0, 0, (int32_t)target->width - 1, (int32_t)target->height - 1);
}

/** @brief Copy source to target at a pixel offset, skipping transparent (zero) pixels.
 *  @param target  Destination frame.
 *  @param source  Source frame.
 *  @param xo      X offset in target.
 *  @param yo      Y offset in target.
 */
static inline void field_frame_copy_at(Frame* restrict target, const Frame* restrict source, uint32_t xo, uint32_t yo) {
    field_frame_mark(target, (int32_t)xo, (int32_t)yo,
                  (int32_t)(xo + source->width - 1),
                  (int32_t)(yo + source->height - 1));
    for(uint32_t y = 0; y < source->height; y++) {
        for(uint32_t x = 0; x < source->width; x++) {
            auto data = field_frame_get(source, x, y);
            if(data)
                field_frame_set(target, x + xo, y + yo, data);
        }
    }
}

/** Draw Primitives ***********************************************************************************************************/

/** @brief Draw a rectangle outline (1-pixel border).
 *  @param frame   Target frame.
 *  @param l       Left edge.
 *  @param t       Top edge.
 *  @param r       Right edge (inclusive).
 *  @param b       Bottom edge (inclusive).
 *  @param colour  32-bit RGBA colour.
 */
static inline void field_draw_rect_o(Frame* restrict frame, uint32_t l, uint32_t t, uint32_t r, uint32_t b, const uint32_t colour) {
    field_frame_mark(frame, (int32_t)l, (int32_t)t, (int32_t)r, (int32_t)b);
    int32_t li = (int32_t)l, ri = (int32_t)r, ti = (int32_t)t, bi = (int32_t)b;
    if(!field_clamp_range(&li, &ri, (int32_t)frame->width)) return;
    if(!field_clamp_range(&ti, &bi, (int32_t)frame->height)) return;
    for(int32_t i = li; i <= ri; i++) {
        field_frame_set(frame, (uint32_t)i, (uint32_t)ti, colour);
        field_frame_set(frame, (uint32_t)i, (uint32_t)bi, colour);
    }

    for(int32_t i = ti; i <= bi; i++) {
        field_frame_set(frame, (uint32_t)li, (uint32_t)i, colour);
        field_frame_set(frame, (uint32_t)ri, (uint32_t)i, colour);
    }
}

/** @brief Draw a filled rectangle.
 *  @param frame   Target frame.
 *  @param l       Left edge.
 *  @param t       Top edge.
 *  @param r       Right edge (inclusive).
 *  @param b       Bottom edge (inclusive).
 *  @param colour  32-bit RGBA colour.
 */
static inline void field_draw_rect_f(Frame* restrict frame, uint32_t l, uint32_t t, uint32_t r, uint32_t b, const uint32_t colour) {
    field_frame_mark(frame, (int32_t)l, (int32_t)t, (int32_t)r, (int32_t)b);
    int32_t li = (int32_t)l, ri = (int32_t)r, ti = (int32_t)t, bi = (int32_t)b;
    if(!field_clamp_range(&li, &ri, (int32_t)frame->width)) return;
    if(!field_clamp_range(&ti, &bi, (int32_t)frame->height)) return;
    for(int32_t y = ti; y <= bi; ++y) {
        for(int32_t x = li; x <= ri; ++x) {
            field_frame_set(frame, (uint32_t)x, (uint32_t)y, colour);
        }
    }
}

/** @brief Draw a vertical line.
 *  @param frame  Target frame.
 *  @param x      X column.
 *  @param yo     Start Y (inclusive).
 *  @param ye     End Y (inclusive).
 *  @param value  32-bit RGBA colour.
 */
static inline void field_draw_line_v(Frame* restrict frame, uint32_t x, uint32_t yo, uint32_t ye, const uint32_t value) {
    field_frame_mark(frame, (int32_t)x, (int32_t)yo, (int32_t)x, (int32_t)ye);
    int32_t xi = (int32_t)x, yi = (int32_t)yo, yei = (int32_t)ye;
    if(!field_clamp_range(&xi, &xi, (int32_t)frame->width)) return;
    if(!field_clamp_range(&yi, &yei, (int32_t)frame->height)) return;
    for(int32_t y = yi; y <= yei; ++y)
        field_frame_set(frame, (uint32_t)xi, (uint32_t)y, value);
}

/** @brief Draw a horizontal line.
 *  @param frame  Target frame.
 *  @param y      Y row.
 *  @param xo     Start X (inclusive).
 *  @param xe     End X (inclusive).
 *  @param value  32-bit RGBA colour.
 */
static inline void field_draw_line_h(Frame* restrict frame, uint32_t y, uint32_t xo, uint32_t xe, const uint32_t value) {
    field_frame_mark(frame, (int32_t)xo, (int32_t)y, (int32_t)xe, (int32_t)y);
    int32_t yi = (int32_t)y, xi = (int32_t)xo, xei = (int32_t)xe;
    if(!field_clamp_range(&yi, &yi, (int32_t)frame->height)) return;
    if(!field_clamp_range(&xi, &xei, (int32_t)frame->width)) return;
    for(int32_t x = xi; x <= xei; ++x)
        field_frame_set(frame, (uint32_t)x, (uint32_t)yi, value);
}

/** @brief Alpha-blend a source colour over a destination pixel by coverage.
 *  @param dst       Destination pixel value (0xRRGGBBAA).
 *  @param src       Source colour (0xRRGGBBAA).
 *  @param coverage  Blend factor (0.0 = fully dst, 1.0 = fully src).
 *  @return Blended pixel value (0xRRGGBBAA).
 *  @note Assumes source is opaque (alpha = 0xFF); result alpha is 0xFF.
 *        All palette colours are opaque, so this covers every UI use case.
 */
[[nodiscard]] static inline uint32_t field_blend_coverage(uint32_t dst, uint32_t src, float coverage) [[reproducible]] {
    const float inv = 1.0f - coverage;
    // Unpack RGB channels (pixel format: 0xRRGGBBAA)
    const float sr = (float)((src >> 24) & 0xFFu);
    const float sg = (float)((src >> 16) & 0xFFu);
    const float sb = (float)((src >>  8) & 0xFFu);
    const float dr = (float)((dst >> 24) & 0xFFu);
    const float dg = (float)((dst >> 16) & 0xFFu);
    const float db = (float)((dst >>  8) & 0xFFu);
    // Linear blend per channel, repack with opaque alpha
    const uint32_t r = (uint32_t)(sr * coverage + dr * inv);
    const uint32_t g = (uint32_t)(sg * coverage + dg * inv);
    const uint32_t b = (uint32_t)(sb * coverage + db * inv);
    return (r << 24) | (g << 16) | (b << 8) | 0xFFu;
}

/** @brief Draw a filled antialiased circle (analytic SDF coverage).
 *  @param frame  Target frame.
 *  @param xc     Centre X (sub-pixel precision).
 *  @param yc     Centre Y (sub-pixel precision).
 *  @param r      Radius in pixels.
 *  @param value  32-bit RGBA colour.
 *  @note Uses a signed-distance field: interior pixels are written directly
 *        (squared-distance early-out, no sqrt); only the ~2πr boundary pixels
 *        compute sqrtf + alpha blend for perfect box-filtered antialiasing.
 */
static void field_draw_sdf_circle_fill(Frame* restrict frame, float xc, float yc, float r, uint32_t value) {
    if (r <= 0.0f) return;

    // Bounding box with 1px margin for the AA fringe
    const int32_t l  = (int32_t)floorf(xc - r - 1.0f);
    const int32_t t  = (int32_t)floorf(yc - r - 1.0f);
    const int32_t rr = (int32_t)ceilf (xc + r + 1.0f);
    const int32_t b  = (int32_t)ceilf (yc + r + 1.0f);

    field_frame_mark(frame, l, t, rr, b);

    // Squared radii for sqrt-free early-out:
    //   dist <= r_inner  →  full coverage (direct write, no blend)
    //   dist >= r_outer  →  zero coverage (skip)
    const float r_inner    = r - 0.5f;
    const float r_outer    = r + 0.5f;
    const float r_inner_sq = r_inner * r_inner;
    const float r_outer_sq = r_outer * r_outer;

    // Clamp scan region to frame bounds — eliminates per-pixel bounds checks
    const int32_t x0 = l  < 0 ? 0 : l;
    const int32_t x1 = rr >= (int32_t)frame->width  ? (int32_t)frame->width  - 1 : rr;
    const int32_t y0 = t  < 0 ? 0 : t;
    const int32_t y1 = b  >= (int32_t)frame->height ? (int32_t)frame->height - 1 : b;

    const uint32_t w = frame->width;

    for (int32_t py = y0; py <= y1; ++py) {
        const float dy    = (float)py + 0.5f - yc;  // sample at pixel centre
        const float dy_sq = dy * dy;
        uint32_t* restrict row = frame->data + (uint32_t)py * w;

        for (int32_t px = x0; px <= x1; ++px) {
            const float dx   = (float)px + 0.5f - xc;
            const float d_sq = dx * dx + dy_sq;

            if (d_sq >= r_outer_sq) continue;       // outside the AA fringe

            if (d_sq <= r_inner_sq) {
                row[px] = value;                    // fully covered — direct write
            } else {
                // Boundary pixel — sqrt + blend (~2πr pixels total)
                const float dist     = sqrtf(d_sq);
                const float coverage = r_outer - dist;  // linear falloff 0..1
                row[px] = field_blend_coverage(row[px], value, coverage);
            }
        }
    }
}

/** @brief Draw an antialiased circle outline (analytic SDF ring).
 *  @param frame     Target frame.
 *  @param xc        Centre X (sub-pixel precision).
 *  @param yc        Centre Y (sub-pixel precision).
 *  @param r         Radius to the ring centreline in pixels.
 *  @param thickness Stroke thickness in pixels (1.0 = hairline).
 *  @param value     32-bit RGBA colour.
 *  @note Same SDF approach as field_draw_sdf_circle_fill; coverage falls off linearly
 *        across the ring band. Pixels in the hole (dist < r - thickness/2)
 *        and outside the outer edge are skipped via squared-distance tests.
 */
static inline void field_draw_sdf_circle_stroke(Frame* restrict frame, float xc, float yc, float r, float thickness, uint32_t value) {
    if (thickness <= 0.0f) return;

    const float half_t = thickness * 0.5f;

    // Bounding box with 1px margin for the AA fringe
    const int32_t l  = (int32_t)floorf(xc - r - half_t - 1.0f);
    const int32_t t  = (int32_t)floorf(yc - r - half_t - 1.0f);
    const int32_t rr = (int32_t)ceilf (xc + r + half_t + 1.0f);
    const int32_t b  = (int32_t)ceilf (yc + r + half_t + 1.0f);

    field_frame_mark(frame, l, t, rr, b);

    // Squared radii for sqrt-free early-out:
    //   dist >= r_outer  →  outside the ring (skip)
    //   dist <= r_inner  →  inside the hole (skip); r_inner < 0 means no hole
    const float r_outer    = r + half_t + 0.5f;
    const float r_outer_sq = r_outer * r_outer;
    const float r_inner    = r - half_t - 0.5f;
    const float r_inner_sq = r_inner > 0.0f ? r_inner * r_inner : -1.0f;

    // Clamp scan region to frame bounds
    const int32_t x0 = l  < 0 ? 0 : l;
    const int32_t x1 = rr >= (int32_t)frame->width  ? (int32_t)frame->width  - 1 : rr;
    const int32_t y0 = t  < 0 ? 0 : t;
    const int32_t y1 = b  >= (int32_t)frame->height ? (int32_t)frame->height - 1 : b;

    const uint32_t w = frame->width;

    for (int32_t py = y0; py <= y1; ++py) {
        const float dy    = (float)py + 0.5f - yc;
        const float dy_sq = dy * dy;
        uint32_t* restrict row = frame->data + (uint32_t)py * w;

        for (int32_t px = x0; px <= x1; ++px) {
            const float dx   = (float)px + 0.5f - xc;
            const float d_sq = dx * dx + dy_sq;

            if (d_sq >= r_outer_sq) continue;       // outside the ring
            if (d_sq <= r_inner_sq) continue;       // inside the hole

            // Ring SDF: linear falloff from the centreline
            const float dist     = sqrtf(d_sq);
            const float coverage = half_t + 0.5f - fabsf(dist - r);
            if (coverage <= 0.0f) continue;

            if (coverage >= 1.0f) {
                row[px] = value;                    // fully covered
            } else {
                row[px] = field_blend_coverage(row[px], value, coverage);
            }
        }
    }
}

/** @brief Draw an antialiased line segment (analytic SDF capsule coverage).
 *  @param frame      Target frame.
 *  @param x0,y0      Segment start (sub-pixel precision).
 *  @param x1,y1      Segment end.
 *  @param half_width Half stroke width in pixels (1.0 = ~2px visible line).
 *  @param value      32-bit RGBA colour.
 *  @note Same SDF approach as field_draw_sdf_circle_stroke: interior pixels are
 *        written directly (squared-distance early-out, no sqrt); only the ~fringe
 *        pixels compute sqrtf + blend. Distance is point-to-segment (t clamped
 *        to [0,1]), so caps are round.
 */
static inline void field_draw_segment_aa(Frame* restrict frame,
                                       float x0, float y0, float x1, float y1,
                                       float half_width, uint32_t value) {
    if (half_width <= 0.0f) return;

    const float hw = half_width + 0.5f;             // +0.5 for the AA fringe
    const int32_t l  = (int32_t)floorf(fminf(x0, x1) - hw - 1.0f);
    const int32_t t  = (int32_t)floorf(fminf(y0, y1) - hw - 1.0f);
    const int32_t rr = (int32_t)ceilf (fmaxf(x0, x1) + hw + 1.0f);
    const int32_t b  = (int32_t)ceilf (fmaxf(y0, y1) + hw + 1.0f);

    field_frame_mark(frame, l, t, rr, b);

    const float r_outer_sq = hw * hw;

    const int32_t x0c = l  < 0 ? 0 : l;
    const int32_t x1c = rr >= (int32_t)frame->width  ? (int32_t)frame->width  - 1 : rr;
    const int32_t y0c = t  < 0 ? 0 : t;
    const int32_t y1c = b  >= (int32_t)frame->height ? (int32_t)frame->height - 1 : b;

    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len_sq = dx * dx + dy * dy;

    const uint32_t w = frame->width;

    for (int32_t py = y0c; py <= y1c; ++py) {
        const float cy = (float)py + 0.5f;
        uint32_t* restrict row = frame->data + (uint32_t)py * w;
        for (int32_t px = x0c; px <= x1c; ++px) {
            const float cx = (float)px + 0.5f;
            /* Closest point on the segment to the pixel centre. */
            float u = 0.0f;
            if (len_sq > 1e-12f) {
                u = ((cx - x0) * dx + (cy - y0) * dy) / len_sq;
                if (u < 0.0f) u = 0.0f; else if (u > 1.0f) u = 1.0f;
            }
            const float ex = cx - (x0 + u * dx);
            const float ey = cy - (y0 + u * dy);
            const float d_sq = ex * ex + ey * ey;

            if (d_sq >= r_outer_sq) continue;

            const float dist = sqrtf(d_sq);
            const float coverage = hw - dist;      // linear falloff 0..1
            if (coverage >= 1.0f) row[px] = value;
            else if (coverage > 0.0f) row[px] = field_blend_coverage(row[px], value, coverage);
        }
    }
}

/** @brief Draw a single glyph from a bitmap font (no dirty-rect mark).
 *  @details Pixel-writing core shared by @ref field_draw_glyph and
 *           @ref fieldDrawTextLabel. Callers that batch multiple glyphs
 *           (e.g. text labels) should mark the full label bounds once
 *           and call this per glyph — avoids N redundant field_frame_mark
 *           calls for an N-character string.
 *  @param frame   Target frame.
 *  @param font    Font bitmap (size bytes per glyph, row-major: MSB = leftmost pixel).
 *  @param size    Glyph width/height in pixels (≤ 8, one byte per row).
 *  @param id      Glyph index.
 *  @param l       Left pixel position.
 *  @param t       Top pixel position.
 *  @param colour  32-bit RGBA colour.
 *  @details Fast path: when the glyph is fully on-screen, writes go directly
 *           to @c frame->data with a hoisted row pointer — no per-pixel bounds
 *           checks or address multiplies. Empty rows are skipped entirely.
 *           Clipped glyphs fall back to bounds-checked @ref field_frame_set.
 */
static inline void field_draw_glyph_core(Frame* restrict frame, const uint8_t* restrict font, uint32_t size, uint32_t id, uint32_t l, uint32_t t, const uint32_t colour) {
    const uint8_t* glyph = font + id * size;

    /* Fast path: glyph fully on-screen — direct writes, no per-pixel bounds checks. */
    if(l + size <= frame->width && t + size <= frame->height) {
        uint32_t* dst = frame->data + t * frame->width + l;
        for(uint32_t y = 0; y < size; y++) {
            uint8_t row = glyph[y];
            if(row == 0) { dst += frame->width; continue; }  /* skip empty rows */
            for(uint32_t x = 0; x < size; x++) {
                if(row & 0x80) dst[x] = colour;
                row <<= 1;
            }
            dst += frame->width;
        }
    }
    /* Slow path: clipped — bounds-checked per pixel. */
    else {
        for(uint32_t y = 0; y < size; y++) {
            uint8_t row = glyph[y];
            if(row == 0) continue;
            for(uint32_t x = 0; x < size; x++) {
                if(row & 0x80) field_frame_set(frame, x + l, y + t, colour);
                row <<= 1;
            }
        }
    }
}

/** @brief Draw a single glyph from a bitmap font.
 *  @param frame   Target frame.
 *  @param font    Font bitmap (size bytes per glyph, row-major: MSB = leftmost pixel).
 *  @param size    Glyph width/height in pixels (≤ 8, one byte per row).
 *  @param id      Glyph index.
 *  @param l       Left pixel position.
 *  @param t       Top pixel position.
 *  @param colour  32-bit RGBA colour.
 *  @details Marks the glyph bounds then delegates to @ref field_draw_glyph_core.
 */
static inline void field_draw_glyph(Frame* restrict frame, const uint8_t* restrict font, uint32_t size, uint32_t id, uint32_t l, uint32_t t, const uint32_t colour) {
    field_frame_mark(frame, (int32_t)l, (int32_t)t, (int32_t)(l + size - 1), (int32_t)(t + size - 1));
    field_draw_glyph_core(frame, font, size, id, l, t, colour);
}

/** @brief Draw a text label using the embedded bitmap font.
 *  @param frame   Target frame.
 *  @param font    Font bitmap (size bytes per glyph).
 *  @param size    Glyph width/height in pixels (character advance).
 *  @param text    Null-terminated string; each byte is a CP437 code point and
 *                indexes the font directly (glyph id = (uint8_t)byte, 0–255).
 *  @param l       Left pixel position.
 *  @param t       Top pixel position.
 *  @param _w      Unused (reserved for future clipping).
 *  @param _h      Unused (reserved for future clipping).
 *  @param colour  32-bit RGBA colour.
 *  @details Marks the full label bounds once, then draws each glyph via
 *           @ref field_draw_glyph_core — one field_frame_mark call total instead
 *           of N+1.
 */
static inline void fieldDrawTextLabel(Frame* restrict frame, const uint8_t* restrict font, uint32_t size, const char* restrict text, uint32_t l, uint32_t t, uint32_t, uint32_t, const uint32_t colour) {
    uint32_t n = strlen(text);
    field_frame_mark(frame, (int32_t)l, (int32_t)t, (int32_t)(l + n * size - 1), (int32_t)(t + size - 1));
    for(uint32_t i = 0; i < n; i++) {
        /* Cast to uint8_t first: char may be signed, and CP437 code points
         * 128-255 are stored as raw bytes in the label string. Without the
         * cast, byte 128 becomes -128 (signed char) and wraps to a huge
         * uint32_t glyph index (OOB read). */
        field_draw_glyph_core(frame, font, size, (uint8_t)text[i], l + i * size, t, colour);
    }
}

/** Sprite Operations *********************************************************************************************************/

/** @brief Allocate a sprite with @c nframes frames of size @c w × @c h.
 *  @param sprite   Sprite to initialise.
 *  @param w        Frame width in pixels.
 *  @param h        Frame height in pixels.
 *  @param nframes  Number of animation frames.
 */
static inline void field_sprite_init(Sprite* restrict sprite, uint32_t w, uint32_t h, uint32_t nframes) {
    Frame temp;
    field_frame_init(&temp, w, h);

    sprite->data = (Frame*)malloc(nframes * sizeof(temp));
    sprite->width = w;
    sprite->height = h;
    sprite->nframes = nframes;

    field_frame_flush(&temp);
    
    for(uint32_t i = 0; i < sprite->nframes; i++) {
        field_frame_init(&sprite->data[i], w, h);
    }
}

/** @brief Free all frame buffers and the sprite's frame array.
 *  @param sprite  Sprite to release.
 */
static inline void field_sprite_flush(Sprite* restrict sprite) {
    for(uint32_t i = 0; i < sprite->nframes; i++) {
        field_frame_flush(&sprite->data[i]);
    }
    free(sprite->data);
}

/** @brief Load a horizontal stripe image into sprite frames.
 *  @details The source frame must be @c w × (h * nframes); each frame
 *           is extracted from a consecutive vertical slice.
 *  @param sprite  Target sprite (must be pre-allocated with matching dimensions).
 *  @param frame   Source stripe image.
 */
static inline void field_sprite_load_stripe(Sprite* restrict sprite, const Frame* restrict frame) {
    for(uint32_t i = 0; i < sprite->nframes; i++) {
        for(uint32_t y = 0; y < sprite->height; y++) {
            for(uint32_t x = 0; x < sprite->width; x++) {
                field_frame_set(&sprite->data[i], x, y, field_frame_get(frame, x, y + (i * sprite->height)));
            }
        }
    }
}

/** @brief Draw a bounding-box outline from an @ref ltrb32u.
 *  @param canvas  Target frame.
 *  @param r       Bounding box (left, top, right, bottom).
 *  @param colour  32-bit RGBA colour.
 */
static inline void field_draw_ltrb_o(Frame* restrict canvas, const ltrb32u* restrict r, const uint32_t colour) {
    field_frame_mark(canvas, (int32_t)r->l, (int32_t)r->t, (int32_t)r->r, (int32_t)r->b);
    int32_t l = (int32_t)r->l, t = (int32_t)r->t, rr = (int32_t)r->r, b = (int32_t)r->b;
    if(!field_clamp_range(&l, &rr, (int32_t)canvas->width)) return;
    if(!field_clamp_range(&t, &b, (int32_t)canvas->height)) return;
    for(int32_t i = l; i <= rr; ++i) {
        field_frame_set(canvas, (uint32_t)i, (uint32_t)t, colour);
        field_frame_set(canvas, (uint32_t)i, (uint32_t)b, colour);
    }
    for(int32_t i = t; i <= b; i++) {
        field_frame_set(canvas, (uint32_t)l, (uint32_t)i, colour);
        field_frame_set(canvas, (uint32_t)rr, (uint32_t)i, colour);
    }
}

/** @brief Draw a filled bounding box from an @ref ltrb32u.
 *  @param canvas  Target frame.
 *  @param r       Bounding box (left, top, right, bottom).
 *  @param colour  32-bit RGBA colour.
 */
static inline void field_draw_ltrb_f(Frame* restrict canvas, const ltrb32u* restrict r, const uint32_t colour)
{
    field_frame_mark(canvas, (int32_t)r->l, (int32_t)r->t, (int32_t)r->r, (int32_t)r->b);
    int32_t l = (int32_t)r->l, t = (int32_t)r->t, rr = (int32_t)r->r, b = (int32_t)r->b;
    if(!field_clamp_range(&l, &rr, (int32_t)canvas->width)) return;
    if(!field_clamp_range(&t, &b, (int32_t)canvas->height)) return;
    for(int32_t y = t; y <= b; ++y) {
        for(int32_t x = l; x <= rr; ++x) {
            field_frame_set(canvas, (uint32_t)x, (uint32_t)y, colour);
        }
    }
}

/** @brief Expand a polyline into an anti-aliased triangle strip for GPU rendering.
 *
 *  Converts @c count points (x,y pairs in 0-1 normalized coords, Y-up) into
 *  @c count*2 vertices of 3 floats each (x, y, u) where u is the across-line
 *  UV (0 = left edge, 1 = right edge). The fragment shader uses u for
 *  procedural anti-aliasing.
 *
 *  The expansion is done in screen pixel space so the line width is uniform
 *  regardless of aspect ratio. Interior points use the chord direction
 *  (from i-1 to i+1) which is cheaper than averaging segment directions and
 *  gives the same result for smooth curves.
 *
 *  @param out         Output buffer, must hold count*2*3 floats.
 *  @param data        Input polyline, count*2 floats (x,y pairs, 0-1 Y-up).
 *  @param count       Number of input points (>= 2).
 *  @param viewport_w  Viewport width in pixels.
 *  @param viewport_h  Viewport height in pixels.
 *  @param half_width  Half line width in pixels (e.g. 1.5 for a ~2px visible line).
 */
static inline void field_expand_polyline_aa(float* restrict out,
                                         const float* restrict data,
                                         uint32_t count,
                                         float viewport_w,
                                         float viewport_h,
                                         float half_width)
{
    const float inv_w = 1.0f / viewport_w;
    const float inv_h = 1.0f / viewport_h;

    for (uint32_t i = 0; i < count; ++i) {
        const float x = data[i * 2];
        const float y = data[i * 2 + 1];

        /* Direction in pixel space (Y-down: pixel Y is flipped from normalized Y-up).
         * Endpoints use the single adjacent segment; interior points use the
         * chord (i-1 → i+1) which is one subtraction instead of two normalised
         * segment averages — same result for smooth curves. */
        float dx, dy;
        if (i == 0) {
            dx = (data[2] - x) * viewport_w;
            dy = (y - data[3]) * viewport_h;
        } else if (i == count - 1) {
            dx = (x - data[(i - 1) * 2]) * viewport_w;
            dy = (data[(i - 1) * 2 + 1] - y) * viewport_h;
        } else {
            dx = (data[(i + 1) * 2] - data[(i - 1) * 2]) * viewport_w;
            dy = (data[(i - 1) * 2 + 1] - data[(i + 1) * 2 + 1]) * viewport_h;
        }

        /* Normalize; fall back to horizontal for degenerate cases */
        const float len = sqrtf(dx * dx + dy * dy);
        if (len > 1e-6f) { dx /= len; dy /= len; }
        else             { dx = 1.0f; dy = 0.0f; }

        /* Perpendicular (normal) in pixel space, converted to normalized space.
         * nxn = -dy * hw / W, nyn = -dx * hw / H (Y negated because pixel Y is flipped). */
        const float nx = -dy * half_width * inv_w;
        const float ny = -dx * half_width * inv_h;

        /* Left edge (u=0) and right edge (u=1) */
        float* v0 = &out[i * 6];
        v0[0] = x + nx;
        v0[1] = y + ny;
        v0[2] = 0.0f;

        float* v1 = &out[i * 6 + 3];
        v1[0] = x - nx;
        v1[1] = y - ny;
        v1[2] = 1.0f;
    }
}
