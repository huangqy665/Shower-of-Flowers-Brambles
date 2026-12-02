#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "map_boundary_groups.hpp"
#include "dds_image.hpp"
#include "map_byte_raster.hpp"
#include "map_camera_controller.hpp"
#include "map_entity_index.hpp"
#include "map_index_raster.hpp"
#include "map_mode.hpp"
#include "map_renderer.hpp"
#include "presentation_asset.hpp"
#include "presentation_view.hpp"
#include "province_centroids.hpp"
#include "standalone_session.hpp"

namespace dillen::apps {

struct NativeMapScreenPoint
{
    double pixelX = 0.0;
    double pixelY = 0.0;
    double viewDepth = 0.0;
};

class NativeMapView
{
public:
    void Bind(const host::StandaloneSession& session)
    {
        std::map<std::string, presentation_contract::PresentationAsset> assets;
        std::vector<presentation_contract::PresentationAsset> fingerprintAssets;
        const auto collect = [&](const char* kind) {
            for (const auto& asset : session.PresentationAssets())
            {
                if (asset.kind != kind) continue;
                if (!assets.emplace(kind, asset).second)
                    Fail("ambiguous asset kind: " + std::string(kind));
                if (!asset.assetPath.empty())
                {
                    const auto payload = std::filesystem::path(asset.source.physicalDirectory) / asset.assetPath;
                    std::error_code error;
                    if (!std::filesystem::is_regular_file(payload, error))
                        FailAsset(asset, "payload unavailable: " + payload.string()
                            + (error ? ": " + error.message() : std::string{}));
                }
                fingerprintAssets.push_back(asset);
            }
        };
        collect("map_index_raster");
        collect("map_province_ids");
        collect("map_mode_set");
        collect("map_boundary_groups");
        collect("map_pattern_mask");
        for (const auto* kind : byteKinds_) collect(kind);
        for (const auto* kind : textureKinds_) collect(kind);
        for (const auto* kind : {"map_index_raster", "map_province_ids", "map_mode_set"})
            if (assets.find(kind) == assets.end()) Fail("required asset missing: " + std::string(kind));

        const auto fingerprint = presentation_contract::ComputePresentationFingerprint(std::move(fingerprintAssets));
        const bool changed = raster_.indices.empty() || fingerprint != assetFingerprint_;
        if (changed && IsOpen()) Fail("map assets changed; close the map window before rebinding");
        if (!changed && bound_ && IsOpen() && catalog_ == &session.Catalog())
        {
            selected_ = {};
            Refresh(session, true);
            return;
        }

        bound_ = false;
        assets_ = std::move(assets);
        diagnostics_.clear();
        for (const auto* kind : byteKinds_) DiagnoseMissing(kind);
        for (const auto* kind : textureKinds_) DiagnoseMissing(kind);
        DiagnoseMissing("map_boundary_groups");
        if (changed)
        {
            materialsPrepared_ = false;
            byteRasters_.clear();
            textures_.clear();
            raster_ = presentation::LoadMapIndexRaster(Asset("map_index_raster"));
            if (!raster_) FailAsset(Asset("map_index_raster"), raster_.message);
            if (!centroids_.Build(raster_)) Fail("map centroids unavailable");
            patternMask_ = {};
            patternPeriod_ = 0;
            if (const auto* mask = FindAsset("map_pattern_mask"))
            {
                const auto value = mask->properties.find("period_texels");
                if (value == mask->properties.end()) FailAsset(*mask, "missing period_texels");
                const auto& period = value->second;
                const auto number = std::from_chars(period.data(), period.data() + period.size(), patternPeriod_);
                if (number.ec != std::errc{} || number.ptr != period.data() + period.size() || !patternPeriod_)
                    FailAsset(*mask, "period_texels must be positive");
                patternMask_ = presentation::LoadDds((std::filesystem::path(mask->source.physicalDirectory) / mask->assetPath).string());
                if (!patternMask_) FailAsset(*mask, patternMask_.message);
            }
            controller_ = std::make_unique<presentation::MapCameraController>(
                presentation::MapProjection{raster_.width, raster_.height});
            controller_->Limits().nearDistance = 0.07;
            regionGroups_.clear();
            if (const auto* asset = FindAsset("map_boundary_groups"))
            {
                const auto groups = presentation::LoadMapBoundaryGroups(*asset);
                if (!groups) FailAsset(*asset, groups.message);
                if (groups.provinceCount != raster_.provinceCount
                    || groups.groupsByProvinceIndex.size() != static_cast<std::size_t>(raster_.provinceCount) + 1u)
                    FailAsset(*asset, "province_count does not match the map raster");
                regionGroups_ = groups.groupsByProvinceIndex;
            }
        }

        std::string message;
        if (index_.Bind(session.Catalog(), Asset("map_province_ids"), message)
            != presentation::MapEntityIndexStatus::Ok)
            FailAsset(Asset("map_province_ids"), message);
        if (index_.Count() != raster_.provinceCount)
            Fail("province id table and index raster have different province counts");
        const auto previousMode = modes_.Count() > mode_ ? modes_.Mode(mode_).id : std::string{};
        if (modes_.Bind(session.Catalog(), Asset("map_mode_set"), message)
            != presentation::MapModeStatus::Ok)
            FailAsset(Asset("map_mode_set"), message);
        mode_ = modes_.Find(previousMode);
        if (mode_ == modes_.Count()) mode_ = 0;
        BindBoundaryRelation(session.Catalog());
        if (!IsOpen()) PrepareMaterials();

        assetFingerprint_ = fingerprint;
        selected_ = {};
        catalog_ = &session.Catalog();
        view_.Reset();
        bound_ = true;
        try
        {
            Refresh(session, true);
            if (changed || !IsOpen()) ResetCamera();
        }
        catch (...)
        {
            bound_ = false;
            throw;
        }
        if (IsOpen())
        {
            UploadPolarColour();
            renderer_.SetSelection(0);
        }
    }

