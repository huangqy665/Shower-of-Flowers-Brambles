#include "gui_draw_list.hpp"
#include "gui_runtime.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace dillen::presentation::gui {

namespace {

std::string Lower(std::string value)
{
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        }
    );
    return value;
}

std::uint8_t Channel(float value)
{
    const float clamped = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    return static_cast<std::uint8_t>(std::lround(clamped * 255.0f));
}

// 0xAABBGGRR, matching what presentation's overlay path already uploads.
std::uint32_t Colour(float red, float green, float blue, float alpha)
{
    return static_cast<std::uint32_t>(Channel(red))
        | (static_cast<std::uint32_t>(Channel(green)) << 8)
        | (static_cast<std::uint32_t>(Channel(blue)) << 16)
        | (static_cast<std::uint32_t>(Channel(alpha)) << 24);
}

}

GuiScaleMode ResolveScaleMode(std::string_view value)
{
    const std::string normalized = Lower(std::string(value));
    if (normalized == "center" || normalized == "none")
    {
        return GuiScaleMode::Center;
    }
    if (normalized == "contain"
        || normalized == "preserve"
        || normalized == "preserveaspect"
        || normalized == "aspect")
    {
        return GuiScaleMode::Contain;
    }
    return GuiScaleMode::Stretch;
}

void FitSlicePair(
    int total,
    int requestedFirst,
    int requestedSecond,
    int& first,
    int& second
)
{
    requestedFirst = std::max(0, requestedFirst);
    requestedSecond = std::max(0, requestedSecond);
    if (total <= 0)
    {
        first = 0;
        second = 0;
        return;
    }
    const int requestedTotal = requestedFirst + requestedSecond;
    // Both margins fit: keep them exactly, so a nine-slice border is drawn at
    // its authored thickness whenever there is room for it.
    if (requestedTotal <= total)
    {
        first = requestedFirst;
        second = requestedSecond;
        return;
    }
    if (requestedTotal <= 0)
    {
        first = 0;
        second = 0;
        return;
    }
    // They do not fit: scale both down in proportion. The second takes the
    // remainder rather than being rounded independently, so the pair sums to
    // exactly `total` and no one-pixel gap opens between patches.
    const double scale =
        static_cast<double>(total) / static_cast<double>(requestedTotal);
    first = static_cast<int>(std::lround(requestedFirst * scale));
    first = std::clamp(first, 0, total);
    second = total - first;
}

GuiRect ContainRect(
    const GuiRect& target,
    int sourceWidth,
    int sourceHeight
)
{
    if (target.width <= 0 || target.height <= 0
        || sourceWidth <= 0 || sourceHeight <= 0)
    {
        return target;
    }
    const double scale = std::min(
        static_cast<double>(target.width) / static_cast<double>(sourceWidth),
        static_cast<double>(target.height) / static_cast<double>(sourceHeight)
    );
    const int width =
        std::max(1, static_cast<int>(std::lround(sourceWidth * scale)));
    const int height =
        std::max(1, static_cast<int>(std::lround(sourceHeight * scale)));
    return {
        target.x + (target.width - width) / 2,
        target.y + (target.height - height) / 2,
        width,
        height
    };
}

