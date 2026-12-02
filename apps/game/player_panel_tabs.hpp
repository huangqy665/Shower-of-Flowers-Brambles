#pragma once

#include <tuple>

#include "economy_panels.hpp"
#include "division_designer.hpp"
#include "government_panels.hpp"
#include "theatre_ledger_panels.hpp"
#include "war_statistics_panel.hpp"

namespace dillen::apps {

class PlayerPanelTabs
{
public:
    static std::vector<host::StandaloneSourceLayerConfig> SourceLayers()
    {
        std::vector<host::StandaloneSourceLayerConfig> result;
        for (auto layers : {EconomyPanels::SourceLayers(), GovernmentPanels::SourceLayers(), TheatreLedgerPanels::SourceLayers()})
            for (auto& layer : layers)
            {
                if (layer.name == "player_native_theatre_ledger") layer.includePatterns.push_back("war_statistics_*.dasset");
                result.push_back(std::move(layer));
            }
        return result;
    }
    bool Open(const std::string& name, PlayerFrontend& ui, host::StandaloneSession& session, kernel::EntityId player)
    {
        const bool toggleOff = name == WarStatisticsPanel::Action && std::get<WarStatisticsPanel>(panels_).IsOpen();
        Close();
        if (toggleOff) return true;
        return std::apply([&](auto&... panel) { return (panel.Open(name, ui, session, player) || ...); }, panels_);
    }
    bool RouteWarStatisticsInput(const SDL_Event& event, SDL_Window* shell, PlayerFrontend& ui, bool playable)
    {
        return std::get<WarStatisticsPanel>(panels_).RouteInput(event, shell, ui, playable);
    }
    void SetWarStatisticsRingReader(war_statistics::RingReader reader)
    {
        std::get<WarStatisticsPanel>(panels_).SetRingReader(std::move(reader));
    }
    bool IsOpen() const
    {
        return std::apply([](const auto&... panel) { return (panel.IsOpen() || ...); }, panels_);
    }
    kernel::EntityId TakeFocusProvince() { return std::get<TheatreLedgerPanels>(panels_).TakeFocusProvince(); }
    bool BackFromProductionBuilder()
    {
        if (division_.IsOpen()) { division_.Close(); return true; }
        return std::get<EconomyPanels>(panels_).BackFromProductionBuilder();
    }
    void CancelDrag()
    {
        auto& economy = std::get<EconomyPanels>(panels_);
        economy.CancelProductionDrag();
        economy.CancelResearchDrag();
    }
    std::optional<std::string> Tooltip(const presentation::gui::GuiResolvedWidget& widget) const
    {
        return std::get<GovernmentPanels>(panels_).Tooltip(widget);
    }
    void Close() { division_.Close(); std::apply([](auto&... panel) { (panel.Close(), ...); }, panels_); }
    bool Handle(const presentation::gui::GuiActionEvent& event, PlayerFrontend& ui, host::StandaloneSession& session, kernel::EntityId player)
    {
        if (division_.IsOpen()) return division_.Handle(event, ui, session, player);
        if (event.action == "division.open")
            return std::get<EconomyPanels>(panels_).ShowsProductionHome() && event.sourceWidgetName == "build_division_button"
                && event.widget && event.widget->enabled && event.widget->visible && division_.Handle(event, ui, session, player);
        return std::apply([&](auto&... panel) { return ((panel.IsOpen() && panel.Handle(event, ui, session, player)) || ...); }, panels_);
    }
    bool Scroll(int horizontal, int vertical, int delta)
    {
        if (division_.IsOpen()) return division_.Scroll(horizontal, vertical, delta);
        return std::apply([&](auto&... panel) { return ((panel.IsOpen() && panel.Scroll(horizontal, vertical, delta)) || ...); }, panels_);
    }
    void Append(PlayerFrontend& ui, host::StandaloneSession& session, kernel::EntityId player)
    {
        const auto first = ui.extraText.size();
        if (division_.IsOpen()) { division_.Append(ui, session, player); ui.PreparePanelText(first); return; }
        auto append = [&](auto& panel) { if (panel.IsOpen()) panel.Append(ui, session, player); };
        std::apply([&](auto&... panel) { (append(panel), ...); }, panels_);
        ui.PreparePanelText(first);
    }
private:
    DivisionDesigner division_;
    std::tuple<EconomyPanels, GovernmentPanels, TheatreLedgerPanels, WarStatisticsPanel> panels_;
};

}