    void Refresh(const host::StandaloneSession& session, bool force = false)
    {
        RequireBound();
        if (catalog_ != &session.Catalog()) Fail("a different session requires Bind before Refresh");
        const auto& snapshot = session.Runtime().Query();
        if (!force && view_.IsBound()
            && view_.Stamp().publication == snapshot.Stamp().publication)
        {
            if (view_.Stamp().revision != snapshot.Stamp().revision || view_.Stamp().tick != snapshot.Stamp().tick)
                Fail("session publication changed identity; use Bind or a forced Refresh after reload");
            return;
        }
        const bool indexChanged = force || !view_.IsBound()
            || &view_.World().Entities().All() != &snapshot.Entities().All()
            || &view_.World().Components().All() != &snapshot.Components().All();
        const bool relationsChanged = indexChanged || !view_.IsBound()
            || &view_.World().Relations().All() != &snapshot.Relations().All();
        presentation::PresentationView nextView = view_;
        if (force) nextView.Reset();
        if (!nextView.Advance(std::make_shared<const runtime::WorldQuerySnapshot>(snapshot)))
            Fail("snapshot is unpublished or older than the current map; use forced Refresh after reload");
        std::optional<presentation::MapEntityIndex> nextIndex;
        if (indexChanged)
        {
            nextIndex.emplace(index_);
            if (nextIndex->Resolve(nextView) != presentation::MapEntityIndexStatus::Ok)
                Fail("province index failed to resolve against the authoritative snapshot");
        }
        const auto& resolvedIndex = nextIndex ? *nextIndex : index_;
        auto nextModes = modes_;
        if (nextModes.Refresh(nextView, resolvedIndex, mode_) != presentation::MapModeStatus::Ok)
            Fail("map mode failed to resolve: " + modes_.Mode(mode_).id);
        auto nextGroups = relationsChanged ? BuildBoundaryGroups(nextView, resolvedIndex) : countryGroups_;
        if (nextIndex) index_ = std::move(*nextIndex);
        modes_ = std::move(nextModes);
        countryGroups_ = std::move(nextGroups);
        view_ = std::move(nextView);
        if (selected_ && (!view_.World().Entities().Find(selected_) || !index_.IndexFor(selected_))) selected_ = {};
        if (IsOpen())
        {
            UploadProjection();
            renderer_.SetSelection(static_cast<std::uint16_t>(index_.IndexFor(selected_)));
        }
    }

    SDL_Window* OpenWindow(const std::string& title = "Project Dillen -- Native Map", bool visible = true)
    {
        presentation::gl::MapRendererOptions options;
        options.title = title;
        options.visible = visible;
        options.windowWidth = 1600;
        options.windowHeight = 900;
        return OpenWindow(options);
    }