std::vector<GuiSlicePatch> SliceNine(
    const GuiRect& sourceFrame,
    const GuiRect& target,
    const GuiNineSliceInsets& insets
)
{
    std::vector<GuiSlicePatch> patches;
    if (sourceFrame.width <= 0 || sourceFrame.height <= 0
        || target.width <= 0 || target.height <= 0)
    {
        return patches;
    }
    // The source margins are fitted to the SOURCE first, then the destination
    // margins are fitted to the destination using the already-fitted source
    // ones. Doing it in that order is what keeps a border from being scaled
    // twice when the frame is smaller than the insets ask for.
    int sourceLeft = 0;
    int sourceRight = 0;
    int sourceTop = 0;
    int sourceBottom = 0;
    FitSlicePair(
        sourceFrame.width, insets.left, insets.right, sourceLeft, sourceRight);
    FitSlicePair(
        sourceFrame.height, insets.top, insets.bottom, sourceTop, sourceBottom);

    int destinationLeft = 0;
    int destinationRight = 0;
    int destinationTop = 0;
    int destinationBottom = 0;
    FitSlicePair(
        target.width, sourceLeft, sourceRight,
        destinationLeft, destinationRight);
    FitSlicePair(
        target.height, sourceTop, sourceBottom,
        destinationTop, destinationBottom);

    const int sourceX[4] = {
        sourceFrame.x,
        sourceFrame.x + sourceLeft,
        sourceFrame.x + sourceFrame.width - sourceRight,
        sourceFrame.x + sourceFrame.width
    };
    const int sourceY[4] = {
        sourceFrame.y,
        sourceFrame.y + sourceTop,
        sourceFrame.y + sourceFrame.height - sourceBottom,
        sourceFrame.y + sourceFrame.height
    };
    const int destinationX[4] = {
        target.x,
        target.x + destinationLeft,
        target.x + target.width - destinationRight,
        target.x + target.width
    };
    const int destinationY[4] = {
        target.y,
        target.y + destinationTop,
        target.y + target.height - destinationBottom,
        target.y + target.height
    };

    patches.reserve(9);
    for (int row = 0; row < 3; ++row)
    {
        for (int column = 0; column < 3; ++column)
        {
            const GuiRect source{
                sourceX[column],
                sourceY[row],
                sourceX[column + 1] - sourceX[column],
                sourceY[row + 1] - sourceY[row]
            };
            const GuiRect destination{
                destinationX[column],
                destinationY[row],
                destinationX[column + 1] - destinationX[column],
                destinationY[row + 1] - destinationY[row]
            };
            // A frame narrower than its own insets collapses some patches to
            // nothing. Omitted rather than emitted empty, so a backend never
            // has to special-case a zero-area quad.
            if (source.width <= 0 || source.height <= 0
                || destination.width <= 0 || destination.height <= 0)
            {
                continue;
            }
            patches.push_back({source, destination});
        }
    }
    return patches;
}

