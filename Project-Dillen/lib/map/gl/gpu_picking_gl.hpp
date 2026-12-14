#pragma once

#include <cstdint>
#include <string>

#include "gpu_picking.hpp"
#include "map_entity_index.hpp"

namespace dillen::presentation::gl {

// A renderer-independent GL 3.3 province-identity attachment.
//
// The OpenHOI3-derived renderer supplies a CURRENT GL context and draws
// its visible map into the framebuffer passed to AttachToFramebuffer().
// This object owns only:
//   - the immutable R16UI map raster (NEAREST, no mipmap),
//   - the R16UI colour output target for GPU picking,
//   - two PBOs for deferred hover readback.
//
// Its shader contract is exactly:
//   layout(location = 1) out uint oProvinceIndex;
// The host owns the framebuffer, viewport, depth, camera and draw sequence.
// 0 is reserved for "not a province". No projected position is used to
// synthesise province IDs; the shader must write the original raster index.
class GpuProvincePicking
{
public:
    static constexpr unsigned kDefaultColourAttachment = 1u;

    GpuProvincePicking();
    ~GpuProvincePicking();
    GpuProvincePicking(const GpuProvincePicking&) = delete;
    GpuProvincePicking& operator=(const GpuProvincePicking&) = delete;

    // Requires an active SDL OpenGL 3.3 core context on this thread.
    bool Open(const MapIndexRaster& raster, std::string& message);
    // Must run before destruction of that context.
    void Close() noexcept;
    bool IsOpen() const noexcept;

    bool Resize(std::uint32_t width, std::uint32_t height, std::string& message);

    // Attaches the owned R16UI output texture to a framebuffer owned by the
    // new renderer; it does not change colour/depth passes or draw buffers.
    // OpenHOI3-derived map shaders must write oProvinceIndex at this slot.
    bool AttachToFramebuffer(std::uint32_t framebuffer,
        unsigned colourAttachment = kDefaultColourAttachment) noexcept;

    std::uint32_t SourceIndexTexture() const noexcept;
    std::uint32_t OutputTexture() const noexcept;
    std::uint32_t Width() const noexcept;
    std::uint32_t Height() const noexcept;

    // Both read functions read from the framebuffer previously passed to
    // AttachToFramebuffer(). x/y are top-left window coordinates.
    std::uint16_t PickAt(std::uint32_t x, std::uint32_t y) noexcept;
    void RequestPick(std::uint32_t x, std::uint32_t y) noexcept;
    std::uint16_t LastPick() const noexcept;

    void SetEntityIndex(const MapEntityIndex* index) noexcept;
    kernel::EntityId PickEntityAt(std::uint32_t x, std::uint32_t y) noexcept;
    kernel::EntityId LastPickedEntity() const noexcept;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace dillen::presentation::gl
