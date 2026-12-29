#include "desktop_model.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <utility>

#include "declared_session.hpp"
#include "desktop_map_projection.hpp"
#include "desktop_model_storage.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_binary_table.hpp"
#include "gui_command_router.hpp"
#include "gui_condition_binding.hpp"
#include "gui_console_binding.hpp"
#include "gui_list_publisher.hpp"
#include "gui_session_operations.hpp"
#include "gui_text_publisher.hpp"
#include "localisation_csv.hpp"
#include "native_interaction_panel.hpp"

namespace dillen::desktop {
namespace {

namespace fs = std::filesystem;
namespace gui = presentation::gui;
using Asset = presentation_contract::PresentationAsset;
using Assets = std::vector<Asset>;
using Panel = adapter::NativeInteractionPanel;
using Interaction = adapter::NativeInteractionBinding;
using Registry = gui::GuiDataRegistry;
using Action = gui::GuiActionContext;
using Names = std::set<std::string>;

bool Fail(std::string& message, std::string reason)
{
    message = std::move(reason);
    return false;
}

template<class Fields>
std::string Property(const Fields& fields, const std::string& key)
{
    const auto found = fields.find(key);
    return found == fields.end() ? std::string{} : found->second;
}

bool Inside(const fs::path& root, const fs::path& path)
{
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && !relative.has_root_path() && *relative.begin() != "..";
}

bool Relative(const fs::path& path)
{
    return !path.empty() && !path.has_root_path() && std::none_of(path.begin(), path.end(),
        [](const auto& part) { return part == ".." || part == "." || part.empty(); });
}

bool ReadSource(const fs::path& root, const fs::path& prefix, std::string name, std::size_t limit,
    std::string& bytes, std::string& message)
{
    std::replace(name.begin(), name.end(), '\\', '/');
    auto relative = fs::u8path(name);
    if (name.find(':') != std::string::npos || name.find('\0') != std::string::npos || !Relative(relative))
        return Fail(message, "invalid declared content path: " + name);
    if (!prefix.empty() && Inside(prefix, relative)) relative = relative.lexically_relative(prefix);
    std::error_code error;
    const auto path = fs::canonical(root / relative, error);
    if (error || !Inside(root, path) || !fs::is_regular_file(path, error))
        return Fail(message, "missing or outside contentRoot: " + name);
    const auto size = fs::file_size(path, error);
    if (error || size > limit) return Fail(message, "source exceeds declared read limit: " + name);
    std::ifstream input(path, std::ios::binary);
    if (!input) return Fail(message, "cannot open source: " + name);
    std::string candidate(static_cast<std::size_t>(size), '\0');
    if (!input.read(candidate.data(), static_cast<std::streamsize>(size)) || input.peek() != std::char_traits<char>::eof() || input.bad())
        return Fail(message, "source changed during read: " + name);
    bytes.swap(candidate);
    return true;
}

bool Budget(const Asset& view, const std::string& key, std::uint32_t& limit, std::string& message)
{
    const auto entry = view.properties.find(key);
    if (entry == view.properties.end()) return true;
    const auto& text = entry->second;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), limit);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || !limit)
        return Fail(message, view.canonicalName + ": invalid positive instruction limit " + key);
    return true;
}

bool SameSubjects(const Interaction::Subjects& before, const Interaction::Subjects& after)
{
    return before.size() == after.size() && std::equal(before.begin(), before.end(), after.begin(),
        [](const auto& left, const auto& right) {
            return left.first == right.first && left.second.kind == right.second.kind && left.second.id == right.second.id
                && left.second.type == right.second.type && left.second.value == right.second.value;
        });
}

void ReportPendingFailure(const Panel& panel, std::uint64_t sequence)
{
    if (panel.Eligibility().outcome == kernel::AlgorithmSemanticPredicateOutcome::Fault)
        std::cerr << "DESKTOP_PENDING_CHECK_FAILED sequence=" << sequence << ": " << panel.Message() << '\n';
}

void ReportQueryFailures(const adapter::GuiQueryPublisher& queries)
{
    if (!std::getenv("DILLEN_DESKTOP_PROFILE")) return;
    const auto inspect = [&](const auto& results) {
        for (const auto& result : results)
            if (result.second.status == runtime::QueryEvaluationStatus::Fault
                || result.second.status == runtime::QueryEvaluationStatus::BudgetExceeded)
            {
                std::cerr << "DESKTOP_QUERY_FAILED " << result.first << ": " << result.second.message << std::endl;
            }
    };
    inspect(queries.Results());
    inspect(queries.SubjectResults());
}

}

struct DesktopModel::ReadOnly
{
    struct Group
    {
        std::string when, preloadWhen;
        Names assets, interactions;
        std::map<std::string, std::string> preloadAs;
    };
    struct JournalRule
    {
        std::string source, list, action, when, caption, hidden, targetField;
        std::int64_t category = 0;
    };
    presentation::GuiAssetCatalog guiCatalog;
    fs::path contentRoot, sourcePrefix;
    std::vector<Group> groups;
    std::map<std::string, std::string> stateTargets;
    kernel::AlgorithmExecutionPolicy queryPolicy, commandPolicy;
    std::optional<std::uint32_t> queryBindingBudget;
    bool hasMap = false;
    std::string modeSource, journalTarget, journalDate;
    std::uint32_t journalLimit = 0;
    std::vector<JournalRule> journalRules;
    adapter::GuiQueryPublisher queries;
    adapter::GuiCommandRouter commands;
    adapter::GuiConsoleBinding console;
    adapter::GuiListPublisher lists;
    adapter::GuiTextPublisher text, viewText;
    adapter::GuiResourcePublisher resources, viewResources;
    adapter::GuiBinaryTable tables;
    std::map<std::string, Interaction> interactions;
    presentation::LocalisationCsvCatalog csv;
    std::vector<adapter::GuiConditionBinding> conditions;
    std::shared_ptr<const gui::GuiConditions> expressions;
    const kernel::FrozenRuntimeCatalog* catalog = nullptr;
    kernel::RulesetFingerprint ruleset;
    presentation_contract::PresentationFingerprint presentationId;
    bool Configure(const Assets& assets, std::string& message);
    bool Prepare(host::StandaloneSession& world, std::string& message);

    std::optional<std::string> Translate(std::string_view key) const
    {
        const auto* entry = csv.Find(key);
        if (!entry || !entry->valid) return {};
        return presentation::ExpandLocalisationNewlines(entry->text);
    }

