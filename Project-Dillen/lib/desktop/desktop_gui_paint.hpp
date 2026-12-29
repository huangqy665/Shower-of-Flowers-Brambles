#pragma once

#include "desktop_gui.hpp"
#include "desktop_gui_fonts.hpp"
#include "desktop_gui_layout.hpp"

namespace dillen::desktop::detail {

struct LabelLayer
{
    std::vector<DesktopLabel> candidates;
    std::string font, fallbackFont;
    int pixels = 0, padding = 0, maxLabels = 0, placeholderX = -1, placeholderY = -1;
    double opacity = 0;
};

inline bool SameWidget(const Widget& first, const Widget& second)
{
    return first.definition == second.definition && first.listSlot == second.listSlot && first.listName == second.listName
        && first.listItemId == second.listItemId && (first.listItemId || first.listIndex == second.listIndex);
}

class GuiPaint
{
public:
    GuiPaint(const gui::GuiInterpreter& interpreter, GuiTextures& textures, GuiFonts& fonts,
        const Viewport& viewport, std::uint64_t time)
        : interpreter_(interpreter), textures_(textures), fonts_(fonts), viewport_(viewport), fontSource_(fonts.Source())
    {
        draw_.animationTimeMilliseconds = time;
        draw_.textureSize = [&](auto name, int& width, int& height) { return textures_.Size(name, width, height); };
        draw_.textureFile = [&](const auto& file, int& width, int& height) { return textures_.File(file, width, height); };
        draw_.spriteEffect = [&](const auto& sprite, auto state, auto& effect) { return textures_.Effect(sprite, state, effect); };
    }

    void Images(const std::vector<DesktopImage>& images)
    {
        for (const auto& image : images)
        {
            if (image.width <= 0 || image.height <= 0 || image.path.empty()) continue;
            int width = 0, height = 0;
            gui::GuiDrawQuad quad;
            quad.texture = image.mask.empty() && !image.greenBlueMask ? textures_.File(image.path, width, height)
                : textures_.Channels(image.path, image.mask, image.greenBlueMask, width, height);
            if (quad.texture.empty()) continue;
            if (image.frame < 0 || image.frame >= image.frames || width % image.frames != 0)
                throw std::runtime_error("Invalid atlas frame: " + image.path);
            width /= image.frames;
            quad.source = {image.frame * width, 0, width, height};
            quad.colour = image.colour;
            quad.destination = {image.left, image.top, image.width, image.height};
            if (image.rotationDegrees != 0)
            {
                Widget anchor;
                anchor.rect = quad.destination;
                anchor.transform.pivotX = anchor.transform.pivotY = 0.5f;
                anchor.transform.rotationDegrees = image.rotationDegrees;
                transforms_.emplace_back(quads_.size(), Affine(anchor));
            }
            quads_.push_back(std::move(quad));
            for (const auto& caption : image.captions) ImageCaption(caption);
        }
    }

    void OrientedGlyphs(const std::vector<DesktopOrientedGlyph>& glyphs)
    {
        for (const auto& glyph : glyphs)
        {
            gui::GuiDrawQuad quad;
            quad.texture = glyph.texture;
            quad.effect.sampler = gui::GuiSampler::PointClamp;
            quad.source = glyph.source;
            quad.colour = 0xffffffffu;
            quad.destination = {static_cast<int>(std::lround(glyph.centreX - glyph.source.width * 0.5)),
                static_cast<int>(std::lround(glyph.centreY - glyph.source.height * 0.5)),
                glyph.source.width, glyph.source.height};
            Widget anchor;
            anchor.rect = quad.destination;
            anchor.transform.pivotX = anchor.transform.pivotY = 0.5f;
            anchor.transform.rotationDegrees = glyph.degrees;
            anchor.transform.scaleX = glyph.scaleX;
            anchor.transform.scaleY = glyph.scaleY;
            transforms_.emplace_back(quads_.size(), Affine(anchor));
            quads_.push_back(std::move(quad));
        }
    }