    SDL_Window* OpenWindow(const presentation::gl::MapRendererOptions& options)
    {
        RequireBound();
        if (IsOpen())
        {
            SDL_SetWindowTitle(window_, options.title.c_str());
            return window_;
        }
        PrepareMaterials();
        std::string message;
        if (renderer_.Open(options, raster_, message) != presentation::gl::MapRendererStatus::Ok)
        {
            renderer_.Close();
            Fail("could not open map window: " + message);
        }
        window_ = SDL_GL_GetCurrentWindow();
        if (window_ == nullptr)
        {
            Close();
            Fail("map renderer opened without a current SDL window");
        }
        try
        {
            renderer_.SetEntityIndex(&index_);
            UploadMaterials();
            UploadPolarColour();
            renderer_.SetTerrainMix(terrainMix_);
            UploadProjection();
            renderer_.SetSelection(static_cast<std::uint16_t>(index_.IndexFor(selected_)));
            SDL_GetWindowSizeInPixels(window_, &width_, &height_);
        }
        catch (...)
        {
            Close();
            throw;
        }
        byteRasters_.clear();
        textures_.clear();
        materialsPrepared_ = false;
        return window_;
    }

    void Draw(int width, int height)
    {
        RequireBound();
        if (!IsOpen()) Fail("Draw requires an open map window");
        width_ = width;
        height_ = height;
        frameDrawn_ = false;
        if (width <= 0 || height <= 0) return;
        renderer_.Resize(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
        renderer_.Draw({raster_.width, raster_.height}, controller_->Camera());
        drawnCamera_ = controller_->Camera();
        frameDrawn_ = true;
    }

    bool IsOpen() const { return renderer_.IsOpen(); }
    const presentation::MapCamera& Camera() const { RequireBound(); return controller_->Camera(); }
    presentation::MapCameraMode CameraMode() const { RequireBound(); return controller_->Mode(); }
    bool CheckBoundaryWrap(std::string& message)
    {
        RequireBound();
        return renderer_.CheckBoundaryWrap(Camera(), controller_->Limits().nearDistance, message);
    }
    bool ProjectPoint(double mapU, double mapV, NativeMapScreenPoint& screen) const
    {
        screen = {};
        if (!bound_ || !IsOpen() || !frameDrawn_ || width_ <= 0 || height_ <= 0
            || !std::isfinite(mapU) || !std::isfinite(mapV) || mapV < 0.0 || mapV > 1.0) return false;
        const presentation::MapProjection projection{raster_.width, raster_.height};
        const auto camera = presentation::CameraInGridSpace(drawnCamera_);
        const auto view = presentation::BuildMapViewMatrix(projection, camera);
        const double offset = drawnCamera_.lookAtU - 0.5;
        const float mapOffset = static_cast<float>(offset - std::floor(offset));
        double gridU = mapU - std::floor(mapU) - mapOffset;
        gridU -= std::floor(gridU);
        const auto point = presentation::ProjectMapPoint(projection, gridU, mapV, camera.bend);
        const auto normal = presentation::MapNormal(projection, gridU, mapV, camera.bend);
        const auto position = presentation::TransformMapPoint(view, point);
        const presentation::MapPoint viewNormal{
            view[0] * normal.x + view[1] * normal.y + view[2] * normal.z,
            view[4] * normal.x + view[5] * normal.y + view[6] * normal.z,
            view[8] * normal.x + view[9] * normal.y + view[10] * normal.z
        };
        if (viewNormal.x * position.x + viewNormal.y * position.y + viewNormal.z * position.z >= 0.0)
            return false;
        const double depth = -position.z;
        constexpr double nearPlane = 0.01;
        constexpr double farPlane = 100.0;
        constexpr double verticalFov = 45.0 * 3.14159265358979323846 / 180.0;
        if (!std::isfinite(depth) || depth < nearPlane || depth > farPlane) return false;
        const double focal = 1.0 / std::tan(verticalFov * 0.5);
        const double aspect = static_cast<double>(width_) / height_;
        const double horizontal = position.x * focal / (aspect * depth);
        const double vertical = position.y * focal / depth;
        if (!std::isfinite(horizontal) || !std::isfinite(vertical)
            || horizontal < -1.0 || horizontal >= 1.0 || vertical <= -1.0 || vertical > 1.0) return false;
        screen = {(horizontal + 1.0) * 0.5 * width_, (1.0 - vertical) * 0.5 * height_, depth};
        return true;
    }
    bool ProjectEntity(kernel::EntityId province, NativeMapScreenPoint& screen) const
    {
        screen = {};
        double mapU = 0.0, mapV = 0.0;
        return bound_ && centroids_.Find(index_.IndexFor(province), mapU, mapV) && ProjectPoint(mapU, mapV, screen);
    }
    bool CenterOnEntity(kernel::EntityId province)
    {
        if (!bound_ || !IsOpen() || !province) return false;
        auto camera = controller_->Camera();
        if (!centroids_.Find(index_.IndexFor(province), camera.lookAtU, camera.lookAtV)) return false;
        controller_->Reset(camera);
        frameDrawn_ = false;
        return true;
    }
    void ResetCamera()
    {
        RequireBound();
        presentation::MapCamera camera;
        camera.lookAtU = 0.5;
        camera.lookAtV = 0.5;
        camera.distance = controller_->Limits().farDistance;
        camera.bend = 1.0;
        controller_->Reset(camera);
        frameDrawn_ = false;
    }
    void Drag(double horizontal, double vertical) { RequireBound(); controller_->Drag(horizontal, vertical); }
    void Zoom(double notches, int mouseX, int mouseY)
    {
        RequireBound();
        double anchorU = 0.0, anchorV = 0.0;
        const bool anchored = centroids_.Find(Pick(mouseX, mouseY), anchorU, anchorV);
        controller_->Zoom(notches, anchored, anchorU, anchorV);
    }
    void SetInputExtent(int width, int height)
    {
        if (width <= 0 || height <= 0) Fail("input extent must have positive dimensions");
        inputWidth_ = width;
        inputHeight_ = height;
    }
    std::uint16_t Pick(int mouseX, int mouseY)
    {
        if (!IsOpen() || width_ <= 0 || height_ <= 0 || mouseX < 0 || mouseY < 0) return 0;
        int inputWidth = inputWidth_, inputHeight = inputHeight_;
        if (inputWidth == 0 || inputHeight == 0)
            if (!SDL_GetWindowSize(window_, &inputWidth, &inputHeight)) return 0;
        if (inputWidth <= 0 || inputHeight <= 0 || mouseX >= inputWidth || mouseY >= inputHeight) return 0;
        return renderer_.PickAt(
            static_cast<std::uint32_t>(static_cast<std::int64_t>(mouseX) * width_ / inputWidth),
            static_cast<std::uint32_t>(static_cast<std::int64_t>(mouseY) * height_ / inputHeight));
    }
    std::string Select(int mouseX, int mouseY)
    {
        const auto picked = Pick(mouseX, mouseY);
        selected_ = index_.EntityFor(picked);
        if (IsOpen()) renderer_.SetSelection(picked);
        return "Map source_id=" + std::to_string(index_.SourceIdFor(picked))
            + " | entity=" + std::to_string(selected_.value)
            + " | revision=" + std::to_string(view_.Stamp().revision);
    }
    kernel::EntityId SelectedEntity() const { return selected_; }
    kernel::EntityId EntityForIndex(std::uint32_t index) const { return index_.EntityFor(index); }
    bool SelectEntity(kernel::EntityId entity)
    {
        const auto index = index_.IndexFor(entity);
        if (!index) return false;
        selected_ = entity;
        if (IsOpen()) renderer_.SetSelection(static_cast<std::uint16_t>(index));
        return true;
    }
    runtime::WorldQueryStamp Stamp() const { return view_.Stamp(); }
    const presentation::PresentationView& View() const { return view_; }
    std::uint32_t Resolved() const { return index_.Resolved(); }
    const std::vector<std::uint32_t>& Palette() const { return modes_.Palette(); }
    const std::vector<std::uint32_t>& PatternPalette() const { return modes_.PatternPalette(); }
    std::size_t ModeCount() const { return modes_.Count(); }
    const presentation::CompiledMapMode& Mode(std::size_t index) const
    {
        if (index >= modes_.Count()) Fail("map mode index out of range");
        return modes_.Mode(index);
    }
    std::size_t ActiveMode() const { return mode_; }
    void SetMode(std::size_t index)
    {
        RequireBound();
        if (index >= modes_.Count()) Fail("map mode index out of range");
        if (index == mode_) return;
        if (modes_.Refresh(view_, index_, index) != presentation::MapModeStatus::Ok)
            Fail("map mode failed to resolve: " + modes_.Mode(index).id);
        mode_ = index;
        if (IsOpen()) UploadProjection();
    }
    void SetMode(const std::string& id)
    {
        RequireBound();
        const auto index = modes_.Find(id);
        if (index == modes_.Count()) Fail("map mode is not declared: " + id);
        SetMode(index);
    }
    void SetTerrainMix(float mix)
    {
        if (!std::isfinite(mix) || mix < 0.0f || mix > 1.0f) Fail("terrain mix must be within [0, 1]");
        terrainMix_ = mix;
        if (IsOpen()) renderer_.SetTerrainMix(mix);
    }
    float TerrainMix() const { return terrainMix_; }
    const std::vector<std::string>& Diagnostics() const { return diagnostics_; }
    void Close()
    {
        renderer_.Close();
        window_ = nullptr;
        frameDrawn_ = false;
        uploadedPalette_.clear();
        uploadedPattern_.clear();
        uploadedCountryGroups_.clear();
    }

private:
    using AssetType = presentation_contract::PresentationAsset;
    using Renderer = presentation::gl::MapRenderer;
    using TextureSetter = void (Renderer::*)(const std::vector<std::uint8_t>&, std::uint32_t, std::uint32_t);

    inline static constexpr const char* byteKinds_[] = {
        "map_terrain_raster", "map_terrain_raw", "map_water_raster",
        "map_land_coverage_raster", "map_river_width_raster"
    };
    inline static constexpr const char* textureKinds_[] = {
        "map_border_atlas", "map_river_body_texture", "map_river_movement_texture",
        "map_detail_texture", "map_detail_alpha", "map_colormap", "map_colormap_close",
        "map_colormap_near", "map_political_relief", "map_colormap_water",
        "map_ocean_texture", "map_water_blur", "map_base_texture", "map_grain_noise",
        "map_sea_normal", "map_shimmer_noise", "map_overlay_tile"
    };

    [[noreturn]] static void Fail(const std::string& message)
    {
        throw std::runtime_error("NativeMapView: " + message);
    }
    [[noreturn]] static void FailAsset(const AssetType& asset, const std::string& message)
    {
        Fail(asset.kind + " '" + asset.canonicalName + "' [" + asset.source.virtualPath
            + "; payload=" + asset.assetPath + "]: " + message);
    }
    void RequireBound() const { if (!bound_) Fail("Bind a ready authoritative session first"); }
    const AssetType* FindAsset(const std::string& kind) const
    {
        const auto found = assets_.find(kind);
        return found == assets_.end() ? nullptr : &found->second;
    }
    const AssetType& Asset(const std::string& kind) const
    {
        const auto* asset = FindAsset(kind);
        if (!asset) Fail("required asset missing: " + kind);
        return *asset;
    }
    void DiagnoseMissing(const std::string& kind)
    {
        if (!FindAsset(kind)) diagnostics_.push_back("NativeMapView: layer not declared: " + kind);
    }
    void PrepareMaterials()
    {
        if (materialsPrepared_) return;
        byteRasters_.clear();
        textures_.clear();
        for (const auto* kind : byteKinds_)
        {
            const auto* asset = FindAsset(kind);
            if (!asset) continue;
            auto layer = presentation::LoadMapByteRaster(*asset);
            if (!layer) FailAsset(*asset, layer.message);
            if (layer.width != raster_.width || layer.height != raster_.height)
                FailAsset(*asset, "dimensions do not match the province raster");
            if (asset->kind == "map_terrain_raster" && (layer.categories.empty() || layer.categories.size() > 32u))
                FailAsset(*asset, "terrain palette must contain 1..32 categories");
            byteRasters_.emplace(kind, std::move(layer));
        }
        for (const auto* kind : textureKinds_)
        {
            const auto* asset = FindAsset(kind);
            if (!asset) continue;
            auto texture = presentation::LoadMapTexture(*asset);
            if (!texture) FailAsset(*asset, texture.message);
            if (asset->kind != "map_colormap_near" && (texture.gridColumns != 0u || texture.gridRows != 0u))
                FailAsset(*asset, "only the near colormap accepts texture array layers");
            if (asset->kind == "map_border_atlas"
                && (texture.cellsPerRow <= 17u || texture.cellsPerColumn <= 1u
                    || texture.width % texture.cellsPerRow != 0u || texture.height % texture.cellsPerColumn != 0u))
                FailAsset(*asset, "border atlas cannot address the existing province/region/country cells");
            if (asset->kind == "map_detail_texture"
                && (texture.cellsPerSide == 0u || texture.width % texture.cellsPerSide != 0u
                    || texture.height % texture.cellsPerSide != 0u))
                FailAsset(*asset, "detail atlas has invalid cell dimensions");
            if (asset->kind == "map_colormap_near"
                && (texture.width != texture.height || texture.gridColumns == 0u || texture.gridRows == 0u
                    || texture.nativeWidth == 0u || texture.nativeHeight == 0u
                    || texture.nativeWidth > static_cast<std::uint64_t>(texture.width) * texture.gridColumns
                    || texture.nativeHeight > static_cast<std::uint64_t>(texture.height) * texture.gridRows))
                FailAsset(*asset, "near colormap tiles do not cover the declared native dimensions");
            textures_.emplace(kind, std::move(texture));
        }
        materialsPrepared_ = true;
    }

    void BindBoundaryRelation(const kernel::FrozenRuntimeCatalog& catalog)
    {
        boundaryRelation_ = {};
        boundaryDirection_ = kernel::AlgorithmRelationDirection::Incoming;
        const auto& asset = Asset("map_mode_set");
        const auto relation = asset.properties.find("ownership_relation");
        if (relation != asset.properties.end())
        {
            const auto version = asset.properties.find("ownership_relation_version");
            if (version == asset.properties.end() || relation->second.empty())
                FailAsset(asset, "ownership relation requires a name and explicit schema version");
            std::uint32_t schemaVersion = 0;
            const auto& text = version->second;
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), schemaVersion);
            if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || schemaVersion == 0)
                FailAsset(asset, "invalid ownership_relation_version");
            boundaryRelation_ = kernel::StableRelationTypeId(relation->second);
            if (!catalog.FindRelationLayout(boundaryRelation_, schemaVersion))
                FailAsset(asset, "ownership relation is not frozen in the session catalog");
            return;
        }
        for (std::size_t index = 0; index < modes_.Count(); ++index)
        {
            const auto& query = modes_.Mode(index).query;
            const auto& path = query.entityPath;
            if (!query.scopes.empty() || query.expression
                || path.root != kernel::AlgorithmReadRoot::SubjectEntity || !path.traverseRelation) continue;
            boundaryRelation_ = path.relationType;
            boundaryDirection_ = path.direction;
            return;
        }
        diagnostics_.push_back("NativeMapView: no declared ownership relation or single-hop partition; country boundary disabled");
    }

    std::vector<std::uint16_t> BuildBoundaryGroups(
        const presentation::PresentationView& view,
        const presentation::MapEntityIndex& entities
    ) const
    {
        std::vector<std::uint16_t> groups(static_cast<std::size_t>(raster_.provinceCount) + 1u, 0u);
        std::map<kernel::EntityId, std::uint16_t> groupByEntity;
        const auto& snapshot = view.World();
        if (boundaryRelation_)
        {
            for (std::uint32_t index = 1; index <= raster_.provinceCount; ++index)
            {
                const auto subject = entities.EntityFor(index);
                if (!subject) continue;
                const auto& links = boundaryDirection_ == kernel::AlgorithmRelationDirection::Incoming
                    ? snapshot.Relations().Incoming(boundaryRelation_, subject)
                    : snapshot.Relations().Outgoing(boundaryRelation_, subject);
                if (links.empty()) continue;
                if (links.size() != 1u)
                    Fail("ambiguous boundary owner for province source_id=" + std::to_string(entities.SourceIdFor(index)));
                const auto* relation = snapshot.Relations().Find(links.front());
                if (!relation) Fail("boundary relation disappeared from the published snapshot");
                const auto owner = boundaryDirection_ == kernel::AlgorithmRelationDirection::Incoming
                    ? relation->source : relation->target;
                if (!snapshot.Entities().Find(owner)) Fail("boundary relation points to a missing entity");
                auto found = groupByEntity.find(owner);
                if (found == groupByEntity.end())
                {
                    if (groupByEntity.size() >= std::numeric_limits<std::uint16_t>::max())
                        Fail("boundary group count exceeds the renderer index range");
                    found = groupByEntity.emplace(owner, static_cast<std::uint16_t>(groupByEntity.size() + 1u)).first;
                }
                groups[index] = found->second;
            }
        }
        return groups;
    }

    template<typename Apply>
    void WithRaster(const char* kind, Apply apply)
    {
        const auto found = byteRasters_.find(kind);
        if (found != byteRasters_.end()) apply(found->second);
    }
    template<typename Apply>
    void WithTexture(const char* kind, Apply apply)
    {
        const auto found = textures_.find(kind);
        if (found != textures_.end()) apply(found->second);
    }
    void UploadTexture(const char* kind, TextureSetter setter)
    {
        WithTexture(kind, [&](const auto& texture) {
            (renderer_.*setter)(texture.rgba, texture.width, texture.height);
        });
    }
    void UploadMaterials()
    {
        using presentation::gl::MapLineKind;
        if (!regionGroups_.empty()) renderer_.SetRegionBoundaryGroups(regionGroups_);
        renderer_.SetMapLineStyle(MapLineKind::ProvinceBoundary, 0.012f, 0.015f, 0.018f, 1.0f, 0.75f);
        renderer_.SetMapLineStyle(MapLineKind::RegionBoundary, 0.004f, 0.005f, 0.007f, 1.0f, 0.86f);
        renderer_.SetMapLineStyle(MapLineKind::CountryBoundary, 0.75f, 0.04f, 0.03f, 1.0f, 1.0f);
        renderer_.SetMapLineOutlineStyle(MapLineKind::CountryBoundary, 0.10f, 0.01f, 0.01f, 0.0f, 0.0f);
        WithTexture("map_border_atlas", [&](const auto& texture) {
            renderer_.SetMapLineTextureAtlas(texture.rgba, texture.width, texture.height,
                texture.cellsPerRow, texture.cellsPerColumn);
            renderer_.SetMapLineTextureSampling(8.0f / 255.0f, 0.25f,
                0.016f / 32.0f, 0.02f, 0.768f / 32.0f, 0.21f, 2.0f);
            renderer_.SetMapLineTextureStyle(MapLineKind::ProvinceBoundary, 1u, 0u, 0.0f, 1.0f);
            renderer_.SetMapLineTextureStyle(MapLineKind::RegionBoundary, 17u, 0u, 0.0f, 1.0f);
            renderer_.SetMapLineTextureStyle(MapLineKind::CountryBoundary, 1u, 1u, 1.0f, 1.0f);
        });
        UploadTexture("map_river_body_texture", &Renderer::SetRiverTexture);
        UploadTexture("map_river_movement_texture", &Renderer::SetRiverMovementTexture);
        WithRaster("map_terrain_raster", [&](const auto& terrain) {
            std::vector<std::uint32_t> colours;
            for (const auto& category : terrain.categories) colours.push_back(category.colour);
            renderer_.SetTerrainRaster(terrain.values, terrain.width, terrain.height, colours);
            for (std::uint32_t index = 0; index < terrain.categories.size(); ++index)
            {
                if (!terrain.categories[index].isWater) continue;
                renderer_.SetTerrainWaterCategory(index);
                break;
            }
        });
        WithRaster("map_terrain_raw", [&](const auto& layer) {
            renderer_.SetTerrainRaw(layer.values, layer.width, layer.height);
        });
        WithTexture("map_detail_texture", [&](const auto& texture) {
            renderer_.SetTerrainDetail(texture.rgba, texture.width, texture.height, texture.cellsPerSide);
        });
        UploadTexture("map_detail_alpha", &Renderer::SetTerrainAlpha);
        UploadTexture("map_colormap", &Renderer::SetTerrainColormap);
        UploadTexture("map_colormap_close", &Renderer::SetTerrainColormapClose);
        WithTexture("map_colormap_near", [&](const auto& texture) {
            renderer_.SetTerrainColormapNear(texture.rgba, texture.width,
                texture.gridColumns, texture.gridRows, texture.nativeWidth, texture.nativeHeight);
        });
        UploadTexture("map_political_relief", &Renderer::SetPoliticalRelief);
        UploadTexture("map_colormap_water", &Renderer::SetTerrainColormapWater);
        UploadTexture("map_ocean_texture", &Renderer::SetOceanTexture);
        UploadTexture("map_water_blur", &Renderer::SetWaterBlurTexture);
        UploadTexture("map_base_texture", &Renderer::SetBaseTexture);
        UploadTexture("map_grain_noise", &Renderer::SetGrainNoiseTexture);
        UploadTexture("map_sea_normal", &Renderer::SetSeaNormalTexture);
        UploadTexture("map_shimmer_noise", &Renderer::SetShimmerNoiseTexture);
        UploadTexture("map_overlay_tile", &Renderer::SetOverlayTileTexture);
        WithRaster("map_water_raster", [&](const auto& layer) {
            renderer_.SetWaterRaster(layer.values, layer.width, layer.height);
        });
        WithRaster("map_land_coverage_raster", [&](const auto& layer) {
            renderer_.SetLandCoverageRaster(layer.values, layer.width, layer.height);
        });
        WithRaster("map_river_width_raster", [&](const auto& layer) {
            renderer_.SetRiverWidthRaster(layer.values, layer.width, layer.height);
        });
    }
    void UploadPolarColour()
    {
        if (!modes_.HasPolarColour()) return;
        const auto polar = modes_.PolarColour();
        renderer_.SetPolarFill(static_cast<float>((polar >> 16) & 0xFFu) / 255.0f,
            static_cast<float>((polar >> 8) & 0xFFu) / 255.0f, static_cast<float>(polar & 0xFFu) / 255.0f);
    }
    void UploadProjection()
    {
        if (modes_.Palette() != uploadedPalette_ || modes_.PatternPalette() != uploadedPattern_)
        {
            if (!modes_.PatternPalette().empty())
            {
                if (!patternPeriod_) Fail("a patterned map mode needs a map_pattern_mask asset");
                renderer_.SetPatternPalette(modes_.Palette(), modes_.PatternPalette(), patternMask_.rgba,
                    patternMask_.width, patternMask_.height, static_cast<float>(patternPeriod_));
            }
            else renderer_.SetPalette(modes_.Palette());
            uploadedPalette_ = modes_.Palette();
            uploadedPattern_ = modes_.PatternPalette();
        }
        if (countryGroups_ != uploadedCountryGroups_)
        {
            renderer_.SetCountryBoundaryGroups(countryGroups_);
            uploadedCountryGroups_ = countryGroups_;
        }
    }

    presentation::MapIndexRaster raster_;
    presentation::MapEntityIndex index_;
    presentation::MapModeSet modes_;
    presentation::PresentationView view_;
    presentation::ProvinceCentroids centroids_;
    std::unique_ptr<presentation::MapCameraController> controller_;
    presentation::MapCamera drawnCamera_;
    Renderer renderer_;
    SDL_Window* window_ = nullptr;
    const kernel::FrozenRuntimeCatalog* catalog_ = nullptr;
    std::map<std::string, AssetType> assets_;
    std::map<std::string, presentation::MapByteRaster> byteRasters_;
    std::map<std::string, presentation::MapTexture> textures_;
    presentation_contract::PresentationFingerprint assetFingerprint_;
    std::vector<std::string> diagnostics_;
    std::vector<std::uint16_t> regionGroups_;
    std::vector<std::uint16_t> countryGroups_;
    std::vector<std::uint16_t> uploadedCountryGroups_;
    std::vector<std::uint32_t> uploadedPalette_;
    std::vector<std::uint32_t> uploadedPattern_;
    presentation::DdsImage patternMask_;
    std::uint32_t patternPeriod_ = 0;
    kernel::RelationTypeId boundaryRelation_;
    kernel::AlgorithmRelationDirection boundaryDirection_ = kernel::AlgorithmRelationDirection::Incoming;
    kernel::EntityId selected_;
    std::size_t mode_ = 0;
    float terrainMix_ = 0.0f;
    int width_ = 1600, height_ = 900;
    int inputWidth_ = 0, inputHeight_ = 0;
    bool materialsPrepared_ = false;
    bool bound_ = false;
    bool frameDrawn_ = false;
};

}
