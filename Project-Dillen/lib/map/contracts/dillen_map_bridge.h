#ifndef DILLEN_MAP_BRIDGE_H
#define DILLEN_MAP_BRIDGE_H

#include <stdint.h>

#if defined(_WIN32)
# define DILLEN_MAP_API
# define DILLEN_MAP_CALL __cdecl
#else
# define DILLEN_MAP_API __attribute__((visibility("default")))
# define DILLEN_MAP_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Version 1, naturally aligned C PODs (no packing directives), UTF-8 paths.
 * One owner thread per handle; do not call it concurrently. Buffers/strings
 * are borrowed until the next mutating call or destroy. Copy before calling
 * another function that changes the handle. No C++ exception crosses this ABI.
 * Status: 1 = success, 0 = failure; read dillen_map_error after failure.
 * Initialize every output structure's struct_size before calling.
 */
typedef void* dillen_map_handle;

enum dillen_map_buffer_kind {
    DILLEN_MAP_PROVINCE_INDICES = 1,
    DILLEN_MAP_SOURCE_IDS = 2,
    DILLEN_MAP_ENTITY_IDS = 3,
    DILLEN_MAP_PALETTE = 4,
    DILLEN_MAP_PATTERN_PALETTE = 5,
    DILLEN_MAP_BOUNDARY_GROUPS = 6,
    DILLEN_MAP_VISIBILITY = 7,
    DILLEN_MAP_OVERLAY_LINKS = 8,
    DILLEN_MAP_OVERLAY_PATHS = 9,
    DILLEN_MAP_BYTE_RESOURCE = 10,
    DILLEN_MAP_TEXTURE_RESOURCE = 11,
    DILLEN_MAP_RAW_RESOURCE = 12
};

typedef struct dillen_map_info {
    uint32_t struct_size;
    uint32_t abi_version;
    uint32_t width;
    uint32_t height;
    uint32_t province_count; /* Largest dense index; buffers also contain 0. */
    uint32_t resource_count;
    uint32_t mode_count;
    uint32_t selected_dense;
    uint32_t prepared;
    uint32_t world_selected;
    uint32_t begun;
    uint32_t paused;
    uint64_t publication;
    uint64_t state_revision;
} dillen_map_info;

typedef struct dillen_map_buffer {
    uint32_t struct_size;
    uint32_t element_size;
    const void* data;
    uint64_t element_count;
    uint64_t byte_count;
    uint32_t width;
    uint32_t height;
    uint32_t layers;
    uint32_t reserved;
} dillen_map_buffer;

typedef struct dillen_map_camera_state {
    uint32_t struct_size;
    uint32_t abi_version;
    double look_at_u;
    double look_at_v;
    double distance;
    double bend;
    double orientation_v;
    double map_aspect;
    double map_offset;
    double latitude_degrees;
    double polar_padding;
    uint32_t orientation_locked;
    uint32_t mode; /* 0 globe, 1 transition, 2 flat. */
    double view_row_major[16]; /* RH camera in camera-centred grid space. */
    float gl_view_projection_column_major[16]; /* GL clip convention. */
} dillen_map_camera_state;

typedef struct dillen_map_pick_result {
    uint32_t struct_size;
    uint32_t dense_index;
    uint32_t source_id;
    uint32_t resolved;
    uint64_t entity_id;
    double centroid_u;
    double centroid_v;
} dillen_map_pick_result;

DILLEN_MAP_API uint32_t DILLEN_MAP_CALL dillen_map_abi_version(void);
DILLEN_MAP_API dillen_map_handle DILLEN_MAP_CALL dillen_map_create(void);
DILLEN_MAP_API void DILLEN_MAP_CALL dillen_map_destroy(dillen_map_handle handle);
DILLEN_MAP_API const char* DILLEN_MAP_CALL dillen_map_error(dillen_map_handle handle);


DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_prepare(dillen_map_handle handle,
    const char* session_path, const char* content_root);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_prepare_at(dillen_map_handle handle,
    const char* session_path, const char* content_root, int32_t year, int32_t month, int32_t day);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_export_session(dillen_map_handle handle,
    const char* session_path, const char* content_root, const char* directory);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_export_inputs(dillen_map_handle handle, const char* directory);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_set_icon_anchors(dillen_map_handle handle,
    const char* key, const uint32_t* indices, const double* coordinates, uint32_t count);
DILLEN_MAP_API const char* DILLEN_MAP_CALL dillen_map_graphical_mode(dillen_map_handle handle);
DILLEN_MAP_API const char* DILLEN_MAP_CALL dillen_map_digest(dillen_map_handle handle);
DILLEN_MAP_API const char* DILLEN_MAP_CALL dillen_map_current_mode(dillen_map_handle handle);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_select(dillen_map_handle handle,
    int32_t year, int32_t month, int32_t day);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_begin(dillen_map_handle handle);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_set_paused(dillen_map_handle handle, uint32_t paused);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_advance(dillen_map_handle handle,
    uint64_t ticks, uint64_t* completed);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_refresh(dillen_map_handle handle,
    const char* mode_id); /* null/empty keeps the current or declared mode. */
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_get_info(dillen_map_handle handle, dillen_map_info* output);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_layer_versions(dillen_map_handle handle,
    uint64_t* palette, uint64_t* groups, uint64_t* mode);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_overlay_state(dillen_map_handle handle,
    uint64_t* selection, uint64_t* links);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_overlay_details(dillen_map_handle handle,
    uint64_t* paths, uint64_t* selection_revision, uint32_t* count,
    int32_t* left, int32_t* top, int32_t* width, int32_t* height);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_cancel_gesture(dillen_map_handle handle);
DILLEN_MAP_API const char* DILLEN_MAP_CALL dillen_map_metadata_json(dillen_map_handle handle);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_get_buffer(dillen_map_handle handle,
    uint32_t kind, uint32_t resource_index, dillen_map_buffer* output);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_release_resource(dillen_map_handle handle, uint32_t resource_index);

/* Camera-only configuration supports a rendering harness without a world.
 * It is rejected after prepare; it never creates fake simulation identity.
 */
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_camera_configure(dillen_map_handle handle,
    uint32_t width, uint32_t height);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_camera_reset(dillen_map_handle handle,
    double u, double v, double distance, double bend);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_camera_drag(dillen_map_handle handle, double dx, double dy);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_camera_zoom(dillen_map_handle handle,
    double notches, uint32_t anchor_dense);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_camera_pan(dillen_map_handle handle, double du, double dv);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_camera_bend(dillen_map_handle handle,
    double value, uint32_t relative);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_get_camera(dillen_map_handle handle,
    uint32_t viewport_width, uint32_t viewport_height, dillen_map_camera_state* output);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_project(dillen_map_handle handle,
    double grid_u, double grid_v, double bend, double* position_xyz, double* normal_xyz);
DILLEN_MAP_API int32_t DILLEN_MAP_CALL dillen_map_pick(dillen_map_handle handle,
    uint32_t dense_index, uint32_t select, dillen_map_pick_result* output);

#ifdef __cplusplus
}

#include <memory>
#include <vector>

namespace dillen::presentation {
class MapCameraController;
class ProvinceCentroids;
}

namespace dillen::map_host {
struct MapLayerVersions
{
    uint64_t palette, visibility, groups, mode, tick;
    std::shared_ptr<const std::vector<uint8_t>> treeVariants;
    bool hoverEnabled;
};
void PublishMapHover(dillen_map_handle handle, uint32_t dense);
uint32_t ResolveSecondaryTarget(dillen_map_handle handle, uint32_t dense, int pixelX, int pixelY);
MapLayerVersions ReadLayerVersions(dillen_map_handle handle);
presentation::MapCameraController ReadCamera(dillen_map_handle handle);
presentation::ProvinceCentroids ReadAnchors(dillen_map_handle handle);
dillen_map_camera_state ProjectCamera(const presentation::MapCameraController& controller,
    uint32_t width, uint32_t height);
}
#endif
#endif