    void Labels(const LabelLayer& layer, std::string& diagnostic) try
    {
        if (layer.candidates.empty() || layer.pixels <= 0 || layer.maxLabels <= 0
            || !std::isfinite(layer.opacity) || layer.opacity <= 0) return;
        const auto& source = fontSource_;
        struct Face
        {
            std::string key;
            gui::GuiRgbaColor color;
            double scale = 0;
        };
        const auto load = [&](const std::string& name) {
            Face face;
            if (name.empty()) return face;
            const auto* bitmap = interpreter_.FindBitmapFont(name);
            const auto* outline = bitmap ? nullptr : interpreter_.FindOutlineFont(name);
            if (bitmap) face.color = bitmap->color;
            if (outline) face.color = outline->color;
            gui::GuiFontFace metrics;
            try
            {
                const bool ready = outline ? source.outlineFace(*outline, face.key, metrics)
                    : source.face(bitmap ? bitmap->fontName : name, face.key, metrics);
                if (ready && metrics.lineHeight > 0) face.scale = double(layer.pixels) / metrics.lineHeight;
                else diagnostic += "unavailable label font: " + name + "; ";
            }
            catch (const std::exception& error) { diagnostic += name + ": " + error.what() + "; "; }
            return face;
        };
        const auto primary = load(layer.font);
        const auto fallback = load(layer.fallbackFont);
        if (!primary.scale && !fallback.scale) return;
        const auto& color = primary.scale ? primary.color : fallback.color;
        const auto channel = [](double value) {
            return static_cast<std::uint32_t>(std::lround(255 * std::clamp(value, 0., 1.)));
        };
        const auto tint = channel(color.r) | (channel(color.g) << 8) | (channel(color.b) << 16)
            | (channel(color.a * std::min(layer.opacity, 1.)) << 24);
        if (!(tint >> 24)) return;
        struct Glyph
        {
            const Face* face;
            const gui::GuiGlyphBox* box;
            double left, top;
        };
        std::vector<Glyph> run;
        std::vector<Rect> occupied;
        const auto screen = viewport_.Screen();
        const double gap = std::max(0, layer.padding);
        bool missing = false;
        for (const auto& candidate : layer.candidates)
        {
            if (occupied.size() >= static_cast<std::size_t>(layer.maxLabels)) break;
            if (candidate.text.empty() || !Inside(screen, candidate.x, candidate.y)) continue;
            const std::string text(candidate.text);
            run.clear();
            double pen = 0, left = 0, right = 0, top = 0, bottom = 0;
            for (std::size_t cursor = 0; cursor < text.size();)
            {
                const auto code = gui::DecodeGuiUtf8(text, cursor);
                const Face* face = &primary;
                const auto* box = primary.scale ? source.glyph(primary.key, code) : nullptr;
                if (!box || (box->atlasX == layer.placeholderX && box->atlasY == layer.placeholderY))
                {
                    face = &fallback;
                    box = fallback.scale ? source.glyph(fallback.key, code) : nullptr;
                }
                if (!box)
                {
                    missing = true;
                    run.clear();
                    break;
                }
                if (box->width && box->height)
                {
                    const double start = pen + box->bearingX * face->scale, rise = -box->bearingY * face->scale;
                    const double end = start + box->width * face->scale, base = rise + box->height * face->scale;
                    left = run.empty() ? start : std::min(left, start);
                    right = run.empty() ? end : std::max(right, end);
                    top = run.empty() ? rise : std::min(top, rise);
                    bottom = run.empty() ? base : std::max(bottom, base);
                    run.push_back({face, box, start, rise});
                }
                pen += box->advance * face->scale;
            }
            if (run.empty() || right - left > screen.width || bottom - top > screen.height) continue;
            const double origin = candidate.x - (left + right) / 2, baseline = candidate.y - (top + bottom) / 2;
            const auto pixel = [](double value) { return static_cast<int>(std::lround(value)); };
            const int start = pixel(origin + left), upper = pixel(baseline + top);
            const Rect bounds{start, upper, pixel(origin + right) - start, pixel(baseline + bottom) - upper};
            if (!Area(bounds) || std::any_of(occupied.begin(), occupied.end(), [&](Rect other) {
                return bounds.x < other.x + other.width + gap && other.x < bounds.x + bounds.width + gap
                    && bounds.y < other.y + other.height + gap && other.y < bounds.y + bounds.height + gap;
            })) continue;
            const auto before = quads_.size();
            for (const auto& glyph : run)
            {
                const auto& box = *glyph.box;
                const int horizontal = pixel(origin + glyph.left), vertical = pixel(baseline + glyph.top);
                gui::GuiDrawQuad quad;
                quad.destination = {horizontal, vertical, pixel(origin + glyph.left + box.width * glyph.face->scale) - horizontal,
                    pixel(baseline + glyph.top + box.height * glyph.face->scale) - vertical};
                if (!Area(Intersect(quad.destination, screen))) continue;
                quad.texture = glyph.face->key;
                quad.effect.sampler = gui::GuiSampler::PointClamp;
                quad.source = {box.atlasX, box.atlasY, box.width, box.height};
                quad.colour = tint;
                quad.hasClip = true;
                quad.clip = screen;
                quads_.push_back(std::move(quad));
            }
            if (quads_.size() != before) occupied.push_back(bounds);
        }
        if (missing) diagnostic += "missing label glyphs: " + layer.font + " / " + layer.fallbackFont;
    }
    catch (const std::exception& error)
    {
        quads_.clear();
        diagnostic += error.what();
    }