    std::string Localize(std::string_view key) const
    {
        if (auto text = Translate(key)) return std::move(*text);
        return {};
    }

    bool Evaluate(std::string_view expression, const Registry& data) const
    {
        const auto resolve = [&](std::string_view leaf) -> std::optional<bool> {
            for (const auto& condition : conditions)
                if (auto matched = condition.Evaluate(leaf, data)) return matched;
            return {};
        };
        if (expressions && expressions != data.Conditions())
            if (const auto* prepared = expressions->Find(expression)) return prepared->Evaluate(data, resolve);
        return data.EvaluateCondition(expression, resolve);
    }
};

bool DesktopModel::ReadOnly::Configure(const Assets& assets, std::string& message)
{
    const Asset* view = nullptr;
    Names packages, directories;
    for (const auto& asset : assets)
    {
        if (asset.kind == "gui_query_binding") packages.insert(asset.canonicalName);
        else if (asset.kind == "gui_interaction_binding") directories.insert(asset.canonicalName);
        else if (asset.kind == "desktop_view")
        {
            if (view) return Fail(message, "multiple desktop_view assets");
            view = &asset;
        }
        else if (asset.kind == "desktop_map")
        {
            if (hasMap) return Fail(message, "multiple desktop_map assets");
            hasMap = true;
            modeSource = Property(asset.properties, "mode_source");
        }
    }
    if (!view) return Fail(message, "missing desktop_view declaration");
    sourcePrefix = fs::u8path(Property(view->properties, "source_prefix"));
    if (!sourcePrefix.empty() && !Relative(sourcePrefix)) return Fail(message, "source_prefix must be a relative virtual directory");
    queryPolicy.instructionBudget = 5000000;
    commandPolicy.instructionBudget = 5000000;
    if (!Budget(*view, "query_budget", queryPolicy.instructionBudget, message)
        || !Budget(*view, "command_budget", commandPolicy.instructionBudget, message)) return false;
    if (view->properties.count("query_binding_budget")
        && !Budget(*view, "query_binding_budget", queryBindingBudget.emplace(), message)) return false;
    Names targets;
    for (const std::string fact : {"paused", "preview", "preview_date", "has_session", "ready", "begun",
        "busy", "preparing", "operation_pending", "tick"})
    {
        const auto target = Property(view->properties, fact + "_target");
        if (!target.empty() && !targets.insert(target).second) return Fail(message, "duplicate desktop state target: " + target);
        if (!target.empty()) stateTargets.emplace(fact, target);
    }
    journalTarget = Property(view->properties, "journal_target");
    journalDate = Property(view->properties, "journal_date");
    if (!Budget(*view, "journal_limit", journalLimit, message)) return false;
    for (const auto& node : view->content)
    {
        if (node.key == "journal")
        {
            JournalRule rule;
            Names fields;
            for (const auto& field : node.children)
            {
                if (field.block || field.value.empty() || !fields.insert(field.key).second)
                    return Fail(message, "invalid journal property: " + field.key);
                if (field.key == "source") rule.source = field.value;
                else if (field.key == "list") rule.list = field.value;
                else if (field.key == "action") rule.action = field.value;
                else if (field.key == "caption") rule.caption = field.value;
                else if (field.key == "when") rule.when = field.value;
                else if (field.key == "hidden") rule.hidden = field.value;
                else if (field.key == "target_field") rule.targetField = field.value;
                else if (field.key == "category")
                {
                    const auto end = field.value.data() + field.value.size();
                    const auto parsed = std::from_chars(field.value.data(), end, rule.category);
                    if (parsed.ec != std::errc{} || parsed.ptr != end || rule.category < 0)
                        return Fail(message, "invalid journal category: " + field.value);
                }
                else return Fail(message, "unknown journal property: " + field.key);
            }
            if (!rule.targetField.empty() && (rule.list.empty() || !rule.action.empty()))
                return Fail(message, "journal target_field requires a list source");
            if (rule.source.empty() || journalTarget.empty() || !journalLimit)
                return Fail(message, "journal requires a target, a positive limit and a source");
            journalRules.push_back(std::move(rule));
            continue;
        }
        if (node.key != "group") continue;
        Group group;
        if (!node.block) return Fail(message, view->canonicalName + ": group must be a block");
        for (const auto& field : node.children)
        {
            if (field.key == "preload_as" && field.block && !field.children.empty() && group.preloadAs.empty())
            {
                for (const auto& state : field.children)
                    if (state.block || state.key.empty() || state.value.empty()
                        || !group.preloadAs.emplace(state.key, state.value).second)
                        return Fail(message, view->canonicalName + ": invalid group.preload_as: " + state.key);
                continue;
            }
            if (field.block || field.value.find_first_not_of(" \t\r\n") == std::string::npos)
                return Fail(message, view->canonicalName + ": invalid group." + field.key);
            if (field.key == "when" && group.when.empty()) group.when = field.value;
            else if (field.key == "preload_when" && group.preloadWhen.empty()) group.preloadWhen = field.value;
            else if (field.key == "asset" && packages.count(field.value) && group.assets.insert(field.value).second) {}
            else if (field.key == "interaction" && directories.count(field.value) && group.interactions.insert(field.value).second) {}
            else return Fail(message, view->canonicalName + ": unknown or duplicate group." + field.key + ": " + field.value);
        }
        if (group.when.empty() || (group.assets.empty() && group.interactions.empty()))
            return Fail(message, view->canonicalName + ": group needs a predicate and a declared asset");
        if (!group.preloadAs.empty() && group.preloadWhen.empty())
            return Fail(message, view->canonicalName + ": preload_as requires preload_when");
        groups.push_back(std::move(group));
    }
    if (groups.empty() && !packages.empty()) return Fail(message, "desktop_view has no query groups; full publication is not implicit");
    return true;
}

