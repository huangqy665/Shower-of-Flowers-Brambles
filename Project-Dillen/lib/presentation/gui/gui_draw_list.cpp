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
    const auto emit = [&](const std::string& texture, const GuiRect& source, int offset, int length) {
        if (length <= 0) return;
        auto clip = target;
        if (bar.horizontal) { clip.x += offset; clip.width = length; }
        else { clip.y += offset; clip.height = length; }
        if (widget.hasClipRect)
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