    void Window(WindowFrame& frame, const Layout& layout)
    {
        const auto bars = PrepareCharts(frame, layout);
        gui::GuiEventRouter router;
        router.SynchronizeInput(frame.pixels, frame.input);
        std::map<std::string, std::string> bindings;
        for (const auto& widget : frame.pixels)
        {
            if (widget.definition->type != Type::EditBox || !widget.enabled || !Area(Bounds(widget))) continue;
            const auto key = gui::GuiInputWidgetKey(widget);
            const auto& text = frame.captions[widget.order].text.text;
            bindings.emplace(key, text);
            const auto previous = frame.boundEdits.find(key);
            const auto edit = frame.input.textEdits.find(key);
            if (edit == frame.input.textEdits.end() || ((previous == frame.boundEdits.end() || previous->second != text)
                && edit->second.Text() != text)) router.SetEditText(frame.pixels, frame.input, widget, text);
        }
        frame.boundEdits = std::move(bindings);
        std::map<std::string, gui::GuiTextEditVisual> edits;
        for (auto& edit : gui::BuildGuiTextEditVisuals(frame.logical, frame.input, layout))
        {
            const auto key = edit.widgetKey;
            edits.emplace(key, std::move(edit));
        }
        auto windowDraw = draw_;
        windowDraw.inputState = &frame.input;
        const auto queue = gui::BuildGuiRenderQueue(frame.logical, {});
        std::vector<Rect> art(frame.logical.size()), ink(frame.logical.size());
        for (const auto& command : queue)
        {
            const auto& widget = *command.widget;
            const auto index = static_cast<std::size_t>(&widget - frame.logical.data());
            const auto& caption = frame.captions[widget.order];
            std::vector<gui::GuiDrawQuad> quads;
            const bool text = command.type == gui::GuiRenderCommandType::Text;
            if (text)
            {
                if (widget.definition->type == Type::EditBox)
                {
                    const auto edit = edits.find(gui::GuiInputWidgetKey(widget));
                    if (edit != edits.end()) quads = Text(edit->second.command, &edit->second);
                }
                else quads = Text(caption.text, nullptr);
            }
            else if (const auto bar = bars.find(widget.definition); bar != bars.end())
                quads = Bar(command, bar->second);
            else quads = Sprites(command, caption.image, windowDraw);
            for (auto& quad : quads)
            {
                quad.destination = viewport_.Pixels(quad.destination);
                if (!Area(quad.destination) || !(quad.colour >> 24)) continue;
                if (quad.hasClip)
                {
                    quad.clip = Intersect(viewport_.Pixels(quad.clip), viewport_.Screen());
                    if (!Area(quad.clip)) continue;
                }
                const bool transform = Transformed(frame.pixels[index].transform);
                const auto visible = transform ? quad.destination : Intersect(quad.destination, quad.hasClip ? quad.clip : viewport_.Screen());
                if (!Area(visible)) continue;
                auto& extent = text ? ink[index] : art[index];
                extent = Unite(extent, text ? visible : quad.destination);
                if (transform) transforms_.emplace_back(quads_.size(), Affine(frame.pixels[index]));
                quad.texture = textures_.Page(quad.texture);
                quads_.push_back(std::move(quad));
            }
        }
        for (std::size_t index = 0; index < frame.pixels.size(); ++index)
        {
            auto& widget = frame.pixels[index];
            frame.painted[index] = Area(art[index]) || Area(ink[index]);
            if (Area(art[index])) ChangeBounds(widget, art[index]);
            else if (!Area(widget.rect) || (widget.definition->type == Type::Text && widget.definition->actions.onClick.empty()
                && widget.definition->actions.onPress.empty() && widget.definition->actions.onRelease.empty()
                && !HasTooltip(*widget.definition)))
                ChangeBounds(widget, ink[index]);
        }
    }