bool DesktopModel::ReadOnly::Prepare(host::StandaloneSession& world, std::string& message)
{
    const auto& assets = world.PresentationAssets();
    if (!Configure(assets, message)) return false;
    const auto read = [&](const std::string& name, std::size_t limit, std::string& bytes, std::string& issue) {
        return ReadSource(contentRoot, sourcePrefix, name, limit, bytes, issue);
    };
    if (std::any_of(assets.begin(), assets.end(), [](const auto& asset) { return asset.kind == "localisation_csv"; })
        && !csv.LoadDeclared(assets, contentRoot, message)) return false;
    Names listNames;
    for (const auto& asset : assets)
    {
        if (asset.kind == "gui_condition_groups")
        {
            if (!conditions.emplace_back().Bind(asset, [&](const auto& name, auto& bytes, auto& issue) {
                return read(name, 16 * 1024 * 1024, bytes, issue);
            }, message)) return Fail(message, asset.canonicalName + ": " + message);
        }
        if (asset.kind == "gui_interaction_binding")
        {
            auto [it, inserted] = interactions.try_emplace(asset.canonicalName);
            if (!inserted) return Fail(message, "duplicate interaction binding: " + asset.canonicalName);
            if (!it->second.Bind(asset, world.NativeSources(), *catalog, message)) return Fail(message, asset.canonicalName + ": " + message);
            if (!listNames.insert(it->second.ListName()).second)
                return Fail(message, asset.canonicalName + ": duplicate interaction list " + it->second.ListName());
            if (!guiCatalog.Interpreter().FindWindow(it->second.Spec().windowName))
                return Fail(message, asset.canonicalName + ": missing interaction window " + it->second.Spec().windowName);
        }
    }
    for (auto& [name, binding] : interactions)
        if (!binding.LinkLayout(interactions, message)) return Fail(message, name + ": " + message);
    expressions = guiCatalog.PrepareBindingConditions(assets);
    if (!queries.Bind(assets, *catalog, message)) return Fail(message, "GUI query binding: " + message);
    if (!commands.Bind(assets, *catalog, message)) return Fail(message, "GUI action binding: " + message);
    if (!lists.Bind(assets, message)) return Fail(message, "GUI list binding: " + message);
    const auto views = lists.ViewNames();
    if (!text.Bind(assets, message, views, &viewText) || !resources.Bind(assets, message, views, &viewResources)
        || !console.Bind(assets, message) || !tables.Bind(assets, read, message))
        return Fail(message, "desktop GUI binding: " + message);
    return true;
}

struct DesktopModel::Impl
{
    host::DeclaredSession* session = nullptr;
    const kernel::FrozenRuntimeCatalog* catalog = nullptr;
    host::StandaloneSession* publishedWorld = nullptr;
    std::uint64_t worldGeneration = 0, lastSuccessfulWorld = 0;
    bool refreshComplete = false;
    std::shared_ptr<const ReadOnly> display;
    fs::path contentRoot, saveRoot;
    gui::GuiDeclarativeDataStore local;
    adapter::GuiQueryPublisher queries;
    adapter::GuiTextPublisher text, viewText;
    std::unique_ptr<Panel> panel;
    const Interaction* openBinding = nullptr;
    std::string openAlias;
    Interaction::Subjects openSubjects;
    std::uint64_t openSequence = 0;
    std::map<std::string, Interaction::Subjects> directorySubjects;
    std::map<std::string, gui::GuiListModel> directoryLists;
    bool quit = false, projectMap = true;
    std::unique_ptr<DesktopMapProjector> projector;
    struct JournalLine
    {
        std::uint64_t id;
        std::size_t rule;
        std::string text;
        gui::GuiDataValue target;
    };
    std::vector<std::map<std::uint64_t, std::string>> previousJournal;
    std::vector<JournalLine> journal;
    std::uint64_t journalId = 0, journalRevision = 0;
    std::vector<std::uint64_t> journalVisible;
    std::weak_ptr<const runtime::WorldQuerySnapshot> projectedSnapshot;
    std::weak_ptr<const runtime::WorldQuerySnapshot> pendingSnapshot;
    std::weak_ptr<const runtime::WorldQuerySnapshot> directorySnapshot;
    std::uint64_t directoryPublication = 0;
    std::uint64_t pendingPublication = 0;
    std::shared_ptr<const DesktopMapProjection> projection;

    Registry& Data() const { return *local.Registry(); }

    std::string JournalText(const ReadOnly::JournalRule& rule, const gui::GuiListItem* row) const
    {
        if (!row) return Data().ResolveText(rule.source);
        const auto* raw = row->Find(rule.source);
        const auto* text = raw ? std::get_if<std::string>(raw) : nullptr;
        return text ? *text : std::string{};
    }

    void Record(std::size_t index, std::string text, const gui::GuiListItem* row = nullptr)
    {
        if (text.empty()) return;
        const auto& rule = display->journalRules[index];
        const auto caption = rule.caption.empty() ? std::string{} : Data().ResolveText(rule.caption);
        if (!caption.empty()) text = caption + "  " + text;
        const auto date = display->journalDate.empty() ? std::string{} : Data().ResolveText(display->journalDate);
        if (!date.empty()) text = date + "  " + text;
        if (journal.size() == display->journalLimit) journal.pop_back();
        const auto* target = row && !rule.targetField.empty() ? row->Find(rule.targetField) : nullptr;
        journal.insert(journal.begin(), {++journalId, index, std::move(text), target ? *target : gui::GuiDataValue{}});
    }

    void PublishJournal()
    {
        if (display->journalTarget.empty()) return;
        for (std::size_t index = 0; index < display->journalRules.size(); ++index)
        {
            auto& rule = display->journalRules[index];
            if (!rule.action.empty()) continue;
            std::map<std::uint64_t, std::string> current;
            const auto observe = [&](std::uint64_t id, const gui::GuiListItem* row) {
                auto text = JournalText(rule, row);
                if (text.empty()) return;
                const auto old = previousJournal[index].find(id);
                if (old == previousJournal[index].end() || old->second != text) Record(index, text, row);
                current.emplace(id, std::move(text));
            };
            if (rule.when.empty() || display->Evaluate(rule.when, Data()))
            {
                if (rule.list.empty()) observe(0, nullptr);
                else if (const auto* rows = Data().FindList(rule.list))
                    for (const auto& row : rows->items) observe(row.id, &row);
            }
            previousJournal[index].swap(current);
        }
        std::vector<std::uint64_t> visible;
        for (const auto& line : journal)
        {
            const auto& hidden = display->journalRules[line.rule].hidden;
            if (hidden.empty() || !Data().ResolveBool(hidden)) visible.push_back(line.id);
        }
        if (visible == journalVisible && Data().FindList(display->journalTarget)) return;
        gui::GuiListModel rows;
        rows.revision = ++journalRevision;
        for (const auto& line : journal)
        {
            if (rows.size() == visible.size() || visible[rows.size()] != line.id) continue;
            rows.items.push_back({line.id, line.text, {{"text", line.text}, {"category", display->journalRules[line.rule].category}}});
            if (!std::holds_alternative<std::monostate>(line.target))
                rows.items.back().fields.emplace("target", line.target);
        }
        journalVisible = std::move(visible);
        Data().SetList(display->journalTarget, std::move(rows));
    }