namespace {

bool ChartNumber(const GuiListItem& row, const std::string& field, double& output)
{
    const auto found = row.fields.find(field);
    if (found == row.fields.end()) return false;
    if (const auto* number = std::get_if<double>(&found->second)) output = *number;
    else if (const auto* integer = std::get_if<std::int64_t>(&found->second)) output = static_cast<double>(*integer);
    else return false;
    return std::isfinite(output);
}

bool EmitChart(const GuiChartResource& chart, const GuiRenderCommand& command,
    std::vector<GuiDrawQuad>& output)
{
    const auto& widget = *command.widget;
    const auto& rect = widget.rect;
    if (!widget.chartData || widget.chartData->items.size() > 4096 || rect.width <= 0 || rect.height <= 0
        || rect.width > 1024 || rect.height > 1024 || chart.lineWidth < 1 || chart.lineWidth > 32) return false;
    struct Sample { double value, vertical; std::uint32_t color; };
    std::vector<Sample> samples;
    double total = 0;
    for (const auto& row : widget.chartData->items)
    {
        double value = 0, vertical = 0, color = 0;
        if (!ChartNumber(row, chart.kind == GuiChartKind::Pie ? "value" : "x", value)
            || !ChartNumber(row, "color", color) || color < 0 || color > 4294967295.0 || color != std::floor(color)) return false;
        if (chart.kind == GuiChartKind::Pie)
        {
            if (value < 0) return false;
            total += value;
        }
        else if (!ChartNumber(row, "y", vertical) || value < 0 || value > 1 || vertical < 0 || vertical > 1
            || (!samples.empty() && value < samples.back().value)) return false;
        samples.push_back({value, vertical, static_cast<std::uint32_t>(color)});
    }
    if (samples.size() > 4096 || (chart.kind == GuiChartKind::Pie && (!std::isfinite(total) || total <= 0))) return false;
    std::vector<GuiDrawQuad> candidate;
    const auto append = [&](int left, int top, int width, int height, std::uint32_t color) {
        if (candidate.size() >= 16384) return false;
        GuiDrawQuad quad;
        quad.destination = {left, top, width, height};
        quad.colour = (color & 0x00FFFFFFu) | (static_cast<std::uint32_t>(Channel(((color >> 24) / 255.0f) * widget.opacity)) << 24);
        quad.clip = rect;
        if (widget.hasClipRect)
        {
            const auto right = std::min(rect.x + rect.width, widget.clipRect.x + widget.clipRect.width);
            const auto bottom = std::min(rect.y + rect.height, widget.clipRect.y + widget.clipRect.height);
            quad.clip.x = std::max(rect.x, widget.clipRect.x);
            quad.clip.y = std::max(rect.y, widget.clipRect.y);
            quad.clip.width = std::max(0, right - quad.clip.x);
            quad.clip.height = std::max(0, bottom - quad.clip.y);
        }
        quad.hasClip = true;
        quad.zOrder = command.zOrder;
        quad.order = command.order;
        candidate.push_back(std::move(quad));
        return true;
    };
    if (chart.kind == GuiChartKind::Pie)
    {
        std::vector<double> ends;
        double end = 0;
        for (const auto& sample : samples) ends.push_back(end += sample.value / total);
        for (int row = 0; row < rect.height; ++row)
        {
            const double vertical = 1 - (row + 0.5) * 2 / rect.height;
            const double half = std::sqrt(std::max(0.0, 1 - vertical * vertical));
            const int left = std::max(0, static_cast<int>(std::ceil((1 - half) * rect.width / 2 - 0.5)));
            const int right = std::min(rect.width - 1, static_cast<int>(std::floor((1 + half) * rect.width / 2 - 0.5)));
            int begin = left;
            std::uint32_t previous = 0;
            for (int column = left; column <= right; ++column)
            {
                double angle = std::atan2(vertical, (column + 0.5) * 2 / rect.width - 1) / 6.2831853071795864769;
                if (angle < 0) angle += 1;
                const auto found = std::upper_bound(ends.begin(), ends.end(), angle);
                const auto index = std::min(static_cast<std::size_t>(found - ends.begin()), samples.size() - 1);
                const auto color = samples[index].color;
                if (column > left && color != previous)
                {
                    if (!append(rect.x + begin, rect.y + row, column - begin, 1, previous)) return false;
                    begin = column;
                }
                previous = color;
            }
            if (right >= begin && !append(rect.x + begin, rect.y + row, right - begin + 1, 1, previous)) return false;
        }
    }
    else
    {
        if (!chart.transparent && !append(rect.x, rect.y, rect.width, rect.height, 0xFF000000u)) return false;
        if (chart.outline)
        {
            if (!append(rect.x, rect.y, rect.width, 1, 0xFFFFFFFFu)
                || !append(rect.x, rect.y + rect.height - 1, rect.width, 1, 0xFFFFFFFFu)
                || !append(rect.x, rect.y, 1, rect.height, 0xFFFFFFFFu)
                || !append(rect.x + rect.width - 1, rect.y, 1, rect.height, 0xFFFFFFFFu)) return false;
        }
        for (std::size_t index = 1; index < samples.size(); ++index)
        {
            const auto& first = samples[index - 1];
            const auto& second = samples[index];
            const double deltaX = (second.value - first.value) * (rect.width - 1);
            const double deltaY = (first.vertical - second.vertical) * (rect.height - 1);
            const int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::abs(deltaX), std::abs(deltaY)))));
            for (int step = 0; step <= steps; ++step)
            {
                const int horizontal = rect.x + static_cast<int>(std::lround(first.value * (rect.width - 1) + deltaX * step / steps));
                const int vertical = rect.y + static_cast<int>(std::lround((1 - first.vertical) * (rect.height - 1) + deltaY * step / steps));
                if (!append(horizontal - chart.lineWidth / 2, vertical - chart.lineWidth / 2,
                    chart.lineWidth, chart.lineWidth, second.color)) return false;
            }
        }
    }
    output.insert(output.end(), std::make_move_iterator(candidate.begin()), std::make_move_iterator(candidate.end()));
    return true;
}