    void Tooltip(const Widget& target, const std::string& contents, int x, int y)
    {
        if (contents.empty()) return;
        auto definition = TooltipDefinitionOf(interpreter_, target);
        Widget tooltip;
        tooltip.definition = &definition;
        const Rect screen{0, 0, static_cast<int>(std::lround(viewport_.width / viewport_.scale)),
            static_cast<int>(std::lround(viewport_.height / viewport_.scale))};
        tooltip.rect = definition.rect;
        tooltip.rect.width = std::min(tooltip.rect.width, screen.width);
        auto text = CaptionOf(tooltip, {}, nullptr, false);
        text.text = contents;
        const auto extent = gui::MeasureHorizontalGuiText(text, interpreter_, fontSource_);
        if (extent.lineAdvance <= 0) throw std::runtime_error("missing native tooltip font: " + definition.font);
        tooltip.rect.height = definition.rect.height > 0 ? definition.rect.height : extent.height;
        const auto bounds = Bounds(target);
        Rect anchor{viewport_.Logical(bounds.x), viewport_.Logical(bounds.y),
            viewport_.Logical(bounds.x + bounds.width) - viewport_.Logical(bounds.x),
            viewport_.Logical(bounds.y + bounds.height) - viewport_.Logical(bounds.y)};
        tooltip.rect.x = target.definition->tooltipRect.x;
        tooltip.rect.y = target.definition->tooltipRect.y;
        tooltip.rect = TooltipBounds(screen, anchor, tooltip.rect, target.definition->tooltipPlacement,
            viewport_.Logical(x), viewport_.Logical(y));
        tooltip.clipRect = screen;
        tooltip.hasClipRect = true;
        text.rect = tooltip.rect;
        text.clipRect = tooltip.rect;
        text.hasClipRect = true;
        auto quads = Sprites({gui::GuiRenderCommandType::Image, &tooltip}, {}, draw_);
        auto glyphs = Text(text, nullptr);
        quads.insert(quads.end(), std::make_move_iterator(glyphs.begin()), std::make_move_iterator(glyphs.end()));
        for (auto& quad : quads)
        {
            quad.destination = viewport_.Pixels(quad.destination);
            quad.clip = Intersect(viewport_.Pixels(quad.clip), viewport_.Screen());
            quad.hasClip = true;
            if (!Area(quad.destination) || !Area(Intersect(quad.destination, quad.clip))) continue;
            quad.texture = textures_.Page(quad.texture);
            quads_.push_back(std::move(quad));
        }
    }

    bool Animated() const { return animated_; }

    struct Layer
    {
        std::vector<gui::GuiDrawQuad> quads;
        std::vector<std::pair<std::size_t, Affine>> transforms;
        gui::GuiVertexBuffer vertices;
        std::map<std::string, std::pair<int, int>> dimensions;
    };

    Layer FinishLayer()
    {
        Layer layer;
        layer.quads.swap(quads_);
        layer.transforms.swap(transforms_);
        animated_ = false;
        return layer;
    }

    void FlushFonts()
    {
        fonts_.Flush();
    }