    bool Bind(host::DeclaredSession& declared, const presentation::GuiAssetCatalog& guiAssets,
        const fs::path& content, const fs::path& saves, Impl& previous, std::string& message)
    {
        auto* world = declared.Session();
        if (!world || !world->IsReady()) return Fail(message, "desktop binding requires a selected, ready declared world");
        if (content.empty() || saves.empty()) return Fail(message, "explicit contentRoot and saveRoot are required");
        std::error_code error;
        contentRoot = fs::canonical(content, error);
        if (error || !fs::is_directory(contentRoot, error)) return Fail(message, "invalid desktop contentRoot");
        saveRoot = fs::absolute(saves, error).lexically_normal();
        if (error) return Fail(message, "invalid desktop saveRoot: " + error.message());
        session = &declared;
        catalog = &world->Catalog();
        static std::mutex mutex;
        static std::vector<std::weak_ptr<const ReadOnly>> prepared;
        {
            const std::lock_guard<std::mutex> guard(mutex);
            for (auto item = prepared.begin(); item != prepared.end();)
            {
                auto existing = item->lock();
                if (!existing) { item = prepared.erase(item); continue; }
                if (existing->catalog == catalog && existing->ruleset == catalog->Fingerprint()
                    && existing->presentationId == world->PresentationFingerprint()
                    && existing->contentRoot == contentRoot
                    && &existing->guiCatalog.Interpreter() == &guiAssets.Interpreter())
                {
                    display = std::move(existing);
                    break;
                }
                ++item;
            }
            if (!display)
            {
                auto candidate = std::make_shared<ReadOnly>();
                candidate->catalog = catalog;
                candidate->ruleset = catalog->Fingerprint();
                candidate->presentationId = world->PresentationFingerprint();
                candidate->guiCatalog = guiAssets;
                candidate->contentRoot = contentRoot;
                if (!candidate->Prepare(*world, message)) return false;
                display = std::move(candidate);
                prepared.emplace_back(display);
            }
        }
        local = display->guiCatalog.CreateDataStore();
        Data().SetConditions(display->expressions);
        queries = display->queries;
        text = display->text;
        viewText = display->viewText;
        previousJournal.resize(display->journalRules.size());
        if (display->hasMap && previous.display == display && previous.projector)
        {
            projector = std::move(previous.projector);
            projector->ClearPublication();
        }
        else if (display->hasMap && projectMap)
        {
            projector = std::make_unique<DesktopMapProjector>();
            if (!projector->Bind(world->PresentationAssets(), contentRoot, *catalog, message))
                return Fail(message, "desktop map binding: " + message);
        }
        return true;
    }

    void Facts()
    {
        const auto* world = session->Session();
        const bool ready = world && world->IsReady(), begun = ready && session->HasBegun();
        const auto put = [&](const std::string& name, gui::GuiDataValue value) {
            const auto target = display->stateTargets.find(name);
            if (target != display->stateTargets.end()) Data().Set(target->second, value);
            Data().Set("host." + name, std::move(value));
        };
        put("ready", ready);
        put("has_session", ready);
        put("begun", begun);
        put("preview", ready && !begun);
        put("paused", session->IsPaused());
        put("busy", false);
        put("preparing", false);
        put("operation_pending", false);
        gui::GuiDataValue tick;
        if (ready)
        {
            const auto value = world->Runtime().Query().Tick();
            if (value <= std::uint64_t(std::numeric_limits<std::int64_t>::max())) tick = static_cast<std::int64_t>(value);
            else tick = std::to_string(value);
        }
        put("tick", std::move(tick));
        const auto& date = session->SelectedDate();
        put("preview_date", ready && !begun && date ? std::to_string(date->year) + "." + std::to_string(date->month)
            + "." + std::to_string(date->day) : std::string{});
    }

    void ClosePanel()
    {
        if (panel) panel->Project(Data(), true);
        panel.reset();
        openBinding = nullptr;
        openAlias.clear();
        openSubjects.clear();
        openSequence = 0;
    }

    void ResetWorld()
    {
        journal.clear();
        journalVisible.clear();
        for (auto& previous : previousJournal) previous.clear();
        if (!display->journalTarget.empty()) Data().RemoveList(display->journalTarget);
        lastSuccessfulWorld = 0;
        refreshComplete = false;
        ClosePanel();
        queries.ClearPublication(Data());
        for (const auto& entry : display->interactions) Data().RemoveList(entry.second.ListName());
        projection.reset();
        projectedSnapshot.reset();
        if (projector) projector->ClearPublication();
        pendingSnapshot.reset();
        directorySnapshot.reset();
        directorySubjects.clear();
        directoryLists.clear();
        publishedWorld = nullptr;
    }

    std::pair<Names, Names> Selection(const Registry& data) const
    {
        std::pair<Names, Names> active;
        for (const auto& group : display->groups)
            if (display->Evaluate(group.when, data))
            {
                active.first.insert(group.assets.begin(), group.assets.end());
                active.second.insert(group.interactions.begin(), group.interactions.end());
            }
        return active;
    }

    bool Refresh(const ResourceResolver& resolve, std::string& message);
    bool Preload(std::string& message);
    bool Host(const std::string& operation, const Action& action, const ResourceResolver& resolve,
        const HostOperation& external, std::string& message);
    bool Dispatch(const Action& action, const ResourceResolver& resolve, const HostOperation& external, std::string& message);
    bool OpenInteraction(const Interaction& binding, const Action& action, bool pending, std::string& message);
    bool SubmitInteraction(const Action& action, std::string& message, const Interaction* confirmed = nullptr);
};