void EmitTexturedProgress(const ProgressBarResource& bar, const GuiRenderCommand& command,
    const GuiDrawListContext& context, std::vector<GuiDrawQuad>& output, GuiDrawListReport& report)
{
    const auto& widget = *command.widget;
    if (widget.definition->valueSource.empty() || !widget.progressValue) return;
    const double value = *widget.progressValue;
    if (!(value >= 0.0 && value <= 1.0)) return;
    if (!bar.HasTexturePair() || !context.textureFile) { ++report.unresolvedTexture; return; }
    GuiRect firstSource{}, secondSource{};
    const auto first = context.textureFile(bar.textureFile1, firstSource.width, firstSource.height);
    const auto second = context.textureFile(bar.textureFile2, secondSource.width, secondSource.height);
    if (first.empty() || second.empty() || firstSource.width <= 0 || firstSource.height <= 0
        || secondSource.width <= 0 || secondSource.height <= 0) { ++report.unresolvedTexture; return; }

    auto target = widget.rect;
    if (target.width <= 0) target.width = bar.width;
    if (target.height <= 0) target.height = bar.height;
    const int extent = bar.horizontal ? target.width : target.height;
    const int filled = static_cast<int>(std::lround(value * extent));
    const auto& transform = widget.transform;
    const bool transformed = transform.rotationDegrees != 0 || transform.scaleX != 1
        || transform.scaleY != 1 || transform.flipX || transform.flipY;
    const auto emit = [&](const std::string& texture, const GuiRect& source, int offset, int length) {
        if (length <= 0) return;
        auto clip = target;
        if (bar.horizontal) { clip.x += offset; clip.width = length; }
        else { clip.y += offset; clip.height = length; }
        if (widget.hasClipRect && !transformed)
        {
            const auto& parent = widget.clipRect;
            const int right = std::min(clip.x + clip.width, parent.x + parent.width);
            const int bottom = std::min(clip.y + clip.height, parent.y + parent.height);
            clip.x = std::max(clip.x, parent.x);
            clip.y = std::max(clip.y, parent.y);
            clip.width = right - clip.x;
            clip.height = bottom - clip.y;
            if (clip.width <= 0 || clip.height <= 0) return;
        }
        GuiDrawQuad quad;
        quad.texture = texture;
        quad.source = source;
        quad.destination = target;
        quad.hasClip = true;
        quad.clip = clip;
        if (transformed)
        {
            const int pixels = bar.horizontal ? source.width : source.height;
            const auto texel = [&](int position) {
                return static_cast<int>(std::lround(static_cast<double>(position) * pixels / extent));
            };
            const int begin = std::min(pixels - 1, texel(offset));
            const int span = std::max(1, texel(offset + length) - begin);
            if (bar.horizontal) { quad.source.x += begin; quad.source.width = span; }
            else { quad.source.y += begin; quad.source.height = span; }
            quad.destination = clip;
            quad.hasClip = widget.hasClipRect;
            quad.clip = widget.clipRect;
        }
        quad.colour = Colour(1.0f, 1.0f, 1.0f, widget.opacity);
        quad.zOrder = command.zOrder;
        quad.order = command.order;
        output.push_back(std::move(quad));
        ++report.quads;
    };
    const bool reverse = widget.definition->fillFromEnd;
    emit(first, firstSource, reverse ? extent - filled : 0, filled);
    emit(second, secondSource, reverse ? 0 : filled, extent - filled);
}

