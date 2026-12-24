#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "surface_state.hpp"
#include "surface_renderer.hpp"

namespace dillen::map_host {

class Reader {
public:
    explicit Reader(const std::filesystem::path& path);
    void Read(void* destination, std::size_t bytes);
    void Skip(std::size_t bytes);
    void End();
    int Int();
    std::uint32_t UInt();
    float Float();
    bool Bool();
    int Count(int limit = 1048576);
    std::string String();
    template<class Value> std::vector<Value> Array(int limit = 16777216)
    {
        const auto count = static_cast<std::size_t>(Count(limit));
        if (count > remaining_ / sizeof(Value)) throw std::runtime_error("Truncated graphics array");
        std::vector<Value> values(count);
        Read(values.data(), count * sizeof(Value));
        return values;
    }

private:
    std::ifstream input_;
    std::uint64_t remaining_;
};

struct MapVertex {
    std::array<float, 3> position{};
    std::array<float, 2> uv{}, uv2{};
    std::array<float, 4> color{1,1,1,1}, custom0{}, custom1{}, custom2{}, custom3{};
};

struct Slice {
    std::uint32_t bank{}, count{}, first{}, base{};
};

struct SliceInstance {
    Slice mesh;
    std::array<float, 4> tile{};
    std::array<float, 4> rect{};
    float shift{};
};

struct BatchRange {
    std::size_t first{}, count{};
};

struct TileTexture {
    std::uint32_t array{}, layer{};
    int width{}, height{};
};

class Device {
public:
    Device();
    ~Device();
    void Prepare(Reader& reader, int width, int height, std::span<const std::uint16_t> indices);
    Slice Mesh(Reader& reader);
    void RegisterVariants(Slice mesh, std::span<const std::int32_t> cells, std::size_t cellCount);
    void ApplyVariants(std::span<const std::uint8_t> previous, std::span<const std::uint8_t> next);
    void Seal();
    TileTexture Tile(int index) const;
    void Begin(const SurfaceView& view, float time, int width, int height);
    void Present();
    std::uint32_t Pick(int pixelX, int pixelY);
    void QueueHover(int pixelX, int pixelY, std::uint64_t revision);
    std::optional<HoverResult> PollHover();
    void Use(std::string_view file, std::string_view technique, int pass = 0, int layer = 0);
    void Set(std::string_view fxName, float value);
    void Set(std::string_view fxName, std::span<const float> value);
    void Texture(std::string_view fxName, std::string_view path);
    void BindTile(std::uint32_t texture);
    void Update(std::string_view path, int width, int height, std::span<const std::uint8_t> pixels);
    void UpdatePixel(std::string_view path, std::uint32_t index, std::span<const std::uint8_t> pixels);
    void BeginVisibility();
    BatchRange Stage(std::span<const SliceInstance> instances);
    void UploadVisibility();
    void Batch(BatchRange range);
    void Dynamic(std::span<const MapVertex> vertices, std::span<const std::uint32_t> indices);
    std::pair<int, int> Dimensions(std::string_view path) const;
    std::size_t DrawCalls() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};

}
