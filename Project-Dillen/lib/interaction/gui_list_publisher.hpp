#pragma once

#include <string>
#include <set>
#include <vector>
#include "gui_data.hpp"
#include "presentation_asset.hpp"

namespace dillen::adapter {

class GuiListPublisher
{
public:
    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message);
    std::set<std::string> ViewNames() const;
    bool Publish(presentation::gui::GuiDataRegistry& data, std::string& message) const;
private:
    struct Key
    {
        std::string field, fieldSource, directionSource;
        bool descending = false;
        bool emptyAsMissing = false;
        bool natural = false;
    };
    struct Merge
    {
        std::string source, rowField, columnField, valueField;
    };
    struct Group
    {
        std::string field, ordinal, include, letterCase, normalized;
    };
    struct Binding
    {
        std::string name, source, parent, collapsed, collapsedMatchField, collapsedMatchSource;
        std::string matchSource, matchCount;
        std::vector<std::string> requiredFlags;
        std::vector<Merge> merges;
        std::vector<Key> keys;
        bool preserveOrder = false;
        std::vector<Group> groups;
    };
    std::vector<Binding> bindings_;
};

}
