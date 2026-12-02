#include "gui_button_effect.hpp"

#include <fstream>
#include <iterator>

#include "package_content_digest.hpp"

namespace dillen::presentation {

gui::GuiColourEffect GuiButtonStateEffect::Sample(gui::GuiVisualState state) const
{
    gui::GuiColourEffect result;
    result.sampler = sampler;
    if (state == gui::GuiVisualState::Over) result.additive = {0.1f, 0.1f, 0.1f, 0.0f};
    if (state == gui::GuiVisualState::Down) result.additive = {-0.1f, -0.1f, -0.1f, 0.0f};
    if (state == gui::GuiVisualState::Disabled)
    {
        result.grayscale = true;
        result.grayscaleWeights = {0.212671f, 0.715160f, 0.072169f};
    }
    return result;
}

bool LoadGuiButtonStateEffect(const std::filesystem::path& path,
    GuiButtonStateEffect& effect, std::string& message)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        message = "gui.effect_missing: " + path.string();
        return false;
    }
    const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (!CompileGuiButtonStateEffect(bytes, effect, message))
    {
        message += ": " + path.string();
        return false;
    }
    return true;
}

bool CompileGuiButtonStateEffect(std::string_view bytes,
    GuiButtonStateEffect& effect, std::string& message)
{
    std::string normalized;
    normalized.reserve(bytes.size());
    for (std::size_t index = 0; index < bytes.size(); ++index)
    {
        if (bytes[index] != '\r' || index + 1 == bytes.size() || bytes[index + 1] != '\n')
            normalized.push_back(bytes[index]);
    }
    const auto digest = kernel::ComputeContentDigest(normalized);
    if (digest == "1055ced18078381bf39166489f8946b905601993001fb31baabf3846b1ee7ba0")
        effect.sampler = gui::GuiSampler::PointWrap;
    else if (digest == "703f492e74ea729ce5dc587df0bf1b601db528dedfcb309b53199ebb400f449c")
        effect.sampler = gui::GuiSampler::LinearWrap;
    else
    {
        message = "gui.effect_unsupported: unimplemented shader source";
        return false;
    }
    message.clear();
    return true;
}

}
