#ifndef DILLEN_GUI_BRIDGE_H
#define DILLEN_GUI_BRIDGE_H

#include "dillen_map_bridge.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Optional GUI on the same map/session handle. The map ABI's lifetime,
 * threading, UTF-8, output struct_size and error rules also apply here.
 * open succeeds with available=0 when content has no desktop_view/gui_source;
 * dillen_gui_status then explains why. Malformed declared GUI is an error.
 * Texture IDs start at 1 and stay stable until close/open/prepare. */
enum dillen_gui_key {
    DILLEN_GUI_KEY_UNKNOWN = 0, DILLEN_GUI_KEY_LEFT = 1,
    DILLEN_GUI_KEY_RIGHT = 2, DILLEN_GUI_KEY_HOME = 3,
    DILLEN_GUI_KEY_END = 4, DILLEN_GUI_KEY_BACKSPACE = 5,
    DILLEN_GUI_KEY_DELETE = 6, DILLEN_GUI_KEY_TAB = 7,
    DILLEN_GUI_KEY_ENTER = 8, DILLEN_GUI_KEY_ESCAPE = 9,
    DILLEN_GUI_KEY_SPACE = 10, DILLEN_GUI_KEY_TEXT = 11,
    DILLEN_GUI_KEY_SELECT_ALL = 12
};
enum dillen_gui_key_flags {
    DILLEN_GUI_SHIFT = 1, DILLEN_GUI_CONTROL = 2,
    DILLEN_GUI_ALT = 4, DILLEN_GUI_REPEAT = 8
};
enum dillen_gui_pointer_flags {
    DILLEN_GUI_PRESS = 1, DILLEN_GUI_RELEASE = 2, DILLEN_GUI_DRAG = 4,
    DILLEN_GUI_SECONDARY_PRESS = 8, DILLEN_GUI_SECONDARY_RELEASE = 16
};
enum dillen_gui_pointer_modifiers {
    DILLEN_POINTER_SHIFT = 0x100u, DILLEN_POINTER_CONTROL = 0x200u,
    DILLEN_POINTER_MODIFIERS = DILLEN_POINTER_SHIFT | DILLEN_POINTER_CONTROL
};

typedef struct dillen_gui_info {
    uint32_t struct_size;
    uint32_t available;
    uint32_t texture_count;
    uint32_t wants_text_input;
    uint32_t quit_requested;
    uint32_t logical_width;
    uint32_t logical_height;
    uint32_t texture_revision;
    uint64_t frame_revision;
    int32_t text_x, text_y, text_width, text_height;
} dillen_gui_info;

typedef struct dillen_gui_batch {
    uint32_t texture_id; /* 0 is an untextured fill. */
    uint32_t first_vertex;
    uint32_t vertex_count;
    uint32_t flags; /* bit 0: scissor, bit 1: grayscale. */
    int32_t clip_x, clip_y, clip_width, clip_height;
    float additive[4];
    float grayscale_weights[3];
    uint32_t sampler; /* 0 texture default, 1 point wrap, 2 linear wrap. */
} dillen_gui_batch;

typedef struct dillen_gui_cover {
    int32_t x, y, width, height;
    uint32_t wheel_only;
} dillen_gui_cover;

typedef struct dillen_gui_frame {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t available;
    const float* vertices; /* x,y,u,v,r,g,b,a,textured: 9 floats per vertex. */
    const dillen_gui_batch* batches; /* Ordered triangles, straight alpha. */
    uint64_t vertex_count;
    uint32_t batch_count;
    uint32_t texture_count;
    uint64_t revision;
    const dillen_gui_cover* covers;
    uint32_t cover_count;
    uint32_t map_vertex_count;
} dillen_gui_frame;

typedef struct dillen_gui_texture {
    uint32_t struct_size;
    uint32_t texture_id;
    uint32_t width;
    uint32_t height;
    const uint8_t* rgba; /* Top row first, RGBA8. */
    uint64_t byte_count;
    uint64_t revision; /* Upload to GPU only when this changes. */
    uint32_t linear_filter;
    uint32_t reserved;
} dillen_gui_texture;

DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_open(dillen_map_handle handle);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_close(dillen_map_handle handle);
DILLEN_MAP_API const char* DILLEN_MAP_CALL dillen_gui_status(dillen_map_handle handle);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_get_info(dillen_map_handle handle, dillen_gui_info* output);
/* Apply desktop_view.tick_interval_source (milliseconds) and
 * tick_enabled_when to the existing begun/unpaused session. Advances at most
 * one tick per call, discards catch-up backlog, and resets time while disabled.
 * Without those declarations this succeeds without advancing the world. */
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_update(dillen_map_handle handle, double elapsed_seconds);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_draw(dillen_map_handle handle,
    uint32_t width, uint32_t height, dillen_gui_frame* output);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_get_texture(dillen_map_handle handle,
    uint32_t texture_id, dillen_gui_texture* output);

/* Call pointer for every ordered edge/motion, before forwarding unconsumed
 * input to the map. wheel uses notches. key uses the enum above; optional
 * declared_scancode is the desktop_view's existing USB/SDL scancode (0 means
 * no profile shortcut). Text and IME are separate from physical key events.
 * consumed is required; it is set even when a declared action fails. */
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_pointer(dillen_map_handle handle,
    int32_t x, int32_t y, uint32_t flags, double wheel, uint32_t* consumed);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_key_input(dillen_map_handle handle,
    uint32_t key, uint32_t flags, uint32_t declared_scancode, uint32_t* consumed);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_text_input(dillen_map_handle handle,
    const char* text, uint32_t* consumed);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_text_editing(dillen_map_handle handle,
    const char* text, uint32_t start_codepoint, uint32_t length_codepoints, uint32_t* consumed);

/* A released, unconsumed map click routes the actual dense->source->Entity
 * identity into the declared profile pick action. No action is synthesized
 * for content without a binding. Explicit action names use DesktopModel's
 * existing command/session router and its normal validation. */
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_secondary_pick(dillen_map_handle handle,
    uint32_t dense_index, uint32_t* consumed);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_secondary_pick_modified(dillen_map_handle handle,
    uint32_t dense_index, uint32_t modifiers, uint32_t* consumed);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_map_pick_modified(dillen_map_handle handle,
    uint32_t dense_index, int32_t x, int32_t y, uint32_t modifiers, uint32_t* consumed);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_map_pick(dillen_map_handle handle,
    uint32_t dense_index, int32_t x, int32_t y, uint32_t* consumed);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_gui_action(dillen_map_handle handle,
    const char* action);

#ifdef __cplusplus
}

#include <functional>

namespace dillen::map_host {
using TickDispatcher = std::function<void(std::function<void()>)>;
void UpdateFrame(dillen_map_handle handle, double elapsed, const TickDispatcher& dispatch);
void DrawProjected(dillen_map_handle handle, const presentation::MapCameraController& camera,
    uint32_t width, uint32_t height, dillen_gui_frame& output);
}
#endif
#endif