bool DesktopModel::Impl::Preload(std::string& message)
{
    auto* world = session ? session->Session() : nullptr;
    if (!world || !world->IsReady() || &world->Catalog() != catalog)
        return Fail(message, "desktop preload requires its initialized world");
    const auto snapshot = world->Runtime().AcquireQuerySnapshot();
    if (!snapshot || !snapshot->IsPublished()) return Fail(message, "desktop preload requires a published world snapshot");
    if (!refreshComplete || world != publishedWorld || !queries.IsCurrent(*snapshot, *catalog))
        return Fail(message, "desktop preload requires a current GUI publication");
    if (directorySnapshot.lock() != snapshot || directoryPublication != snapshot->Publication())
    {
        directoryLists.clear();
        directorySnapshot = snapshot;
        directoryPublication = snapshot->Publication();
    }
    const auto base = Selection(Data());
    const auto localize = [&](std::string_view key) { return display->Localize(key); };
    for (const auto& group : display->groups)
    {
        if (group.preloadWhen.empty() || !display->Evaluate(group.preloadWhen, Data())) continue;
        const auto started = std::chrono::steady_clock::now();
        auto scratch = Data();
        for (const auto& [key, value] : group.preloadAs)
        {
            if (!scratch.Find(key)) return Fail(message, "desktop preload: unknown state: " + key);
            scratch.Set(key, value);
        }
        if (!group.preloadAs.empty() && !display->Evaluate(group.when, scratch))
            return Fail(message, "desktop preload: declared state does not activate " + group.when);
        auto selected = group.preloadAs.empty() ? base.first : Selection(scratch).first;
        selected.insert(group.assets.begin(), group.assets.end());
        if (!queries.WithTemporaryPublication([&] {
            adapter::GuiQueryPublisher::BatchBudget batch(display->queryPolicy, display->queryBindingBudget, true);
            queries.Publish(*snapshot, *catalog, {}, scratch, batch, {}, &world->StaticDefinitions(), &selected);
            if (!batch.FirstFailure().empty()) return Fail(message, "desktop preload: " + batch.FirstFailure());
            ReportQueryFailures(queries);
            for (const auto& name : group.interactions)
            {
                const auto& binding = display->interactions.at(name);
                if (binding.RetainsDirectory() && base.second.count(name)) continue;
                auto subjects = binding.SelectSubjects(queries.Subjects());
                if (!binding.Publish(world->Runtime(), subjects, scratch, display->queryPolicy, localize, message)) return false;
                if (const auto* rows = scratch.FindList(binding.ListName())) directoryLists[name] = *rows;
                directorySubjects[name] = std::move(subjects);
            }
            return true;
        })) return false;
        std::cout << "DESKTOP_QUERY_PRELOADED assets=" << group.assets.size() << " interactions=" << group.interactions.size()
                  << " elapsed_ms=" << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()
                  << " when=" << group.when << std::endl;
    }
    return true;
}

bool DesktopModel::Impl::Refresh(const ResourceResolver& resolve, std::string& message)
{
    auto stageStarted = std::chrono::steady_clock::now();
    const bool profiling = std::getenv("DILLEN_DESKTOP_PROFILE") != nullptr;
    const auto checkpoint = [&](const char* stage) {
        const auto now = std::chrono::steady_clock::now();
        if (profiling) std::cout << "DESKTOP_REFRESH stage=" << stage << " elapsed_us="
            << std::chrono::duration_cast<std::chrono::microseconds>(now - stageStarted).count() << std::endl;
        stageStarted = now;
    };
    message.clear();
    refreshComplete = false;
    if (!session) return Fail(message, "desktop model is not bound");
    auto* world = session->Session();
    if (publishedWorld != world) ResetWorld();
    if (world && (!world->IsReady() || &world->Catalog() != catalog))
        return Fail(message, "selected world differs from desktop binding; rebind its presentation");
    if (world && !publishedWorld)
    {
        if (worldGeneration == std::numeric_limits<std::uint64_t>::max()) return Fail(message, "desktop world generation exhausted");
        ++worldGeneration;
    }
    publishedWorld = world;
    Facts();
    display->tables.Publish(Data());
    checkpoint("facts");
    const auto localize = [&](std::string_view key) { return display->Localize(key); };
    if (world)
    {
        const auto snapshot = world->Runtime().AcquireQuerySnapshot();
        if (!snapshot || !snapshot->IsPublished())
        { projection.reset(); return Fail(message, "selected world has no published GUI snapshot"); }
        if (projection && projectedSnapshot.lock() != snapshot) projection.reset();
        auto active = Selection(Data());
        std::set<Names> visited;
        adapter::GuiQueryPublisher::BatchBudget batch(display->queryPolicy, display->queryBindingBudget, true);
        for (;;)
        {
            if (!visited.insert(active.first).second || visited.size() > display->groups.size() + 1)
                return Fail(message, "desktop query groups do not settle; use an independent group predicate");
            queries.Publish(*snapshot, *catalog, {}, Data(), batch, {}, &world->StaticDefinitions(), &active.first);
            if (!batch.FirstFailure().empty()) return Fail(message, batch.FirstFailure());
            ReportQueryFailures(queries);
            auto next = Selection(Data());
            if (next.first == active.first) { active.second = std::move(next.second); break; }
            active = std::move(next);
        }
        checkpoint("queries");
        if (directorySnapshot.lock() != snapshot || directoryPublication != snapshot->Publication())
        {
            directoryLists.clear();
            directorySnapshot = snapshot;
            directoryPublication = snapshot->Publication();
        }
        for (const auto& [name, binding] : display->interactions)
        {
            if (!active.second.count(name))
            {
                if (binding.RetainsDirectory() && Data().FindList(binding.ListName())) directoryLists.erase(name);
                Data().RemoveList(binding.ListName());
                continue;
            }
            auto selected = binding.SelectSubjects(queries.Subjects());
            const auto prior = directorySubjects.find(name);
            const bool sameSubjects = prior != directorySubjects.end() && SameSubjects(prior->second, selected);
            if (sameSubjects && directoryLists.count(name))
            {
                Data().SetList(binding.ListName(), directoryLists.at(name));
                continue;
            }
            if (!binding.Publish(world->Runtime(), selected, Data(), display->queryPolicy, localize, message, sameSubjects))
                return Fail(message, name + ": " + message);
            directorySubjects[name] = std::move(selected);
            if (const auto* rows = Data().FindList(binding.ListName())) directoryLists[name] = *rows;
        }
        if (panel)
        {
            runtime::PendingContextCall call;
            if (openSequence ? !world->Runtime().FindContextCall(openSequence, call)
                    || !openBinding->AcceptsPending(call, world->Runtime())
                : !SameSubjects(openSubjects, openBinding->SelectSubjects(queries.Subjects(), openAlias)))
            { ClosePanel(); pendingSnapshot.reset(); }
            else if (!panel->Refresh(world->Runtime(), display->commandPolicy) && openBinding->Spec().hideIneligible)
            { ClosePanel(); pendingSnapshot.reset(); }
        }
        if (!panel && session->HasBegun() && !display->interactions.empty()
            && (snapshot != pendingSnapshot.lock() || snapshot->Publication() != pendingPublication))
        {
            for (const auto& call : world->Runtime().PendingContextCalls())
            {
                if (call.dueTick > snapshot->Tick()) continue;
                const Interaction* bound = nullptr;
                for (const auto& entry : display->interactions)
                    if (entry.second.Contains(call.program.value))
                    {
                        if (bound) return Fail(message, "pending context program matches multiple interaction bindings");
                        bound = &entry.second;
                    }
                if (!bound || !bound->AcceptsPending(call, world->Runtime())) continue;
                auto candidate = std::make_unique<Panel>();
                if (!bound->OpenPending(call, world->Runtime(), *candidate, localize, message)) return false;
                if (!candidate->Refresh(world->Runtime(), display->commandPolicy) && bound->Spec().hideIneligible)
                {
                    ReportPendingFailure(*candidate, call.sequence);
                    continue;
                }
                panel = std::move(candidate);
                openBinding = bound;
                openSequence = call.sequence;
                break;
            }
            pendingSnapshot = snapshot;
            pendingPublication = snapshot->Publication();
        }
        if (panel) panel->Project(Data());
        checkpoint("interactions");
        if (display->hasMap && projectMap)
        {
            std::string mode;
            if (!display->modeSource.empty())
            {
                const auto* raw = Data().Find(display->modeSource);
                const auto* selected = raw ? std::get_if<std::string>(raw) : nullptr;
                if (!selected || (Data().Find(display->modeSource + ".available") && !Data().ResolveBool(display->modeSource + ".available")))
                { projection.reset(); return Fail(message, "unavailable map mode source: " + display->modeSource); }
                mode = *selected;
            }
            if (!projector) return Fail(message, "enable desktop map projection before binding the desktop model");
            projection = projector->Project(snapshot, message, mode, &Data(), {
                [&](const std::string& name) { return queries.FindValue(name, {}, {}); },
                [&](const std::string& condition) { return display->Evaluate(condition, Data()); }
            });
            if (!projection) return Fail(message, "desktop map projection: " + message);
            projectedSnapshot = snapshot;
        }
        checkpoint("map_projection");
    }
    const auto metadata = [&](const std::string& kind, const std::string& name) -> std::optional<adapter::GuiResourcePublisher::Resource> {
        if (resolve) return resolve(kind, name);
        using Resource = adapter::GuiResourcePublisher::Resource;
        const auto& interpreter = display->guiCatalog.Interpreter();
        if (kind == "sprite")
        {
            const auto* sprite = interpreter.FindSprite(name);
            if (sprite && sprite->frameCount > 0) return Resource{sprite->name, static_cast<std::uint32_t>(sprite->frameCount), {}, {}};
        }
        else if (kind == "position")
        {
            if (const auto* pos = interpreter.FindPosition(name)) return Resource{pos->name, {}, double(pos->x), double(pos->y)};
        }
        else if (kind == "texture")
        {
            const auto relative = fs::u8path(name);
            if (!Relative(relative) || name.find(':') != std::string::npos || name.find('\0') != std::string::npos) return {};
            std::error_code error;
            const auto path = fs::canonical(contentRoot / relative, error);
            if (!error && Inside(contentRoot, path) && fs::is_regular_file(path, error))
                return Resource{path.lexically_relative(contentRoot).generic_u8string(), {}, {}, {}};
        }
        return {};
    };
    const auto translate = [&](std::string_view key) { return display->Translate(key); };
    text.Publish(Data(), translate);
    display->resources.PublishWithMetadata(Data(), metadata);
    checkpoint("text_resources");
    if (!display->lists.Publish(Data(), message)) return false;
    checkpoint("lists");
    viewText.Publish(Data(), translate);
    display->viewResources.PublishWithMetadata(Data(), metadata);
    PublishJournal();
    checkpoint("list_resources");
    lastSuccessfulWorld = world ? worldGeneration : 0;
    refreshComplete = true;
    return true;
}