    const gui::GuiVertexBuffer& Vertices(Layer& layer)
    {
        if (layer.quads.empty()) return layer.vertices;
        if (!layer.vertices.vertices.empty() && std::all_of(layer.dimensions.begin(), layer.dimensions.end(),
            [&](const auto& page) {
                int width = 0, height = 0;
                return draw_.textureSize(page.first, width, height) && page.second == std::make_pair(width, height);
            })) return layer.vertices;
        layer.dimensions.clear();
        auto buffer = gui::BuildGuiVertices(layer.quads, [&](const auto& texture, int& width, int& height) {
            if (!draw_.textureSize(texture, width, height)) return false;
            layer.dimensions.try_emplace(std::string(texture), width, height);
            return true;
        });
        if (buffer.VertexCount() != layer.quads.size() * gui::GuiVertexBuffer::kVerticesPerQuad)
            throw std::runtime_error("native GUI frame references an unregistered texture page");
        for (const auto& [index, transform] : layer.transforms)
        {
            auto* vertex = buffer.vertices.data()
                + index * gui::GuiVertexBuffer::kVerticesPerQuad * gui::GuiVertexBuffer::kFloatsPerVertex;
            for (std::size_t corner = 0; corner < gui::GuiVertexBuffer::kVerticesPerQuad; ++corner)
            {
                const auto point = transform.Point(vertex[0], vertex[1]);
                vertex[0] = static_cast<float>(point.first);
                vertex[1] = static_cast<float>(point.second);
                vertex += gui::GuiVertexBuffer::kFloatsPerVertex;
            }
        }
        layer.vertices = std::move(buffer);
        return layer.vertices;
    }

    void Submit(gui::GuiBackend& renderer, const gui::GuiVertexBuffer& buffer)
    {
        gui::GuiBackend::DrawReport report;
        renderer.Draw(buffer, viewport_.width, viewport_.height, report);
        if (report.skippedBatches) throw std::runtime_error("native GUI renderer skipped a texture batch");
    }

private:
    void ImageCaption(const DesktopCaption& caption)
    {
        const auto& source = fontSource_;
        const auto* bitmap = interpreter_.FindBitmapFont(caption.font);
        const auto* outline = bitmap ? nullptr : interpreter_.FindOutlineFont(caption.font);
        std::string face;
        gui::GuiFontFace metrics;
        const bool available = outline ? source.outlineFace(*outline, face, metrics)
            : source.face(bitmap ? bitmap->fontName : caption.font, face, metrics);
        if (!available || metrics.lineHeight <= 0)
            throw std::runtime_error("missing overlay font: " + caption.font);
        static const gui::WidgetDefinition definition;
        gui::GuiTextCommand text;
        text.definition = &definition;
        text.font = caption.font;
        text.text = caption.text;
        text.rect = {caption.left, caption.baseline - metrics.ascender, 0, metrics.lineHeight};
        gui::GuiTextLayoutReport report;
        auto glyphs = gui::BuildGuiTextQuads({text}, interpreter_, source, report);
        if (glyphs.empty()) return;
        Widget anchor;
        anchor.rect = {caption.left, caption.baseline, 0, 0};
        anchor.transform.rotationDegrees = caption.clockwise ? 90.f : 0.f;
        anchor.transform.scaleY = static_cast<float>(caption.height / metrics.lineHeight);
        anchor.transform.scaleX = anchor.transform.scaleY;
        if (caption.maxWidth > 0 || caption.centred)
        {
            int width = 0;
            for (const auto& glyph : glyphs)
                width = std::max(width, glyph.destination.x + glyph.destination.width - caption.left);
            if (width > 0 && caption.maxWidth > 0)
                anchor.transform.scaleX = std::min(anchor.transform.scaleX, static_cast<float>(caption.maxWidth / width));
            if (caption.centred)
                for (auto& glyph : glyphs) glyph.destination.x -= width / 2;
        }
        const Affine transform(anchor);
        for (auto& glyph : glyphs)
        {
            transforms_.emplace_back(quads_.size(), transform);
            quads_.push_back(std::move(glyph));
        }
    }

    struct BarSample
    {
        const gui::ProgressBarResource* resource;
        double fraction;
        std::uint32_t color;
    };

    using BarSeries = std::unordered_map<const gui::WidgetDefinition*, BarSample>;