// Emits the one-to-nine quads a sprite draw becomes.
void EmitSprite(
    const GuiInterpreter& interpreter,
    const GuiRenderCommand& command,
    const std::string& spriteName,
    std::uint32_t colour,
    const GuiDrawListContext& context,
    std::vector<GuiDrawQuad>& output,
    GuiDrawListReport& report
)
{
    const GuiResolvedWidget& widget = *command.widget;
    const WidgetDefinition& definition = *widget.definition;
    const SpriteResource* resource = interpreter.FindSprite(spriteName);
    if (resource == nullptr)
    {
        ++report.unresolvedTexture;
        return;
    }
    // A masked shield is a flag plus a mask that cuts it to a shape. One
    // sampler cannot do that, and drawing the first page alone would put a
    // square flag where a shield belongs -- a wrong picture rather than a
    // missing one. Counted as unsupported so the gap is visible.
    if (!resource->maskFile.empty())
    {
        ++report.unsupportedType;
        return;
    }
    GuiColourEffect effect;
    if (!resource->effectFile.empty())
    {
        auto state = widget.enabled ? GuiVisualState::Up : GuiVisualState::Disabled;
        const auto matches = [&](const GuiResolvedWidget& snapshot) {
            return snapshot.definition == widget.definition && snapshot.listName == widget.listName
                && snapshot.listItemId == widget.listItemId && snapshot.listIndex == widget.listIndex;
        };
        if (widget.enabled && context.inputState && command.type == GuiRenderCommandType::Button)
        {
            const auto& input = *context.inputState;
            const bool hovered = !input.hoveredKey.empty() && matches(input.hoveredSnapshot);
            if (hovered) state = !input.pressedKey.empty() && matches(input.pressedSnapshot)
                ? GuiVisualState::Down : GuiVisualState::Over;
        }
        if (context.spriteEffect)
        {
            if (!context.spriteEffect(*resource, state, effect))
            {
                ++report.unresolvedEffect;
                return;
            }
        }
        else
        {
            ++report.unresolvedEffect;
        }
    }
    if (!widget.enabled && definition.disabledGrayscale && !effect.grayscale)
        effect.ApplyGrayscale();
    int textureWidth = 0;
    int textureHeight = 0;
    if (!context.textureSize
        || !context.textureSize(spriteName, textureWidth, textureHeight)
        || textureWidth <= 0
        || textureHeight <= 0)
    {
        ++report.unresolvedTexture;
        return;
    }

    const int frame = ResolveSpriteFrameIndex(
        *resource, definition, context.animationTimeMilliseconds,
        widget.sourcedFrame, widget.sourcedFrame > 0);
    GuiRect sourceFrame = ResolveSpriteFrameSourceRect(
        *resource, textureWidth, textureHeight, frame);
    if (sourceFrame.width <= 0 || sourceFrame.height <= 0)
    {
        ++report.unresolvedTexture;
        return;
    }

    GuiRect target = widget.rect;
    // A widget with no authored size takes the sprite's. This is why the
    // texture size has to be known before the destination is: the two are not
    // independent.
    if (target.width <= 0)
    {
        target.width = sourceFrame.width;
    }
    if (target.height <= 0)
    {
        target.height = sourceFrame.height;
    }
    // A numeric `scale` multiplies whatever size the widget would otherwise
    // draw at, anchored at its position. The corpus only ever writes it on
    // widgets with no size of their own -- `scale = 0.7` on a portrait slot --
    // so in practice this is "the sprite at seven tenths". Applying it to an
    // authored size as well is the least surprising extension rather than a
    // second rule.
    if (definition.scaleFactor > 0.0f)
    {
        target.width = std::max(1, static_cast<int>(std::lround(
            target.width * static_cast<double>(definition.scaleFactor))));
        target.height = std::max(1, static_cast<int>(std::lround(
            target.height * static_cast<double>(definition.scaleFactor))));
    }

    const auto push = [&](const GuiRect& source, const GuiRect& destination)
    {
        GuiDrawQuad quad;
        quad.destination = destination;
        quad.source = source;
        quad.texture = spriteName;
        quad.colour = colour;
        quad.clip = widget.clipRect;
        quad.hasClip = widget.hasClipRect;
        quad.zOrder = command.zOrder;
        quad.order = command.order;
        quad.effect = effect;
        output.push_back(std::move(quad));
        ++report.quads;
    };

    // Nine-slice wins over scale mode, which is the original renderer's rule
    // and the sensible one: an authored border says how the sprite stretches,
    // and a scale mode would be a second, contradictory answer.
    //
    // The insets may come from the WIDGET or from the SPRITE. A
    // corneredTileSpriteType declares its own corners -- that is what the type
    // is for -- so a dialog frame keeps its borders without every widget that
    // uses it repeating them. The widget's own insets win when it has any,
    // because an author who wrote them meant them.
    const GuiNineSliceInsets& insets = definition.nineSlice.Enabled()
        ? definition.nineSlice
        : resource->cornerInsets;
    if (insets.Enabled())
    {
        for (const GuiSlicePatch& patch :
            SliceNine(sourceFrame, target, insets))
        {
            push(patch.source, patch.destination);
        }
        return;
    }

    switch (ResolveScaleMode(definition.scaleMode))
    {
    case GuiScaleMode::Contain:
        push(sourceFrame,
            ContainRect(target, sourceFrame.width, sourceFrame.height));
        return;
    case GuiScaleMode::Center:
    {
        const int visibleWidth = std::min(target.width, sourceFrame.width);
        const int visibleHeight = std::min(target.height, sourceFrame.height);
        if (visibleWidth <= 0 || visibleHeight <= 0)
        {
            return;
        }
        // Bigger than the widget: crop from the middle of the texture.
        // Smaller: centre it in the widget. Both at once when one axis is
        // bigger and the other smaller, which is why each is a max(0, ...).
        const GuiRect source{
            sourceFrame.x
                + std::max(0, (sourceFrame.width - visibleWidth) / 2),
            sourceFrame.y
                + std::max(0, (sourceFrame.height - visibleHeight) / 2),
            visibleWidth,
            visibleHeight
        };
        const GuiRect destination{
            target.x + std::max(0, (target.width - visibleWidth) / 2),
            target.y + std::max(0, (target.height - visibleHeight) / 2),
            visibleWidth,
            visibleHeight
        };
        push(source, destination);
        return;
    }
    case GuiScaleMode::Stretch:
    default:
        push(sourceFrame, target);
        return;
    }
}

}