bool DesktopModel::Impl::OpenInteraction(const Interaction& binding, const Action& action, bool pending, std::string& message)
{
    auto* world = session->Session();
    if (!refreshComplete || !world || !queries.IsCurrent(world->Runtime().Query(), world->Catalog()))
        return Fail(message, "opening an interaction requires a current world publication");
    auto candidate = std::make_unique<Panel>();
    const auto localize = [&](std::string_view key) { return display->Localize(key); };
    Interaction::Subjects selected;
    const auto subject = Property(action.parameters, "subject");
    std::uint64_t sequence = 0;
    bool ready = false;
    if (pending)
    {
        for (const auto& call : world->Runtime().PendingContextCalls())
        {
            if (!binding.AcceptsPending(call, world->Runtime())) continue;
            if (!binding.OpenPending(call, world->Runtime(), *candidate, localize, message)) return false;
            ready = candidate->Refresh(world->Runtime(), display->commandPolicy);
            if (!ready && binding.Spec().hideIneligible)
            {
                ReportPendingFailure(*candidate, call.sequence);
                continue;
            }
            sequence = call.sequence;
            break;
        }
        if (!sequence) return Fail(message, "no presentable due context call for the declared interaction binding");
    }
    else
    {
        const auto source = Property(action.parameters, "identity_source");
        std::uint64_t row = 0;
        if (!source.empty())
        {
            const auto* raw = Data().Find(source);
            const auto* identity = raw ? std::get_if<std::string>(raw) : nullptr;
            if (!identity || (Data().Find(source + ".available") && !Data().ResolveBool(source + ".available")))
                return Fail(message, "interaction identity source is unavailable: " + source);
            row = binding.FindIdentity(*identity);
            if (!row) return Fail(message, "undeclared interaction identity: " + *identity);
        }
        else if (action.hasListItemId && action.ListSource() == binding.ListName()) row = action.listItemId;
        if (!row) return Fail(message, "opening an interaction needs an identity_source or a stable row");
        selected = binding.SelectSubjects(queries.Subjects(), subject);
        if (!selected.count(binding.SubjectName()))
            return Fail(message, "interaction subject alias is unavailable: " + (subject.empty() ? binding.SubjectName() : subject));
        if (!binding.Open(row, selected, *candidate, message, 0, localize)) return false;
        ready = candidate->Refresh(world->Runtime(), display->commandPolicy);
        if (!ready && binding.Spec().hideIneligible) return Fail(message, candidate->Message());
    }
    ClosePanel();
    openBinding = &binding;
    openSequence = sequence;
    openAlias = subject;
    openSubjects = std::move(selected);
    panel = std::move(candidate);
    panel->Project(Data());
    return ready || Fail(message, panel->Message());
}

