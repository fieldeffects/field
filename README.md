# field — standalone immediate-mode 2-D UI library

`field` is a minimal, header-only, **backend-free** GUI library: a layered canvas
(`Field`) of draggable `Node` containers holding `Entity` widgets (sliders,
encoders, rotaries, checkboxes, buttons, sockets, textboxes), with stencil-based
mouse hit-testing and software rendering into CPU `Frame` layers (32-bit RGBA).

It has **no dependency on Vulkan, OpenGL, GLFW, or any windowing system**. It
renders into its own pixel buffers, so it can sit *alongside* GPU-rendered
content in any host program — attach it like imgui.

## Files

| file | contents |
|---|---|
| `field.h` | the whole core: Field/Node/Entity, layers, hit-testing, widgets, dispatch tables |
| `geometry.h` | software 2-D primitives: `Frame`/`Sprite`, shapes, SDF circles, text, colours |
| `fonts.h` | embedded 8×8 bitmap font |
| `field_s7.h` | optional s7 Scheme scripting bindings (host provides s7, include path resolves `s7/s7.h`) |
| `plugins/oscillograph.h` | example plugin: the ST_CRT oscillograph display, kept **out** of the core |
| `backend/` | optional GPU backends (GLFW host + Vulkan/OpenGL) — **not** included by `field.h`; the core stays GPU-free |

Everything is header-only and C23. Single-translation-unit style: include the
headers in one `.c` file (the dispatch tables are defined in the headers).

## Attaching field to a host (imgui-style)

```c
#include "field/field.h"

/* once, at startup */
Field* ui = fieldCreateField(x, y, w, h, /*node capacity*/ 16, ROOT);

/* build the UI — C API … */
Node* n = fieldCreateNode(ui, 200, 100, 8);
SectorDescriptor d = { .id = 1, .bounds = {10, 10, 100, 20},
                       .type = ST_SLIDER, .core_type = F_CT_CONTROL,
                       .range = {0, 100}, .step = {1, 0.1f} };
Entity* slider = fieldCreateEntity(n, &d);
fieldPlaceNode(ui, n, 40, 40);

/* … or from s7 Scheme — see field_s7.h */
/*   s7: field_s7_bind(s7, ui);  then (load-module "mymodule"), (place-node n x y), … */

/* per frame: plugin hooks, input, paint, present */
field_new_frame(ui);                     /* run plugin frame hooks once */
field_hit_test(ui, mx, my);              /* move / hover enter-leave */
field_hit_test_down(ui, mx, my, LMB);    /* press   */
field_hit_test_up(ui, mx, my, LMB);      /* release */
if (ui->drag) field_hit_test_drag(ui, mx, my);  /* drag while a sector is held */
field_scroll(ui, mx, my, dx, dy);        /* wheel   */
field_resize_field(ui, new_w, new_h);    /* window resize */

field_draw_scene(ui);                    /* paint dirty entities into the layers */

/* present — pick one: */
/* GPU host: upload each layer as a texture, composite at ui->bounds; only the
 * dirty rect (frame->dirty) changed since last upload: */
for (int i = 0; i < CC; ++i) {
    Frame* f = field_layer(ui, i);
    if (f->is_dirty) { upload_rect(f); field_frame_dirty_reset(f); }
}
/* software host: flatten everything into your framebuffer at (x, y): */
field_composite(ui, host_frame, x, y);

/* shutdown */
fieldDestroyField(ui);
```

Input entry points are `field_hit_test` (move), `field_hit_test_down` / `field_hit_test_up`
(press/release, with a `ControlModifier` button bitmask), `field_hit_test_drag`
(drag while `field->drag`), `field_scroll`, and `field_resize_field` — the host's
event loop just forwards raw events to them.

## Scripting with s7

`field_s7.h` binds the constants (`ST_*`, `F_CT_*`, `VERTICAL`, `ANCHOR_*`, …)
and primitives (`create-sector-descriptor`, `create-node`, `place-node`,
`create-entity`, `find-entity`, `connect-sockets`, `set-control`, `set-text`,
`resize-field`, `load-module`) plus the `*field*` variable. Module descriptors
are plain Scheme lists of sector descriptors — see `modules/*.scm` in the loom
app for the convention.

## Plugins

Domain widgets are **not** in the core — the core `SectorType` enum contains
only the generic widgets, and plugins register their own type ids at runtime.
See `plugins/oscillograph.h` for the full pattern:

```c
#include "field/plugins/oscillograph.h"
uint32_t t = field_plugin_oscillograph_register(field);  /* registers sector type
                                                          + per-frame hook */
field_plugin_oscillograph_s7_bind(s7);                     /* binds ST_CRT, set-crt-fps */
```

A plugin is two things, both registered at init time (never on the hot path):

- `field_register_sector(&handlers)` — appends a `SectorHandlers` vtable
  (`create`/`free`/`init`/`set`/`draw`/`drag`/`scroll`/`enter`/`leave`/`release`;
  NULL = no-op) to the dispatch tables (sized `FIELD_SECTOR_MAX`) and returns the
  new type id. The type id goes into `SectorDescriptor.type` — the plugin
  typically binds it to Scheme (e.g. `ST_CRT`). The descriptor's `aux_x`/`aux_y`
  fields are generic plugin-defined UIDs.
- `field_add_frame_hook(field, fn, data)` — a per-frame hook run once per
  `field_new_frame()` (never per node/pixel); plugins use it for streaming updates
  and set `field->min_frame_ms` as the host's wake hint.

## Build

The library needs only a C23 compiler. From the loom repo, CMake exposes it as
the header-only `field` INTERFACE target; any host links it and adds the repo
root to its include path. Loom's own GLFW + Vulkan/OpenGL host lives in the
optional `backend/` subpackage (`field/backend/`) — include it only if you want
that window/GPU path; the core never pulls it in.