    BarSeries PrepareCharts(WindowFrame& frame, const Layout& layout) const
    {
        BarSeries bars;
        for (std::size_t index = 0; index < frame.logical.size(); ++index)
        {
            auto& widget = frame.logical[index];
            const auto& definition = *widget.definition;
            if (widget.chartData)
            {
                const auto* chart = interpreter_.FindChart(widget.spriteName.empty() ? definition.spriteName : widget.spriteName);
                if (chart && chart->kind == gui::GuiChartKind::Pie)
                {
                    widget.rect = {widget.rect.x - chart->width / 2, widget.rect.y, chart->width, chart->height};
                    frame.pixels[index].rect = viewport_.Pixels(widget.rect);
                }
            }
            if (definition.type != Type::Window || definition.valueSource.empty()
                || definition.itemFilterField.empty() || !layout.listResolver) continue;
            const auto* series = layout.listResolver(definition.valueSource);
            if (!series || series->empty() || series->size() > 4096) continue;
            std::unordered_map<std::string_view, const gui::GuiListItem*> rows;
            for (const auto& row : series->items)
            {
                const auto* name = std::get_if<std::string>(row.Find(definition.itemFilterField));
                if (!name || name->empty()) continue;
                const auto entry = rows.emplace(*name, &row);
                if (!entry.second) entry.first->second = nullptr;
            }
            for (const auto& child : definition.children)
            {
                if (child.type != Type::Image && child.type != Type::ProgressBar) continue;
                const auto match = rows.find(child.name);
                if (match == rows.end() || !match->second) continue;
                if (!child.spriteSource.empty() || !child.valueSource.empty()) continue;
                const auto* resource = interpreter_.FindProgressBar(child.spriteName);
                if (!resource || !resource->textureFile1.empty() || !resource->textureFile2.empty()) continue;
                const auto* value = match->second->Find("value");
                const auto* color = std::get_if<std::int64_t>(match->second->Find("color"));
                if (!color || *color < 0 || *color > UINT32_MAX
                    || (!std::get_if<double>(value) && !std::get_if<std::int64_t>(value))) continue;
                const double fraction = gui::GuiDataValueToNumber(*value);
                if (!(fraction >= 0 && fraction <= 1)) continue;
                bars.emplace(&child, BarSample{resource, fraction, static_cast<std::uint32_t>(*color)});
            }
        }
        return bars;
    }

    static std::vector<gui::GuiDrawQuad> Bar(const gui::GuiRenderCommand& command, const BarSample& sample)
    {
        const auto& widget = *command.widget;
        const auto& bar = *sample.resource;
        const double scale = widget.definition->scaleFactor > 0 ? widget.definition->scaleFactor : 1;
        const double width = bar.width * scale, height = bar.height * scale;
        if (!(width > 0 && height > 0 && width <= 32768 && height <= 32768)) return {};
        gui::GuiDrawQuad quad;
        auto& rect = quad.destination;
        rect = {widget.rect.x, widget.rect.y, static_cast<int>(std::lround(width)), static_cast<int>(std::lround(height))};
        const int extent = bar.horizontal ? rect.width : rect.height;
        const int filled = static_cast<int>(std::lround(sample.fraction * extent));
        if (filled <= 0 || !Area(rect)) return {};
        if (bar.horizontal) rect.width = filled;
        else
        {
            rect.y += extent - filled;
            rect.height = filled;
        }
        const auto alpha = static_cast<std::uint32_t>(std::lround((sample.color >> 24) * widget.opacity));
        quad.colour = (alpha << 24) | (sample.color & 0x00ffffffu);
        quad.hasClip = widget.hasClipRect;
        quad.clip = widget.clipRect;
        quad.zOrder = command.zOrder;
        quad.order = command.order;
        return {std::move(quad)};
    }

