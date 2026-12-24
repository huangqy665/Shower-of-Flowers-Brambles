#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "gui_button_effect.hpp"
#include "gui_backend.hpp"
#include "masked_sprite.hpp"

namespace dillen::desktop::detail {

namespace gui = presentation::gui;
namespace fs = std::filesystem;

presentation::MaskedSpriteImage DecodeCompressedSprite(std::istream& input);

class GuiTextures
{
public:
    GuiTextures(const gui::GuiInterpreter& interpreter, gui::GuiBackend& renderer,
        const fs::path& root, const fs::path& art)
        : interpreter_(interpreter), renderer_(renderer), root_(fs::canonical(root))
    {
        if (art.has_root_path()) throw std::runtime_error("gui_asset_root must be content-relative");
        art_ = fs::canonical(root_ / art);
        if (!WithinRoot(art_) || !fs::is_directory(art_)) throw std::runtime_error("invalid gui_asset_root: " + art.generic_u8string());
        using Key = std::tuple<const gui::GuiInterpreter*, fs::path, fs::path>;
        static std::mutex mutex;
        static std::map<Key, std::weak_ptr<Sources>> prepared;
        const std::lock_guard<std::mutex> guard(mutex);
        for (auto item = prepared.begin(); item != prepared.end();)
            if (item->second.expired()) item = prepared.erase(item);
            else ++item;
        auto& existing = prepared[{&interpreter_, root_, art_}];
        sources_ = existing.lock();
        if (sources_) return;
        sources_ = std::make_shared<Sources>();
        const auto prepare = [&](const std::string& name) {
            const auto path = Path(name);
            if (!path.empty()) Image(path);
        };
        for (const auto& [name, sprite] : interpreter_.Sprites())
        {
            prepare(sprite.textureFile.generic_string());
            prepare(sprite.maskFile);
            if (sprite.effectFile.empty()) continue;
            const auto path = Path(sprite.effectFile);
            if (sprite.maskFile.empty())
            {
                auto [entry, inserted] = sources_->buttons.try_emplace(sprite.effectFile);
                if (inserted) presentation::LoadGuiButtonStateEffect(path, entry->second.effect, entry->second.error);
            }
            else
            {
                auto [entry, inserted] = sources_->masks.try_emplace(sprite.effectFile);
                if (inserted) presentation::LoadMaskedSpriteEffect(path, entry->second.effect, entry->second.error);
            }
        }
        for (const auto& [name, bar] : interpreter_.ProgressBars())
        {
            prepare(bar.textureFile1);
            prepare(bar.textureFile2);
        }
        for (const auto& [name, map] : interpreter_.IndexedMaps()) prepare(map.textureFile.generic_string());
        existing = sources_;
    }

    fs::path Path(std::string_view name) const
    {
        if (name.empty()) return {};
        const std::string key(name);
        const std::lock_guard<std::mutex> lock(sources_->mutex);
        auto& paths = sources_->paths;
        if (const auto cached = paths.find(key); cached != paths.end()) return cached->second;
        auto normalized = key;
        std::replace(normalized.begin(), normalized.end(), '\\', '/');
        fs::path relative = fs::u8path(normalized).lexically_normal();
        fs::path path;
        if (!relative.empty() && !relative.has_root_path() && *relative.begin() != "..")
        {
            path = interpreter_.ResolveAssetPath(relative, art_);
            if (!fs::is_regular_file(path)) path = root_ / relative;
            if (fs::is_regular_file(path))
            {
                path = fs::weakly_canonical(path);
                if (!WithinRoot(path)) path.clear();
            }
            else path.clear();
        }
        return paths.emplace(key, std::move(path)).first->second;
    }

    void Upload(const std::string& key, int width, int height, const std::vector<std::uint8_t>& rgba, bool linear = false)
    {
        std::string message;
        if (!renderer_.UploadTexture(key, width, height, rgba, message, linear)) throw std::runtime_error(message);
        sizes_[key] = {width, height};
    }

    bool Size(std::string_view name, int& width, int& height)
    {
        std::string key(name);
        if (const auto alias = aliases_.find(key); alias != aliases_.end()) key = alias->second;
        if (const auto cached = sizes_.find(key); cached != sizes_.end())
        {
            width = cached->second.first;
            height = cached->second.second;
            return true;
        }
        const auto* sprite = interpreter_.FindSprite(key);
        if (!sprite) return false;
        const auto page = File(sprite->textureFile.generic_string(), width, height);
        if (page.empty()) return false;
        aliases_[key] = page;
        return true;
    }

    std::string Page(const std::string& key) const
    {
        const auto alias = aliases_.find(key);
        return alias == aliases_.end() ? key : alias->second;
    }