std::vector<GuiDrawQuad> BuildGuiDrawList(
    const GuiInterpreter& interpreter,
    const std::vector<GuiRenderCommand>& commands,
    const GuiDrawListContext& context,
    GuiDrawListReport& report
)
{
    report = {};
    std::vector<GuiDrawQuad> output;
    output.reserve(commands.size());

    for (const GuiRenderCommand& command : commands)
    {
        if (command.widget == nullptr || command.widget->definition == nullptr)
        {
            continue;
        }
        const GuiResolvedWidget& widget = *command.widget;
        const WidgetDefinition& definition = *widget.definition;

        if (command.type == GuiRenderCommandType::Image || command.type == GuiRenderCommandType::ProgressBar)
        {
            const auto& name = widget.spriteName.empty() ? definition.spriteName : widget.spriteName;
            if (const auto* chart = interpreter.FindChart(name))
            {
                const auto count = output.size();
                if (!EmitChart(*chart, command, output)) ++report.invalidChartData;
                report.quads += output.size() - count;
                continue;
            }
            if (const auto* bar = interpreter.FindProgressBar(name))
            {
                EmitTexturedProgress(*bar, command, context, output, report);
                continue;
            }
        }
        switch (command.type)
        {
        case GuiRenderCommandType::WindowFrame:
            EmitSprite(
                interpreter,
                command,
                definition.frameSpriteName,
                Colour(1.0f, 1.0f, 1.0f, widget.opacity),
                context,
                output,
                report
            );
            break;
        case GuiRenderCommandType::Image:
            EmitSprite(
                interpreter,
                command,
                widget.spriteName.empty() ? definition.spriteName : widget.spriteName,
                Colour(1.0f, 1.0f, 1.0f, widget.opacity),
                context,
                output,
                report
            );
            break;
        case GuiRenderCommandType::Button:
        {
            // A disabled button is dimmed rather than hidden, by two separate
            // authored factors: brightness multiplies the colour and opacity
            // multiplies the alpha. Keeping them separate matters -- a sprite
            // dimmed only by alpha shows whatever is behind it, which for a
            // button on a panel edge reads as a hole.
            const float brightness =
                widget.enabled ? 1.0f : definition.disabledBrightness;
            const float alpha = widget.opacity
                * (widget.enabled ? 1.0f : definition.disabledOpacity);
            EmitSprite(
                interpreter,
                command,
                widget.spriteName.empty() ? definition.spriteName : widget.spriteName,
                Colour(brightness, brightness, brightness, alpha),
                context,
                output,
                report
            );
            break;
        }
        case GuiRenderCommandType::ColorBox:
        {
            GuiDrawQuad quad;
            quad.destination = widget.rect;
            quad.colour = Colour(
                definition.textColor[0],
                definition.textColor[1],
                definition.textColor[2],
                widget.opacity
            );
            quad.clip = widget.clipRect;
            quad.hasClip = widget.hasClipRect;
            quad.zOrder = command.zOrder;
            quad.order = command.order;
            output.push_back(std::move(quad));
            ++report.quads;
            break;
        }
        case GuiRenderCommandType::Text:
            // Drawn from the interpreter's own GuiTextCommand list by whoever
            // holds a font atlas. Not counted as unsupported: it is another
            // list, not a gap.
            break;
        case GuiRenderCommandType::ProgressBar:
        case GuiRenderCommandType::ScrollBar:
        case GuiRenderCommandType::IndexedMap:
        case GuiRenderCommandType::Custom:
            ++report.unsupportedType;
            break;
        }
    }
    return output;
}

}
