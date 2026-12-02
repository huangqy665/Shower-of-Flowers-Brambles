#pragma once

#include "query_evaluator.hpp"

#include <cmath>
#include <iomanip>
#include <locale>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace dillen::apps {

struct DiplomacyVictoryPoints
{
    struct Territory
    {
        double total = 0, held = 0, unaccounted = 0;

        std::optional<double> HeldShare() const
        {
            if (total <= 0 || unaccounted != 0) return {};
            return held / total;
        }
    };

    std::map<kernel::EntityId, Territory> territories;
    std::map<std::string, double> factions;
    double world = 0;

    template<class Read>
    void Refresh(const runtime::QueryEvaluationResult& provinces, const std::string& member, const Read& read)
    {
        DiplomacyVictoryPoints next;
        for (const auto& item : provinces.items)
        {
            const auto* amounts = std::get_if<kernel::MechanismValue::Object>(&item.value.data);
            if (!amounts || !amounts->count(member)) throw std::runtime_error("Victory point query did not return its declared member");
            const auto& number = amounts->at(member).data;
            const auto* decimal = std::get_if<double>(&number);
            const auto* integer = std::get_if<std::int64_t>(&number);
            if (!decimal && !integer) throw std::runtime_error("Non-numeric province victory points");
            const double points = decimal ? *decimal : static_cast<double>(*integer);
            if (!std::isfinite(points) || points < 0) throw std::runtime_error("Invalid province victory points");
            if (!points) continue;
            next.world += points;
            const kernel::EntityId province{item.subject.id};
            const auto owner = read(province, "diplomacy.victory.owner");
            if (!owner.items.empty())
            {
                const auto country = owner.items.front().subject.id;
                auto& territory = next.territories[kernel::EntityId{country}];
                territory.total += points;
                const auto controller = read(province, "diplomacy.controller");
                if (!controller.items.empty())
                {
                    if (controller.items.front().subject.id == country) territory.held += points;
                }
                else if (read(province, "diplomacy.victory.rebel_controller").items.empty())
                    territory.unaccounted += points;
            }
            const auto faction = read(province, "diplomacy.victory.faction");
            if (!faction.items.empty()) next.factions[std::get<std::string>(faction.items.front().value.data)] += points;
        }
        *this = std::move(next);
    }

    static std::string FactionTip(std::string_view format, const std::string& name, double points, double total)
    {
        if (format.empty() || total <= 0) return {};
        const auto number = [](double value, int precision) {
            std::ostringstream out;
            out.imbue(std::locale::classic());
            out << std::fixed << std::setprecision(precision) << value;
            return out.str();
        };
        const std::map<std::string_view, std::string> tokens{{"WHO", name}, {"PERCENT", number(points * 100 / total, 2)},
            {"OUR", number(points, points == std::floor(points) ? 0 : 2)}, {"TOTAL", number(total, total == std::floor(total) ? 0 : 2)}};
        std::string text;
        for (std::size_t offset = 0; offset < format.size();)
        {
            const auto begin = format.find('$', offset);
            text += format.substr(offset, begin == std::string_view::npos ? begin : begin - offset);
            if (begin == std::string_view::npos) break;
            const auto end = format.find('$', begin + 1);
            if (end == std::string_view::npos) return {};
            const auto token = tokens.find(format.substr(begin + 1, end - begin - 1));
            if (token == tokens.end()) return {};
            text += token->second;
            offset = end + 1;
        }
        return text;
    }
};

}