    std::string File(const std::string& name, int& width, int& height)
    {
        const auto path = Path(name);
        if (path.empty()) return {};
        const std::string key = "file:" + path.generic_u8string();
        if (!sizes_.count(key))
        {
            const auto& decoded = Image(path);
            if (!decoded) throw std::runtime_error(decoded.message);
            Upload(key, decoded.width, decoded.height, decoded.rgba);
        }
        width = sizes_.at(key).first;
        height = sizes_.at(key).second;
        return key;
    }

    std::string Channels(const std::string& name, const std::string& mask, bool greenBlue, int& width, int& height)
    {
        const auto key = greenBlue ? "gb:" + name : "modulate:" + name + ":" + mask;
        if (!sizes_.count(key))
        {
            auto source = Image(Path(name));
            if (!source) throw std::runtime_error(name + ": " + source.message);
            if (greenBlue)
            {
                for (std::size_t offset = 0; offset < source.rgba.size(); offset += 4)
                {
                    source.rgba[offset+3] = source.rgba[offset+2];
                    source.rgba[offset] = source.rgba[offset+2] = source.rgba[offset+1];
                }
            }
            else
            {
                const auto& weights = Image(Path(mask));
                if (!weights || weights.width != source.width || weights.height != source.height)
                    throw std::runtime_error("Incompatible modulation mask: " + mask);
                for (std::size_t offset = 0; offset < source.rgba.size(); offset += 4)
                    for (std::size_t channel = offset; channel < offset+3; ++channel)
                        source.rgba[channel] = static_cast<std::uint8_t>((source.rgba[channel] * weights.rgba[offset] + 127) / 255);
            }
            Upload(key, source.width, source.height, source.rgba);
        }
        width = sizes_.at(key).first;
        height = sizes_.at(key).second;
        return key;
    }

    bool Effect(const gui::SpriteResource& sprite, gui::GuiVisualState state, gui::GuiColourEffect& effect)
    {
        const auto& prepared = sources_->buttons.at(sprite.effectFile);
        if (!prepared.error.empty()) throw std::runtime_error(sprite.effectFile + ": " + prepared.error);
        effect = prepared.effect.Sample(state);
        return true;
    }

    struct Composite { std::string key; int width, height; double offsetX, offsetY; int frameWidth, frameHeight; };

    const Composite& Masked(const gui::SpriteResource& sprite, const std::string& source, gui::GuiVisualState state)
    {
        const auto path = Path(source);
        const auto key = "masked:" + sprite.name + ":" + path.generic_u8string() + ":" + std::to_string(static_cast<int>(state));
        if (const auto found = composites_.find(key); found != composites_.end()) return found->second;
        const auto& prepared = sources_->masks.at(sprite.effectFile);
        if (!prepared.error.empty()) throw std::runtime_error(sprite.effectFile + ": " + prepared.error);
        presentation::MaskedSpriteOptions options;
        options.effect = prepared.effect;
        options.state = state;
        const auto& frame = Image(Path(sprite.textureFile.generic_string()));
        auto composed = presentation::ComposeMaskedSprite(frame, Image(Path(sprite.maskFile)), Image(path), options);
        if (!composed) throw std::runtime_error(composed.message);
        Upload(key, composed.width, composed.height, composed.rgba);
        return composites_.emplace(key, Composite{key, static_cast<int>(composed.width), static_cast<int>(composed.height),
            composed.offsetX, composed.offsetY, static_cast<int>(frame.width), static_cast<int>(frame.height)}).first->second;
    }

private:
    template<class EffectType>
    struct PreparedEffect { EffectType effect; std::string error; };
    struct Sources
    {
        std::mutex mutex;
        std::map<std::string, fs::path> paths;
        std::map<fs::path, presentation::MaskedSpriteImage> images;
        std::map<std::string, PreparedEffect<presentation::GuiButtonStateEffect>> buttons;
        std::map<std::string, PreparedEffect<presentation::MaskedSpriteEffect>> masks;
    };

    const presentation::MaskedSpriteImage& Image(const fs::path& path)
    {
        const std::lock_guard<std::mutex> lock(sources_->mutex);
        auto& images = sources_->images;
        if (const auto found = images.find(path); found != images.end()) return found->second;
        return images.emplace(path, presentation::LoadMaskedSpriteImage(path, DecodeCompressedSprite)).first->second;
    }

    bool WithinRoot(const fs::path& path) const
    {
        const auto local = path.lexically_relative(root_);
        return !local.empty() && !local.has_root_path() && *local.begin() != "..";
    }
    const gui::GuiInterpreter& interpreter_;
    gui::GuiBackend& renderer_;
    fs::path root_, art_;
    std::shared_ptr<Sources> sources_;
    std::map<std::string, std::pair<int, int>> sizes_;
    std::map<std::string, std::string> aliases_;
    std::map<std::string, Composite> composites_;
};

}