    std::vector<gui::GuiDrawQuad> Text(const gui::GuiTextCommand& text, const gui::GuiTextEditVisual* edit)
    {
        if (!text.definition || text.font.empty() || (text.text.empty() && !(edit && edit->focused))) return {};
        gui::GuiTextLayoutReport report;
        auto quads = gui::BuildGuiTextQuads({text}, interpreter_, fontSource_, report);
        if (report.unresolvedFont) throw std::runtime_error("missing native GUI font: " + text.font + " (" + text.definition->name + ")");
        if (!edit || !edit->focused) return quads;
        std::string face;
        gui::GuiFontFace metrics;
        const auto* bitmap = interpreter_.FindBitmapFont(text.font);
        const auto* outline = bitmap ? nullptr : interpreter_.FindOutlineFont(text.font);
        if (!(outline ? fontSource_.outlineFace(*outline, face, metrics)
                      : fontSource_.face(bitmap ? bitmap->fontName : text.font, face, metrics))) return quads;
        const int border = text.definition->textBorderX;
        int left = text.rect.x + border;
        const auto width = gui::MeasureGuiText(text.text, face, fontSource_);
        if (text.alignment == gui::GuiTextAlignment::Center) left += (text.rect.width - 2 * border - width) / 2;
        else if (text.alignment == gui::GuiTextAlignment::Right) left += text.rect.width - 2 * border - width;
        const int baselineTop = text.rect.y + (text.rect.height - metrics.lineHeight) / 2;
        const auto advance = [&](std::size_t count) {
            std::size_t offset = 0;
            while (count-- && offset < text.text.size()) gui::DecodeGuiUtf8(text.text, offset);
            return gui::MeasureGuiText(text.text.substr(0, offset), face, fontSource_);
        };
        const auto mark = [&](Rect rect, std::uint32_t color) {
            gui::GuiDrawQuad quad;
            quad.destination = rect; quad.colour = color; quad.clip = text.clipRect; quad.hasClip = true;
            return quad;
        };
        if (edit->selectionLengthCodepoints)
        {
            const int start = advance(edit->selectionStartCodepoint);
            quads.insert(quads.begin(), mark({left + start, baselineTop,
                advance(edit->selectionStartCodepoint + edit->selectionLengthCodepoints) - start, metrics.lineHeight}, 0x805c98dcu));
        }
        quads.push_back(mark({left + advance(edit->caretCodepoint), baselineTop, 1, metrics.lineHeight}, 0xffffffffu));
        return quads;
    }

