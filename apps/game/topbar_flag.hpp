#pragma once

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "gui_data.hpp"
#include "presentation_asset.hpp"

namespace dillen::apps {

struct PlayerTopbarFlagBinding
{
    presentation::gui::GuiResolvedWidget widget;
    std::filesystem::path texturePath;
};

class PlayerTopbarFlag
{
public:
    bool Bind(const presentation::gui::GuiInterpreter& interpreter,
              const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message,
              const std::filesystem::path& root = "Dillen-Game/presentation")
    {
        const presentation_contract::PresentationAsset* declaration = nullptr;
        const auto fail = [&](const std::string& reason) { message = "topbar.flag_binding: " + reason; return false; };
        for (const auto& asset : assets)
            if (asset.canonicalName == "dillen.presentation.player_topbar.flag")
            {
                if (declaration) return fail("duplicate declaration");
                declaration = &asset;
            }
        if (!declaration || declaration->kind != "gui_query_binding") return fail("missing query declaration");
        const auto property = [&](const char* name) {
            const auto found = declaration->properties.find(name);
            return found == declaration->properties.end() ? std::string{} : found->second;
        };
        PlayerTopbarFlag candidate;
        candidate.query_ = property("flag_query");
        candidate.directory_ = property("flag_directory");
        candidate.extension_ = property("flag_extension");
        candidate.sprite_ = property("flag_sprite");
        const auto windowName = property("flag_window"), widgetName = property("flag_widget");
        if (property("subject_role") != "player" || candidate.query_.empty() || candidate.directory_.empty()
            || candidate.extension_.empty() || candidate.sprite_.empty() || windowName.empty() || widgetName.empty())
            return fail("incomplete player flag properties");
        if (candidate.extension_ != ".tga" && candidate.extension_ != ".dds") return fail("unsupported image extension");
        if (std::count_if(declaration->queries.begin(), declaration->queries.end(),
            [&](const auto& query) { return query.name == candidate.query_; }) != 1)
            return fail("flag_query must name exactly one declared query");
        const auto* window = interpreter.FindWindow(windowName);
        if (!window) return fail("native window missing: " + windowName);
        std::size_t matches = 0;
        const auto findWidget = [&](const auto& self, const presentation::gui::WidgetDefinition& widget) -> void {
            if (widget.name == widgetName) { candidate.widget_ = &widget; ++matches; }
            for (const auto& child : widget.children) self(self, child);
        };
        findWidget(findWidget, *window);
        if (matches != 1) return fail("native widget missing or ambiguous: " + windowName + "/" + widgetName);
        if (candidate.widget_->spriteName != candidate.sprite_) return fail("native flag sprite differs from binding");
        const auto* sprite = interpreter.FindSprite(candidate.sprite_);
        if (!sprite || sprite->maskFile.empty() || sprite->textureFile.empty() || sprite->effectFile.empty())
            return fail("native masked sprite is incomplete: " + candidate.sprite_);
        for (const auto& file : {sprite->textureFile, std::filesystem::path(sprite->maskFile), std::filesystem::path(sprite->effectFile)})
        {
            const auto path = interpreter.ResolveAssetPath(file, root);
            std::error_code error;
            if (!std::filesystem::is_regular_file(path, error)) return fail("missing native resource: " + path.string());
        }
        candidate.interpreter_ = &interpreter;
        candidate.root_ = root;
        *this = std::move(candidate);
        message.clear();
        return true;
    }

    std::optional<PlayerTopbarFlagBinding> Resolve(
        const std::vector<presentation::gui::GuiResolvedWidget>& widgets,
        const presentation::gui::GuiDataRegistry& data)
    {
        message_.clear();
        if (!interpreter_ || !widget_) { message_ = "topbar.flag_binding: not bound"; return {}; }
        const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return widget.definition == widget_ && widget.visible && widget.opacity > 0.0f;
        });
        if (found == widgets.end()) return {};
        const auto* value = data.Find(query_);
        const auto* tag = value ? std::get_if<std::string>(value) : nullptr;
        if (!data.ResolveBool(query_ + ".available") || !tag || tag->empty())
        {
            message_ = "topbar.flag_query_missing: " + query_ + ": " + data.ResolveText(query_ + ".message");
            return {};
        }
        if (*tag == "." || *tag == ".." || tag->find_first_of("/\\:") != std::string::npos
            || std::filesystem::path(*tag).filename().string() != *tag)
        {
            message_ = "topbar.flag_source_invalid: tag is not an image basename";
            return {};
        }
        if (tag_ != *tag)
        {
            tag_ = *tag;
            path_ = interpreter_->ResolveAssetPath(directory_ / (tag_ + extension_), root_);
            std::error_code error;
            pathAvailable_ = std::filesystem::is_regular_file(path_, error);
        }
        if (!pathAvailable_)
        {
            message_ = "topbar.flag_source_missing: " + path_.string();
            return {};
        }
        const auto& resolvedSprite = found->spriteName.empty() ? widget_->spriteName : found->spriteName;
        if (resolvedSprite != sprite_) { message_ = "topbar.flag_sprite_mismatch: " + resolvedSprite; return {}; }
        return PlayerTopbarFlagBinding{*found, path_};
    }

    template<class Binding>
    void Append(const std::vector<presentation::gui::GuiResolvedWidget>& widgets,
                const presentation::gui::GuiDataRegistry& data, std::vector<Binding>& bindings)
    {
        if (widget_)
            bindings.erase(std::remove_if(bindings.begin(), bindings.end(),
                [&](const auto& binding) { return binding.widget.definition == widget_; }), bindings.end());
        if (auto flag = Resolve(widgets, data)) bindings.push_back({flag->widget, flag->texturePath});
    }

    const std::string& Message() const { return message_; }

private:
    const presentation::gui::GuiInterpreter* interpreter_ = nullptr;
    const presentation::gui::WidgetDefinition* widget_ = nullptr;
    std::filesystem::path root_, directory_, path_;
    std::string query_, extension_, sprite_, tag_, message_;
    bool pathAvailable_ = false;
};

}