bool DesktopModel::Impl::SubmitInteraction(const Action& action, std::string& message, const Interaction* confirmed)
{
    auto* world = session->Session();
    if (!refreshComplete || !world || !session->HasBegun() || !queries.IsCurrent(world->Runtime().Query(), world->Catalog()))
        return Fail(message, "interaction submission requires a current, begun world");
    auto& authority = world->Runtime();
    const auto submit = [&](Panel& target, const Action& selected) {
        const auto result = target.Submit(selected, authority, authority.Query().Tick(), display->commandPolicy);
        if (result) return true;
        auto reason = result.effects.message.empty() ? result.precondition.message : result.effects.message;
        return Fail(message, reason.empty() ? "interaction transaction rejected" : std::move(reason));
    };
    if (!confirmed && panel && action.action == panel->Spec().choiceAction && action.windowName == panel->Spec().windowName)
    {
        auto selected = action;
        const auto& spec = panel->Spec();
        if (selected.listName == spec.choiceListSource) selected.listName = spec.choiceListName;
        if (!submit(*panel, selected)) { panel->Project(Data()); return false; }
        ClosePanel();
        pendingSnapshot.reset();
        return true;
    }
    for (const auto& entry : display->interactions)
    {
        const auto& binding = entry.second;
        const auto& spec = binding.Spec();
        if (!spec.submitWithoutChoice || action.phase != "click" || !action.hasListItemId || spec.directSubmitWidget.empty()) continue;
        if (confirmed)
        {
            if (confirmed != &binding || action.ListSource() != binding.ListName() || !action.FindListItem(Data())) continue;
        }
        else if (spec.choiceAction != action.action || action.widgetName != spec.directSubmitWidget) continue;
        else if (action.windowName != spec.windowName || action.listName != spec.choiceListName)
        {
            auto context = Data().MakeLayoutContext();
            context.conditionEvaluator = [&](std::string_view expression) { return display->Evaluate(expression, Data()); };
            const auto* window = display->guiCatalog.Interpreter().FindWindow(action.windowName, context);
            if (!window) continue;
            unsigned matches = 0;
            const auto match = [&](const auto& self, const gui::WidgetDefinition& widget) -> void {
                if (widget.templateName == spec.windowName && widget.dataSource == binding.ListName()
                    && (widget.name == action.listName || widget.dataSource == action.listName)) ++matches;
                for (const auto& child : widget.children) self(self, child);
            };
            match(match, *window);
            if (matches != 1) continue;
        }
        const auto* row = Data().FindStableListItem(binding.ListName(), action.listItemId);
        if (!row)
            return Fail(message, "direct interaction row is not in the published directory: " + binding.ListName());
        if (!binding.CanSubmit(*row))
            return Fail(message, "direct interaction row is hidden or ineligible: " + binding.ListName());
        Panel target;
        if (!binding.Open(action.listItemId, queries.Subjects(), target, message)) return false;
        const auto* choices = target.Data().FindList(spec.choiceListSource);
        if (!choices || choices->items.size() != 1) return Fail(message, "direct interaction has no unique submission entry");
        auto selected = action;
        selected.action = spec.choiceAction;
        selected.widgetName = spec.directSubmitWidget;
        selected.windowName = spec.windowName;
        selected.listName = spec.choiceListName;
        selected.listItemId = choices->items.front().id;
        return submit(target, selected);
    }
    return Fail(message, "no declared interaction choice matches the source window, widget and row");
}

bool DesktopModel::Impl::Host(const std::string& operation, const Action& action, const ResourceResolver& resolve,
    const HostOperation& external, std::string& message)
{
    if (operation == "refresh") return Refresh(resolve, message);
    if (operation == "preload") return Preload(message);
    if (operation == "quit") { quit = true; return true; }
    if (operation == "interaction_open" || operation == "interaction_represent" || operation == "interaction_submit")
    {
        const auto name = Property(action.parameters, "binding");
        const auto binding = display->interactions.find(name);
        if (binding == display->interactions.end()) return Fail(message, "unknown interaction binding: " + name);
        if (operation == "interaction_submit") return SubmitInteraction(action, message, &binding->second);
        return OpenInteraction(binding->second, action, operation == "interaction_represent", message);
    }
    if (operation != "select" && operation != "begin" && operation != "return" && operation != "advance"
        && operation != "pause" && operation != "save" && operation != "load")
    {
        if (external) return external(operation, action, message);
        return Fail(message, "desktop host operation has no declared handler: " + operation);
    }
    const bool guarded = !Property(action.parameters, "confirm_target").empty();
    const bool replace = !guarded || Property(action.parameters, "overwrite") == "yes";
    const auto* previous = session->Session();
    const bool ok = adapter::GuiSessionOperations(*session, local).Dispatch(operation, action, message,
        [&](const auto& slot, const auto& bytes, auto& issue) { return storage::Write(saveRoot, slot, bytes, replace, issue); },
        [&](const auto& slot, auto& bytes, auto& issue) { return storage::Read(saveRoot, slot, bytes, issue); },
        [&](const auto& slot, auto& present, auto& issue) { return storage::Exists(saveRoot, slot, present, issue); },
        [&](const std::string& stage) { std::cout << "DESKTOP_WORLD " << operation << " " << stage << std::endl; });
    if (previous != session->Session() || (ok && operation == "load")) ResetWorld();
    Facts();
    return ok;
}