    std::vector<gui::GuiDrawQuad> Sprites(const gui::GuiRenderCommand& command, std::string image,
        const gui::GuiDrawListContext& context)
    {
        using Command = gui::GuiRenderCommandType;
        const auto& widget = *command.widget;
        const auto& definition = *widget.definition;
        const auto& name = command.type == Command::WindowFrame ? definition.frameSpriteName
            : widget.spriteName.empty() ? definition.spriteName : widget.spriteName;
        const auto* sprite = interpreter_.FindSprite(name);
        const auto* base = interpreter_.FindSprite(definition.spriteName);
        if (definition.animationFrameTimeMilliseconds > 0 || (sprite && sprite->animationFrameTimeMilliseconds > 0)
            || (base && base->animationFrameTimeMilliseconds > 0)) animated_ = true;
        const auto* input = context.inputState;
        const bool over = input && !input->hoveredKey.empty() && SameWidget(input->hoveredSnapshot, widget);
        const bool down = over && !input->pressedKey.empty() && SameWidget(input->pressedSnapshot, widget);
        const auto state = !widget.enabled ? gui::GuiVisualState::Disabled : down ? gui::GuiVisualState::Down
            : over ? gui::GuiVisualState::Over : gui::GuiVisualState::Up;
        if (!sprite && image.empty() && !widget.spriteName.empty() && !textures_.Path(widget.spriteName).empty())
            image = widget.spriteName;
        if (sprite && base && !base->maskFile.empty() && sprite != base && image.empty()) image = sprite->textureFile.generic_string();
        const auto* mask = base && !base->maskFile.empty() ? base : sprite && !sprite->maskFile.empty() ? sprite : nullptr;
        if (mask && image.empty()) return {};
        if (!image.empty() && (command.type == Command::Image || command.type == Command::Button))
        {
            gui::GuiDrawQuad quad;
            quad.clip = widget.clipRect; quad.hasClip = widget.hasClipRect;
            quad.destination = widget.rect;
            int width = 0, height = 0;
            if (mask)
            {
                const auto& page = textures_.Masked(*mask, image, state);
                quad.texture = page.key; quad.source = {0, 0, page.width, page.height};
                const double factor = definition.scaleFactor > 0 ? definition.scaleFactor : 1;
                const double horizontal = (widget.rect.width > 0 ? double(widget.rect.width) / page.frameWidth : 1) * factor;
                const double vertical = (widget.rect.height > 0 ? double(widget.rect.height) / page.frameHeight : 1) * factor;
                quad.destination.x += static_cast<int>(std::lround(horizontal * page.offsetX));
                quad.destination.y += static_cast<int>(std::lround(vertical * page.offsetY));
                quad.destination.width = static_cast<int>(std::lround(horizontal * page.width));
                quad.destination.height = static_cast<int>(std::lround(vertical * page.height));
            }
            else
            {
                quad.texture = textures_.File(image, width, height);
                if (quad.texture.empty()) throw std::runtime_error("missing native GUI image: " + image);
                quad.source = {0, 0, width, height};
                if (quad.destination.width <= 0) quad.destination.width = width;
                if (quad.destination.height <= 0) quad.destination.height = height;
                if (definition.scaleFactor > 0)
                {
                    quad.destination.width = static_cast<int>(std::lround(quad.destination.width * definition.scaleFactor));
                    quad.destination.height = static_cast<int>(std::lround(quad.destination.height * definition.scaleFactor));
                }
                if (definition.scaleMode == "cover" && Area(quad.destination))
                {
                    const auto scale = std::max(double(quad.destination.width) / width, double(quad.destination.height) / height);
                    quad.source.width = std::clamp(static_cast<int>(std::lround(quad.destination.width / scale)), 1, width);
                    quad.source.height = std::clamp(static_cast<int>(std::lround(quad.destination.height / scale)), 1, height);
                    quad.source.x = (width - quad.source.width) / 2; quad.source.y = (height - quad.source.height) / 2;
                }
                else if (gui::ResolveScaleMode(definition.scaleMode) == gui::GuiScaleMode::Contain)
                    quad.destination = gui::ContainRect(quad.destination, width, height);
                if (base && !base->effectFile.empty()) textures_.Effect(*base, state, quad.effect);
            }
            if (!widget.enabled && definition.disabledGrayscale && !quad.effect.grayscale)
                quad.effect.ApplyGrayscale();
            const auto alpha = static_cast<std::uint32_t>(std::lround(255 * widget.opacity * (widget.enabled ? 1 : definition.disabledOpacity)));
            const auto brightness = static_cast<std::uint32_t>(std::lround(255 * (widget.enabled ? 1 : definition.disabledBrightness)));
            quad.colour = (alpha << 24) | (brightness * 0x010101u);
            return {std::move(quad)};
        }
        if (name.empty() && (command.type == Command::Button || command.type == Command::Image)) return {};
        auto drawCommand = command;
        Widget pressed;
        if (down && command.type == Command::Button && !definition.pressedSpriteName.empty())
        {
            pressed = widget;
            pressed.spriteName = definition.pressedSpriteName;
            if (const auto* art = interpreter_.FindSprite(pressed.spriteName); art && art->animationFrameTimeMilliseconds > 0)
                animated_ = true;
            drawCommand.widget = &pressed;
        }
        gui::GuiDrawListReport report;
        auto quads = gui::BuildGuiDrawList(interpreter_, {drawCommand}, context, report);
        if (report.unresolvedTexture || report.unresolvedEffect)
            throw std::runtime_error("unresolved native GUI resource: " + definition.name + " -> " + name);
        if (widget.imageTint != 0xffffffffu)
        {
            for (auto& quad : quads)
            {
                std::uint32_t color = 0;
                for (unsigned shift = 0; shift < 32; shift += 8)
                {
                    const auto channel = (quad.colour >> shift) & 255u;
                    const auto tint = (widget.imageTint >> shift) & 255u;
                    color |= ((channel * tint + 127) / 255) << shift;
                }
                quad.colour = color;
            }
        }
        return quads;
    }

    const gui::GuiInterpreter& interpreter_;
    GuiTextures& textures_;
    GuiFonts& fonts_;
    const Viewport& viewport_;
    gui::GuiFontSource fontSource_;
    gui::GuiDrawListContext draw_;
    bool animated_ = false;
    std::vector<gui::GuiDrawQuad> quads_;
    std::vector<std::pair<std::size_t, Affine>> transforms_;
};

}
