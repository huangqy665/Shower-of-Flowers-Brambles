#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

#include "gui_text_publisher.hpp"
#include "query_evaluator.hpp"
#include "standalone_session.hpp"

namespace dillen::tests {

template<class Compile, class Evaluate>
bool CheckMapProjectionCases(const host::StandaloneSession& session, Compile&& compile, Evaluate&& evaluate,
    std::string& message)
{
    using Asset = presentation_contract::PresentationAsset;
    using Value = kernel::MechanismValue;
    using Object = Value::Object;
    using Integer = std::int64_t;

    const auto findAsset = [&](const char* name) -> const Asset* {
        for (const auto& asset : session.PresentationAssets())
            if (asset.canonicalName == name) return &asset;
        message = std::string("missing session presentation asset: ") + name;
        return nullptr;
    };
    const auto* layer = findAsset("dillen.presentation.map_labels.province");
    if (!layer) return false;
    const auto* visibility = findAsset("dillen.assembly.map.label_visibility");
    if (!visibility) return false;

    kernel::CompiledQueryBinding fade;
    if (!compile("map.labels.fade", fade)) return false;

    const auto number = [](const std::string& text) -> std::optional<double> {
        double value{};
        const auto* end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
        return value;
    };
    const auto duration = [&](const char* key) -> std::optional<double> {
        const auto found = layer->properties.find(key);
        return found == layer->properties.end() ? std::nullopt : number(found->second);
    };
    const auto bound = [&](const char* key) -> std::optional<double> {
        if (layer->content.size() != 1) return std::nullopt;
        const auto& band = layer->content.front();
        if (band.key != "band" || !band.block) return std::nullopt;
        for (const auto& field : band.children)
            if (field.key == key && !field.block) return number(field.value);
        return std::nullopt;
    };
    const auto minimum = bound("distance_min"), maximum = bound("distance_max");
    const auto fadeIn = duration("fade_in_milliseconds"), fadeOut = duration("fade_out_milliseconds");
    const auto filter = layer->properties.find("font_filter");
    if (filter == layer->properties.end() || filter->second != "nearest")
    { message = "province glyphs require nearest sampling"; return false; }
    if (layer->kind != "map_text_layer" || minimum != 0.0 || maximum != 0.07 || fadeIn != 1500.0 || fadeOut != 150.0)
    { message = "province label style: expected distance band [0, 0.07] and fade durations 1500/150 ms"; return false; }

    adapter::GuiTextPublisher labels;
    if (!labels.Bind({*visibility}, message)) return false;
    presentation::gui::GuiDataRegistry data;
    data.Set("map.band.distance_min", *minimum);
    data.Set("map.band.distance_max", *maximum);
    data.Set("map.labels.invalid_sources", 0);

    struct Frame {
        const char* name;
        double distance;
        Integer time;
        bool inBand;
        Integer units;
        const char* policy;
    };
    const double outside = std::nextafter(*maximum, 1.0);
    const Frame frames[] = {
        {"initial at lower endpoint", 0.0, 100, true, 0, "clear"},
        {"half fade-in", 0.035, 850, true, 112500, "candidates"},
        {"exit just above upper endpoint", outside, 1600, false, 225000, "retained"},
        {"reenter at upper endpoint", 0.07, 1675, true, 112500, "candidates"},
        {"clock rewind", 0.07, 1650, true, 112500, "candidates"},
        {"exit below lower endpoint after saturation", -0.000001, 3300, false, 225000, "retained"},
        {"last millisecond of fade-out", outside, 3449, false, 1500, "retained"},
        {"fade-out endpoint", outside, 3450, false, 0, "clear"},
        {"stay outside after fade-out", outside, 3600, false, 0, "clear"},
    };
    bool initialized = false, previousInBand = true;
    Integer previousUnits = 0, previousTime = 0;
    for (const auto& frame : frames)
    {
        const auto result = evaluate(fade, Object{
            {"initialized", Value(initialized)}, {"previous_in_band", Value(previousInBand)},
            {"previous_units", Value(previousUnits)}, {"previous_ms", Value(previousTime)}, {"now_ms", Value(frame.time)},
            {"fade_in_ms", Value(static_cast<Integer>(*fadeIn))}, {"fade_out_ms", Value(static_cast<Integer>(*fadeOut))}});
        const std::string context = std::string("map labels (") + frame.name + "): ";
        if (!result || result.items.size() != 1)
        { message = context + "expected one fade result: " + result.message; return false; }
        const auto* row = std::get_if<Object>(&result.items.front().value.data);
        const auto* scale = row ? row->get("scale") : nullptr;
        const auto* opacity = row ? row->get("opacity_units") : nullptr;
        const auto* units = opacity ? std::get_if<Integer>(&opacity->data) : nullptr;
        if (!scale || *scale != Value(Integer{225000}) || !units || *units != frame.units)
        { message = context + "expected opacity_units/scale = " + std::to_string(frame.units) + "/225000"; return false; }

        data.Set("map.frame.distance", frame.distance);
        data.Set("map.labels.fade.opacity_units", *units);
        labels.Publish(data, {});
        const auto inBand = data.ResolveText("map.labels.in_band");
        const auto policy = data.ResolveText("map.labels.row_policy");
        if (inBand != (frame.inBand ? "yes" : "no") || policy != frame.policy)
        { message = context + "unexpected in_band/row_policy: '" + inBand + "'/'" + policy + "'"; return false; }

        initialized = true;
        previousInBand = inBand == "yes";
        previousUnits = *units;
        previousTime = frame.time;
    }
    return true;
}

}