bool DesktopModel::Impl::Dispatch(const Action& action, const ResourceResolver& resolve, const HostOperation& external, std::string& message)
{
    message.clear();
    if (!session) return Fail(message, "desktop model is not bound");
    if (action.HasListData())
    {
        if (!display || !action.FindListItem(Data()))
            return Fail(message, "GUI list action has a stale source or no unique stable row: " + action.listName);
        auto context = Data().MakeLayoutContext();
        context.conditionEvaluator = [&](std::string_view expression) { return display->Evaluate(expression, Data()); };
        unsigned matches = 0;
        for (const auto& widget : display->guiCatalog.Interpreter().ResolveWindowLayout(action.windowName, context))
        {
            if (!widget.visible || widget.definition->type != gui::WidgetType::ListBox
                || widget.definition->name != action.listName) continue;
            const auto& binding = widget.definition->dataSource.empty() ? widget.definition->name : widget.definition->dataSource;
            if (binding == action.listDataBinding) ++matches;
        }
        if (matches != 1) return Fail(message, "GUI list action source changed or is not uniquely declared: " + action.listName);
    }
    const auto result = display->commands.Dispatch(action, {}, local, queries, nullptr, display->commandPolicy,
        [&](const auto& operation, const auto& configured, auto& issue) { return Host(operation, configured, resolve, external, issue); },
        [&]() -> runtime::KernelRuntime* { auto* world = session->Session(); return refreshComplete && world == publishedWorld && world ? &world->Runtime() : nullptr; },
        [&](std::string_view condition, const Registry& data) { return display->Evaluate(condition, data); });
    if (result.handled)
    {
        if (result.succeeded) return true;
        return Fail(message, action.action + ": " + (result.message.empty() ? "declared action rejected" : result.message));
    }
    if (std::any_of(display->interactions.begin(), display->interactions.end(), [&](const auto& entry) { return entry.second.Spec().choiceAction == action.action; }))
        return SubmitInteraction(action, message);
    return Fail(message, "no GUI action binding for " + action.action + " (phase=" + action.phase + ", list=" + action.listName + ")");
}

DesktopModel::DesktopModel() : readOnly_(std::make_shared<const ReadOnly>()), impl_(std::make_unique<Impl>()) {}
DesktopModel::~DesktopModel() = default;

void DesktopModel::SetResourceResolver(ResourceResolver resolver) { resources_ = std::move(resolver); }
void DesktopModel::SetHostOperation(HostOperation operation) { host_ = std::move(operation); }
void DesktopModel::SetMapProjectionEnabled(bool enabled)
{
    projectMap_ = enabled;
    impl_->projectMap = enabled;
    if (!enabled)
    {
        impl_->projection.reset();
        impl_->projectedSnapshot.reset();
        if (impl_->projector) impl_->projector->ClearPublication();
    }
}

bool DesktopModel::Bind(host::DeclaredSession& session, const presentation::GuiAssetCatalog& catalog,
    const fs::path& contentRoot, const fs::path& saveRoot, std::string& message)
{
    message.clear();
    try
    {
        auto candidate = std::make_unique<Impl>();
        candidate->projectMap = projectMap_;
        candidate->worldGeneration = impl_->worldGeneration;
        if (!candidate->Bind(session, catalog, contentRoot, saveRoot, *impl_, message)) return false;
        std::atomic_store(&readOnly_, candidate->display);
        impl_ = std::move(candidate);
        return true;
    }
    catch (const std::exception& error) { return Fail(message, std::string("desktop bind: ") + error.what()); }
}

bool DesktopModel::Refresh(std::string& message)
{
    try { return impl_->Refresh(resources_, message); }
    catch (const std::exception& error) { return Fail(message, std::string("desktop refresh: ") + error.what()); }
}

bool DesktopModel::Dispatch(const Action& action, std::string& message)
{
    try
    {
        auto* world = impl_->publishedWorld;
        for (std::size_t index = 0; world && index < impl_->display->journalRules.size(); ++index)
        {
            const auto& rule = impl_->display->journalRules[index];
            if (rule.action.empty() || rule.action != action.action
                || (!rule.when.empty() && !impl_->display->Evaluate(rule.when, impl_->Data()))) continue;
            const auto* item = action.HasListData() ? action.FindListItem(impl_->Data()) : nullptr;
            auto text = impl_->JournalText(rule, item);
            const auto revision = [&]() {
                const auto snapshot = world->Runtime().AcquireQuerySnapshot();
                return snapshot ? snapshot->Revision() : 0;
            };
            const auto before = revision();
            if (!impl_->Dispatch(action, resources_, host_, message)) return false;
            if (world == impl_->publishedWorld && before != revision())
                impl_->Record(index, std::move(text));
            return true;
        }
        return impl_->Dispatch(action, resources_, host_, message);
    }
    catch (const std::exception& error) { return Fail(message, "desktop action " + action.action + ": " + error.what()); }
}

bool DesktopModel::Advance(std::uint64_t ticks, std::string& message)
{
    message.clear();
    if (!impl_->session) return Fail(message, "desktop model is not bound");
    std::uint64_t completed = 0;
    try
    {
        if (impl_->session->Advance(ticks, completed, message)) return true;
        return Fail(message, "desktop advance stopped after " + std::to_string(completed) + " tick(s): " + message);
    }
    catch (const std::exception& error) { return Fail(message, std::string("desktop advance: ") + error.what()); }
}

bool DesktopModel::ExecuteConsole(const std::string& name, const std::vector<std::string>& arguments, std::string& message)
{
    message.clear();
    if (!impl_->session) return Fail(message, "desktop model is not bound");
    try
    {
        return impl_->display->console.Execute(name, arguments, impl_->local, [&](const auto& action, auto& issue) { return Dispatch(action, issue); }, message);
    }
    catch (const std::exception& error) { return Fail(message, "desktop console " + name + ": " + error.what()); }
}

Registry& DesktopModel::Data() { return impl_->Data(); }
const kernel::MechanismValue* DesktopModel::PublishedValue(const std::string& query, std::string_view path) const
{
    const auto* world = impl_->session ? impl_->session->Session() : nullptr;
    if (!world || !impl_->refreshComplete || impl_->publishedWorld != world) return nullptr;
    const auto snapshot = world->Runtime().AcquireQuerySnapshot();
    if (!snapshot || !impl_->queries.IsCurrent(*snapshot, world->Catalog())) return nullptr;
    return impl_->queries.FindValue(query, {}, path);
}
std::string DesktopModel::Localize(std::string_view key) const { return std::atomic_load(&readOnly_)->Localize(key); }
bool DesktopModel::Evaluate(std::string_view expression, const Registry& data) const { return std::atomic_load(&readOnly_)->Evaluate(expression, data); }
bool DesktopModel::QuitRequested() const { return impl_->quit; }
std::uint64_t DesktopModel::LastSuccessfulWorld() const
{
    return impl_->session && impl_->publishedWorld == impl_->session->Session() ? impl_->lastSuccessfulWorld : 0;
}
std::shared_ptr<const DesktopMapProjection> DesktopModel::MapProjection() const { return impl_->projection; }

}
