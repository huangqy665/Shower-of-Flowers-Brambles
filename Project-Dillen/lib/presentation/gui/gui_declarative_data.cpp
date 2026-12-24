#include "gui_declarative_data.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <charconv>
#include <set>
#include <optional>
#include <limits>
#include <utility>
#include <vector>

#include "gui_interpreter.hpp"

namespace dillen::presentation::gui
{

namespace
{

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

std::vector<std::string> SplitFieldNames(std::string value)
{
	std::vector<std::string> output;
	std::size_t start = 0;
	while (start <= value.size())
	{
		const std::size_t end = value.find(',', start);
		std::string field = value.substr(
			start,
			end == std::string::npos
				? std::string::npos
				: end - start
		);
		field.erase(
			field.begin(),
			std::find_if(
				field.begin(),
				field.end(),
				[](unsigned char character)
				{
					return !std::isspace(character);
				}
			)
		);
		field.erase(
			std::find_if(
				field.rbegin(),
				field.rend(),
				[](unsigned char character)
				{
					return !std::isspace(character);
				}
			).base(),
			field.end()
		);
		if (!field.empty())
		{
			output.push_back(Lower(std::move(field)));
		}
		if (end == std::string::npos)
		{
			break;
		}
		start = end + 1;
	}
	return output;
}

bool EqualsIgnoreCase(
    std::string_view first,
    std::string_view second
)
{
    if (first.size() != second.size())
    {
        return false;
    }
    for (std::size_t index = 0; index < first.size(); ++index)
    {
        if (std::tolower(static_cast<unsigned char>(first[index]))
            != std::tolower(static_cast<unsigned char>(second[index])))
        {
            return false;
        }
    }
    return true;
}

const gui::GuiValue* FindValue(
    const gui::GuiObject& object,
    std::string_view name
)
{
    for (const gui::GuiField& field : object.fields)
    {
        if (EqualsIgnoreCase(field.name, name))
        {
            return &field.value;
        }
    }
    return nullptr;
}

std::string FindScalar(
    const gui::GuiObject& object,
    std::string_view name
)
{
    const gui::GuiValue* value = FindValue(object, name);
    return value && value->kind == gui::ValueKind::Scalar
        ? value->scalar
        : std::string{};
}

void CollectDataBlocks(
    const gui::GuiObject& object,
    std::vector<const gui::GuiObject*>& output
)
{
    struct Cursor { const gui::GuiObject* object; std::size_t next; };
    std::vector<Cursor> stack{{&object, 0}};
    while (!stack.empty())
    {
        auto& current = stack.back();
        if (current.next == current.object->fields.size()) { stack.pop_back(); continue; }
        const auto& field = current.object->fields[current.next++];
        if (field.value.kind != gui::ValueKind::Block
            || !field.value.block)
        {
            continue;
        }
        if (EqualsIgnoreCase(field.name, "guiData"))
        {
            output.push_back(field.value.block.get());
        }
        else
        {
            stack.push_back({field.value.block.get(), 0});
        }
    }
}

bool ParseBoolean(std::string value, bool& output)
{
    value = Lower(std::move(value));
    if (value == "yes"
        || value == "true"
        || value == "on"
        || value == "1")
    {
        output = true;
        return true;
    }
    if (value == "no"
        || value == "false"
        || value == "off"
        || value == "0")
    {
        output = false;
        return true;
    }
    return false;
}

bool ParseInteger(std::string_view value, int64_t& output)
{
    try
    {
        std::size_t parsed = 0;
        const long long number = std::stoll(std::string(value), &parsed);
        if (parsed != value.size())
        {
            return false;
        }
        output = static_cast<int64_t>(number);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool ParseNumber(std::string_view value, double& output)
{
    try
    {
        std::size_t parsed = 0;
        output = std::stod(std::string(value), &parsed);
        return parsed == value.size() && std::isfinite(output);
    }
    catch (...)
    {
        return false;
    }
}

bool ParseDataValue(
    std::string_view value,
    std::string type,
    GuiDataValue& output
)
{
    type = Lower(std::move(type));
    if (type == "string" || type == "text")
    {
        output = std::string(value);
        return true;
    }
    if (type == "bool" || type == "boolean")
    {
        bool boolean = false;
        if (!ParseBoolean(std::string(value), boolean))
        {
            return false;
        }
        output = boolean;
        return true;
    }
    if (type == "int" || type == "integer")
    {
        int64_t integer = 0;
        if (!ParseInteger(value, integer))
        {
            return false;
        }
        output = integer;
        return true;
    }
    if (type == "number"
        || type == "float"
        || type == "double")
    {
        double number = 0.0;
        if (!ParseNumber(value, number))
        {
            return false;
        }
        output = number;
        return true;
    }
    if (!type.empty())
    {
        return false;
    }

    const std::string normalized = Lower(std::string(value));
    if (normalized == "yes"
        || normalized == "no"
        || normalized == "true"
        || normalized == "false"
        || normalized == "on"
        || normalized == "off")
    {
        bool boolean = false;
        ParseBoolean(normalized, boolean);
        output = boolean;
        return true;
    }

    int64_t integer = 0;
    if (ParseInteger(value, integer))
    {
        output = integer;
        return true;
    }
    double number = 0.0;
    if (ParseNumber(value, number))
    {
        output = number;
        return true;
    }
    output = std::string(value);
    return true;
}

bool ParseUnsigned(std::string_view value, uint64_t& output)
{
    try
    {
        std::size_t parsed = 0;
        const unsigned long long number = std::stoull(
            std::string(value),
            &parsed
        );
        if (parsed != value.size())
        {
            return false;
        }
        output = static_cast<uint64_t>(number);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool SetParsedValue(
    GuiDataRegistry& registry,
    std::string name,
    const std::string& value,
    const std::string& type,
    std::string& error
)
{
    if (name.empty())
    {
        error = "declarative_data_value_name_missing";
        return false;
    }
    GuiDataValue parsed;
    if (!ParseDataValue(value, type, parsed))
    {
        error = "declarative_data_value_invalid: " + name;
        return false;
    }
    registry.Set(std::move(name), std::move(parsed));
    return true;
}

bool ParseList(
    const gui::GuiObject& object,
    GuiDataRegistry& registry,
    std::string& error
)
{
    const std::string name = FindScalar(object, "name");
    if (name.empty())
    {
        error = "declarative_data_list_name_missing";
        return false;
    }

    GuiListModel model;
    uint64_t revision = 0;
    if (ParseUnsigned(FindScalar(object, "revision"), revision))
    {
        model.revision = revision;
    }

    uint64_t nextId = 1;
    for (const gui::GuiField& field : object.fields)
    {
        if (!EqualsIgnoreCase(field.name, "item")
            || field.value.kind != gui::ValueKind::Block
            || !field.value.block)
        {
            continue;
        }

        GuiListItem item;
        const std::string id = FindScalar(*field.value.block, "id");
        if (!id.empty() && !ParseUnsigned(id, item.id))
        {
            error = "declarative_data_list_item_id_invalid: " + name;
            return false;
        }
        if (item.id == 0)
        {
            item.id = nextId;
        }
        nextId = std::max(nextId, item.id + 1);
        for (const gui::GuiField& itemField
            : field.value.block->fields)
        {
            if (EqualsIgnoreCase(itemField.name, "id")
                || itemField.value.kind != gui::ValueKind::Scalar)
            {
                continue;
            }
            GuiDataValue value;
            if (!ParseDataValue(itemField.value.scalar, {}, value))
            {
                error = "declarative_data_list_item_field_invalid: "
                    + name + "." + itemField.name;
                return false;
            }
            item.fields[Lower(itemField.name)] = std::move(value);
        }
        const GuiDataValue* text = item.Find("text");
        item.text = text ? GuiDataValueToText(*text) : std::string{};
        model.items.push_back(std::move(item));
    }

    registry.SetList(name, std::move(model));
    return true;
}

bool ParseDataBlock(
    const gui::GuiObject& object,
    GuiDataRegistry& registry,
    std::string& error
)
{
    for (const gui::GuiField& field : object.fields)
    {
        if (field.value.kind == gui::ValueKind::Scalar
            && !field.name.empty())
        {
            if (!SetParsedValue(
                    registry,
                    field.name,
                    field.value.scalar,
                    {},
                    error
                ))
            {
                return false;
            }
            continue;
        }
        if (field.value.kind != gui::ValueKind::Block
            || !field.value.block)
        {
            continue;
        }
        if (EqualsIgnoreCase(field.name, "value"))
        {
            if (!SetParsedValue(
                    registry,
                    FindScalar(*field.value.block, "name"),
                    FindScalar(*field.value.block, "value"),
                    FindScalar(*field.value.block, "type"),
                    error
                ))
            {
                return false;
            }
        }
        else if (EqualsIgnoreCase(field.name, "list")
            && !ParseList(*field.value.block, registry, error))
        {
            return false;
        }
    }
    return true;
}

std::string FindParameter(
    const GuiActionContext& context,
    std::string_view name
)
{
    const auto found = context.parameters.find(Lower(std::string(name)));
    return found == context.parameters.end()
        ? std::string{}
        : found->second;
}

bool ValidListMatchValue(const GuiDataValue* value)
{
    if (!value || std::holds_alternative<std::monostate>(*value)) return false;
    const auto* decimal = std::get_if<double>(value);
    return !decimal || std::isfinite(*decimal);
}

std::string ResolveActionValue(
    const GuiActionContext& context,
    std::string value,
    const GuiDataRegistry& registry,
    const GuiListItem* row
)
{
    const std::string token = Lower(value);
    if (token == "$list_item_id" || token == "$listitemid")
    {
        return context.hasListItemId
            ? std::to_string(context.listItemId)
            : std::string{};
    }
    if (token == "$list_index" || token == "$listindex")
    {
        return std::to_string(context.listIndex);
    }
    if (token == "$mouse_x" || token == "$mousex")
    {
        return std::to_string(context.mouseX);
    }
    if (token == "$mouse_y" || token == "$mousey")
    {
        return std::to_string(context.mouseY);
    }
	if (token == "$drag_value" || token == "$dragvalue")
	{
		return FindParameter(context, "value");
	}
	if (token == "$drag_normalized" || token == "$dragnormalized")
	{
		return FindParameter(context, "normalized");
	}
	if (token == "$drag_step" || token == "$dragstep")
	{
		return FindParameter(context, "stepindex");
	}
	if (token == "$drag_delta_x" || token == "$dragdeltax")
	{
		return FindParameter(context, "deltax");
	}
	if (token == "$drag_delta_y" || token == "$dragdeltay")
	{
		return FindParameter(context, "deltay");
	}
    if (token == "$widget")
    {
        return context.widgetName;
    }
    if (token == "$list")
    {
        return context.listName;
    }
    constexpr std::string_view parameterPrefix = "$parameter:";
    if (token.rfind(parameterPrefix, 0) == 0)
    {
        return FindParameter(
            context,
            token.substr(parameterPrefix.size())
        );
    }
    constexpr std::string_view dataPrefix = "$data:";
    if (token.rfind(dataPrefix, 0) == 0)
    {
        return registry.ResolveText(
            value.substr(dataPrefix.size())
        );
    }
    constexpr std::string_view itemPrefix = "$item:";
    if (token.rfind(itemPrefix, 0) == 0)
    {
        const auto* field = row ? row->Find(value.substr(itemPrefix.size())) : nullptr;
        return field ? GuiDataValueToText(*field) : std::string{};
    }
    return value;
}

bool SetListItemField(
    GuiListItem& item,
    std::string name,
    const std::string& value
)
{
    name = Lower(std::move(name));
    if (name.empty())
    {
        return false;
    }
    GuiDataValue parsed;
    if (!ParseDataValue(value, {}, parsed))
    {
        return false;
    }
    item.fields[name] = std::move(parsed);
    if (name == "text")
    {
        item.text = value;
    }
    return true;
}

}

namespace {

bool AppendGuiData(const std::vector<GuiDocument>& documents, GuiDataRegistry& registry,
    std::size_t& count, std::string& error)
{
    for (const auto& document : documents)
    {
        std::vector<const GuiObject*> blocks;
        CollectDataBlocks(document.root, blocks);
        for (const auto* block : blocks)
        {
            if (!ParseDataBlock(*block, registry, error))
            {
                error = document.path.string() + ": " + error;
                return false;
            }
        }
        count += blocks.size();
    }
    return true;
}

}

bool CompileGuiDataDefaults(const std::vector<GuiDocument>& documents, GuiDataRegistry& output, std::string& error)
{
    GuiDataRegistry candidate;
    std::size_t count = 0;
    if (!AppendGuiData(documents, candidate, count, error)) return false;
    output = std::move(candidate);
    error.clear();
    return true;
}

GuiDeclarativeDataStore::GuiDeclarativeDataStore()
    : registry_(std::make_shared<GuiDataRegistry>())
{
}

bool GuiDeclarativeDataStore::LoadFile(
    const std::filesystem::path& path,
    std::string& error
)
{
    return LoadFiles({path}, error);
}

bool GuiDeclarativeDataStore::LoadFiles(
    const std::vector<std::filesystem::path>& paths,
    std::string& error
)
{
    error.clear();
    if (paths.empty())
    {
        error = "declarative_data_file_list_empty";
        return false;
    }

    auto nextRegistry = std::make_shared<GuiDataRegistry>();
    std::size_t blockCount = 0;
    for (const std::filesystem::path& path : paths)
    {
        gui::GuiInterpreter parser;
        if (!parser.LoadFile(path, error))
        {
            return false;
        }

        if (!AppendGuiData(parser.Documents(), *nextRegistry, blockCount, error)) return false;
    }
    if (blockCount == 0)
    {
        error = "declarative_data_block_missing";
        return false;
    }

    registry_ = std::move(nextRegistry);
    return true;
}

void GuiDeclarativeDataStore::Clear()
{
    registry_ = std::make_shared<GuiDataRegistry>();
}

std::shared_ptr<GuiDataRegistry>
GuiDeclarativeDataStore::Registry() const
{
    return registry_;
}

void GuiDeclarativeDataStore::SetRegistry(
    std::shared_ptr<GuiDataRegistry> registry
)
{
    registry_ = registry
        ? std::move(registry)
        : std::make_shared<GuiDataRegistry>();
}

bool GuiDeclarativeDataStore::SetFromText(
    std::string_view name,
    std::string_view value,
    std::string_view type
)
{
    if (name.empty())
    {
        return false;
    }

    std::string resolvedType(type);
    if (resolvedType.empty())
    {
        const GuiDataValue* current = registry_->Find(name);
        if (current)
        {
            if (std::holds_alternative<bool>(*current))
            {
                resolvedType = "bool";
            }
            else if (std::holds_alternative<int64_t>(*current))
            {
                resolvedType = "integer";
            }
            else if (std::holds_alternative<double>(*current))
            {
                resolvedType = "number";
            }
            else if (std::holds_alternative<std::string>(*current))
            {
                resolvedType = "string";
            }
        }
    }

    GuiDataValue parsed;
    if (!ParseDataValue(value, resolvedType, parsed))
    {
        return false;
    }
    registry_->Set(std::string(name), std::move(parsed));
    return true;
}

bool GuiDeclarativeDataStore::ApplyAction(
    const GuiActionContext& context
)
{
    const auto* eventRow = context.FindListItem(*registry_);
    const bool readsItem = std::any_of(context.parameters.begin(), context.parameters.end(), [](const auto& parameter) {
        const auto token = Lower(parameter.second);
        return token.rfind("$item:", 0) == 0 || token == "$list_item_id" || token == "$listitemid";
    });
    if (!eventRow && (readsItem || context.HasListData()
        || (context.hasListItemId && !context.listName.empty() && registry_->FindList(context.listName)))) return false;
    const auto resolve = [&](const std::string& value) {
        return ResolveActionValue(context, value, *registry_, eventRow);
    };
    const std::string operation = Lower(context.fallbackOperation);
    const bool assignments = std::any_of(context.parameters.begin(), context.parameters.end(),
        [](const auto& parameter) { return parameter.first.rfind("set.", 0) == 0; });
    if (assignments)
    {
        GuiDeclarativeDataStore staged;
        staged.registry_ = std::make_shared<GuiDataRegistry>(*registry_);
        staged.nextLocalItemId_ = nextLocalItemId_;
        auto primary = context;
        for (const auto& parameter : context.parameters)
        {
            if (parameter.first.rfind("set.", 0) != 0) continue;
            primary.parameters.erase(parameter.first);
            if (!staged.SetFromText(parameter.first.substr(4), resolve(parameter.second)))
                return false;
        }
        if (operation != "set_values" && !staged.ApplyAction(primary)) return false;
        *registry_ = std::move(*staged.registry_);
        nextLocalItemId_ = staged.nextLocalItemId_;
        return true;
    }
    const std::string target = FindParameter(context, "target");
    if (target.empty())
    {
        return false;
    }

    if (operation == "select_item"
        || operation == "select_indexed_item"
        || operation == "select_indexed_map_item")
    {
        return eventRow && SetFromText(target, std::to_string(eventRow->id), "integer");
    }

	if (operation == "set_value"
        || operation == "set_data"
        || operation == "set")
    {
        return SetFromText(
            target,
            resolve(FindParameter(context, "value")),
            FindParameter(context, "type")
        );
    }
	if (operation == "set_drag_value"
		|| operation == "set_drag_data")
	{
		const std::string value = FindParameter(context, "value");
		if (!SetFromText(target, value, "number"))
		{
			return false;
		}
		const std::string stepTarget = FindParameter(
			context,
			"steptarget"
		);
		const std::string stepIndex = FindParameter(
			context,
			"stepindex"
		);
		if (!stepTarget.empty()
			&& !SetFromText(stepTarget, stepIndex, "integer"))
		{
			return false;
		}
		const std::string normalizedTarget = FindParameter(
			context,
			"normalizedtarget"
		);
		if (!normalizedTarget.empty()
			&& !SetFromText(
				normalizedTarget,
				FindParameter(context, "normalized"),
				"number"
			))
		{
			return false;
		}
		return true;
	}
    if (operation == "set_text")
    {
        return SetFromText(
            target,
            resolve(FindParameter(context, "value")),
            "string"
        );
    }
    if (operation == "toggle_value" || operation == "toggle")
    {
        registry_->Set(target, !registry_->ResolveBool(target));
        return true;
    }
    if (operation == "add_value"
        || operation == "increment_value"
        || operation == "add")
    {
        std::string amountText = FindParameter(context, "amount");
        if (amountText.empty())
        {
            amountText = FindParameter(context, "value");
        }
        double amount = 0.0;
        if (!ParseNumber(amountText, amount))
        {
            return false;
        }

        const GuiDataValue* current = registry_->Find(target);
        const double next = registry_->ResolveNumber(target) + amount;
        if (current
            && std::holds_alternative<int64_t>(*current)
            && std::floor(next) == next
            && next >= static_cast<double>(
                std::numeric_limits<int64_t>::min()
            )
            && next <= static_cast<double>(
                std::numeric_limits<int64_t>::max()
            ))
        {
            registry_->Set(target, static_cast<int64_t>(next));
        }
        else
        {
            registry_->Set(target, next);
        }
        return true;
    }
    if (operation == "select_list_ids")
    {
        const auto source = FindParameter(context, "source");
        const auto primary = FindParameter(context, "primary");
        const auto count = FindParameter(context, "count");
        const auto many = FindParameter(context, "many");
        const auto match = FindParameter(context, "match_field");
        const auto expected = resolve(FindParameter(context, "match_value"));
        const std::set<std::string> keys{source, target, primary, count, many};
        const auto* rows = registry_->FindList(source);
        if (!rows || keys.size() != 5 || keys.count("") || match.empty() || expected.empty()) return false;
        std::set<std::uint64_t> seen;
        GuiListModel selected;
        for (const auto& item : rows->items)
        {
            const auto* value = item.Find(match);
            if (!value || GuiDataValueToText(*value) != expected) continue;
            if (!item.id || !seen.insert(item.id).second) return false;
            if (const auto* enabled = item.Find("enabled"); enabled && !GuiDataValueToBool(*enabled)) return false;
            selected.items.push_back({item.id, {}, {}});
        }
        if (selected.empty()) return false;
        const auto first = selected.items.front().id;
        const auto size = selected.size();
        if (size == 1) selected.items.clear();
        const auto* previous = registry_->FindList(target);
        selected.revision = previous ? previous->revision + 1 : 1;
        registry_->SetList(target, std::move(selected));
        registry_->Set(primary, std::to_string(first));
        registry_->Set(count, static_cast<std::int64_t>(size));
        registry_->Set(many, size > 1);
        return true;
    }
    if (operation == "clear_list" || operation == "replace_list" || operation == "append_list_item")
    {
        const auto* existing = registry_->FindList(target);
        GuiListModel output;
        output.revision = existing ? existing->revision + 1 : 1;
        if (operation == "clear_list")
        {
            registry_->SetList(target, std::move(output));
            return true;
        }
        const auto limitText = resolve(FindParameter(context, "max_items"));
        std::uint64_t maximum = 0;
        const auto parsed = std::from_chars(limitText.data(), limitText.data() + limitText.size(), maximum);
        if (parsed.ec != std::errc{} || parsed.ptr != limitText.data() + limitText.size() || !maximum)
            return false;
        const auto sourceParameter = FindParameter(context, "source");
        const auto sourceName = sourceParameter.empty() ? context.ListSource() : resolve(sourceParameter);
        if (sourceName.empty()) return false;
        const auto* source = registry_->FindList(sourceName);
        if (!source) return false;
        auto next = nextLocalItemId_;
        std::vector<GuiListItem> selected;
        if (operation == "replace_list")
        {
            if (context.hasListItemId)
            {
                if (!eventRow) return false;
                if (const auto* enabled = eventRow->Find("enabled"); enabled && !GuiDataValueToBool(*enabled))
                    return false;
            }
            selected = source->items;
        }
        else
        {
            if (!context.hasListItemId) return false;
            const auto* found = sourceName == context.ListSource() ? eventRow
                : registry_->FindStableListItem(sourceName, context.listItemId);
            if (!found) return false;
            if (const auto* enabled = found->Find("enabled"); enabled && !GuiDataValueToBool(*enabled))
                return false;
            if (existing) output.items = existing->items;
            selected.push_back(*found);
        }
        if (output.items.size() > maximum || selected.size() > maximum - output.items.size()) return false;
        std::set<std::uint64_t> occupied;
        for (const auto& item : output.items) occupied.insert(item.id);
        for (const auto& item : selected) occupied.insert(item.id);
        for (auto& item : selected)
        {
            while (occupied.count(next) && next < static_cast<std::uint64_t>(INT64_MAX)) ++next;
            if (!next || next >= static_cast<std::uint64_t>(INT64_MAX)) return false;
            item.id = next++;
            item.fields["id"] = static_cast<std::int64_t>(item.id);
            occupied.insert(item.id);
            output.items.push_back(std::move(item));
        }
        const auto sortField = FindParameter(context, "sort_field");
        if (!sortField.empty())
        {
            std::optional<bool> numeric;
            for (const auto& item : output.items)
            {
                const auto* value = item.Find(sortField);
                if (!value) return false;
                const bool number = std::holds_alternative<std::int64_t>(*value) || std::holds_alternative<double>(*value);
                if ((!number && !std::holds_alternative<std::string>(*value)) || (numeric && *numeric != number))
                    return false;
                if (number && !std::isfinite(GuiDataValueToNumber(*value))) return false;
                numeric = number;
            }
            std::stable_sort(output.items.begin(), output.items.end(), [&](const GuiListItem& first, const GuiListItem& second) {
                const auto* firstInteger = std::get_if<std::int64_t>(first.Find(sortField));
                const auto* secondInteger = std::get_if<std::int64_t>(second.Find(sortField));
                if (firstInteger && secondInteger) return *firstInteger < *secondInteger;
                if (numeric.value_or(false))
                    return GuiDataValueToNumber(*first.Find(sortField)) < GuiDataValueToNumber(*second.Find(sortField));
                return GuiDataValueToText(*first.Find(sortField)) < GuiDataValueToText(*second.Find(sortField));
            });
        }
        registry_->SetList(target, std::move(output));
        nextLocalItemId_ = next;
        return true;
    }
    if (operation == "copy_list_item"
        || operation == "upsert_list_item"
        || operation == "toggle_list_item")
    {
        if (!context.hasListItemId && !context.HasListData() && context.phase.empty() && context.listIndex >= 0)
        {
            const auto* source = registry_->FindList(context.listName);
            const auto index = static_cast<std::size_t>(context.listIndex);
            if (!source || index >= source->items.size()) return false;
            eventRow = registry_->FindStableListItem(context.listName, source->items[index].id);
        }
        if (!eventRow) return false;

        GuiListModel output;
        if (const GuiListModel* existing = registry_->FindList(target))
        {
            output = *existing;
        }
        GuiListItem item = *eventRow;
		if (const GuiDataValue* enabled = item.Find("enabled"))
		{
			if (!GuiDataValueToBool(*enabled))
			{
				return false;
			}
		}
		if (const GuiDataValue* condition = item.Find("enabledwhen"))
		{
			if (!registry_->EvaluateCondition(
					GuiDataValueToText(*condition)
				))
			{
				return false;
			}
		}
        for (const auto& parameter : context.parameters)
        {
            constexpr std::string_view prefix = "field.";
            if (parameter.first.rfind(prefix, 0) != 0)
            {
                continue;
            }
            if (!SetListItemField(
                    item,
                    parameter.first.substr(prefix.size()),
                    resolve(parameter.second)
                ))
            {
                return false;
            }
        }
		const std::string sequenceField = Lower(
			FindParameter(context, "sequence_field")
		);
		if (!sequenceField.empty())
		{
			double nextValue = 1.0;
			for (const GuiListItem& existing : output.items)
			{
				if (const GuiDataValue* value = existing.Find(sequenceField))
				{
					nextValue = std::max(
						nextValue,
						GuiDataValueToNumber(*value) + 1.0
					);
				}
			}
			if (!SetListItemField(
					item,
					sequenceField,
					std::to_string(
						static_cast<int64_t>(std::llround(nextValue))
					)
				))
			{
				return false;
			}
		}
        const auto matchField = Lower(FindParameter(context, "match_field"));
        const auto* expected = matchField.empty() ? nullptr : item.Find(matchField);
        if (!matchField.empty() && !ValidListMatchValue(expected)) return false;
        const auto matches = [&](const GuiListItem& candidate) {
            if (matchField.empty()) return candidate.id == item.id;
            const auto* actual = candidate.Find(matchField);
            return ValidListMatchValue(actual) && *actual == *expected;
        };
        const auto found = std::find_if(output.items.begin(), output.items.end(), matches);
        if (found != output.items.end()
            && std::find_if(found + 1, output.items.end(), matches) != output.items.end())
            return false;
        if (operation == "toggle_list_item" && found != output.items.end())
        {
            output.items.erase(found);
            ++output.revision;
            registry_->SetList(target, std::move(output));
            return true;
        }
        if (!matchField.empty() && std::any_of(output.items.begin(), output.items.end(),
                [&](const GuiListItem& candidate) {
                    return candidate.id == item.id
                        && (found == output.items.end() || &candidate != &*found);
                }))
            return false;
		const std::vector<std::string> rejectFields = SplitFieldNames(
			FindParameter(context, "reject_matching_fields")
		);
		if (!rejectFields.empty())
		{
			for (const GuiListItem& existing : output.items)
			{
				bool matches = true;
				for (const std::string& field : rejectFields)
				{
					const GuiDataValue* expected = item.Find(field);
					const GuiDataValue* actual = existing.Find(field);
					if (!expected
						|| !actual
						|| GuiDataValueToText(*expected)
							!= GuiDataValueToText(*actual))
					{
						matches = false;
						break;
					}
				}
				if (matches)
				{
					return false;
				}
			}
		}
        if (found == output.items.end())
        {
            output.items.push_back(std::move(item));
        }
        else
        {
			const std::string rejectExisting = Lower(
				FindParameter(context, "reject_existing")
			);
			if (rejectExisting == "yes"
				|| rejectExisting == "true"
				|| rejectExisting == "1")
			{
				return false;
			}
            *found = std::move(item);
        }
        ++output.revision;
        registry_->SetList(target, std::move(output));
        return true;
    }
	if (operation == "remove_list_item"
		|| operation == "erase_list_item")
	{
        const auto matchField = Lower(FindParameter(context, "match_field"));
        if (!matchField.empty())
        {
            const auto* expected = eventRow ? eventRow->Find(matchField) : nullptr;
            const auto* existing = registry_->FindList(target);
            if (!ValidListMatchValue(expected) || !existing) return false;
            GuiListModel output = *existing;
            const auto matches = [&](const GuiListItem& candidate) {
                const auto* actual = candidate.Find(matchField);
                return ValidListMatchValue(actual) && *actual == *expected;
            };
            const auto found = std::find_if(output.items.begin(), output.items.end(), matches);
            if (found == output.items.end()
                || std::find_if(found + 1, output.items.end(), matches) != output.items.end())
                return false;
            output.items.erase(found);
            ++output.revision;
            registry_->SetList(target, std::move(output));
            return true;
        }
		if (!context.hasListItemId || !context.listItemId)
		{
			return false;
		}
		const GuiListModel* existing = registry_->FindList(target);
		if (!existing)
		{
			return false;
		}
		GuiListModel output = *existing;
		const auto found = std::remove_if(
			output.items.begin(),
			output.items.end(),
			[&context](const GuiListItem& item)
			{
				return item.id == context.listItemId;
			}
		);
		if (output.items.end() - found != 1)
		{
			return false;
		}
		output.items.erase(found, output.items.end());
		++output.revision;
		registry_->SetList(target, std::move(output));
		return true;
	}
    if (operation == "update_list_item")
    {
        if (!context.hasListItemId || !context.listItemId)
        {
            return false;
        }
        const GuiListModel* existing = registry_->FindList(target);
        if (!existing)
        {
            return false;
        }
        GuiListModel output = *existing;
		const std::string matchingField = Lower(
			FindParameter(context, "update_matching_field")
		);
		const std::string matchingValue = matchingField.empty()
			? std::string{}
			: FindParameter(context, matchingField);
		bool changed = false;
		for (GuiListItem& item : output.items)
		{
			bool selected = item.id == context.listItemId;
			if (!matchingField.empty())
			{
				const GuiDataValue* value = item.Find(matchingField);
				selected = value
					&& GuiDataValueToText(*value) == matchingValue;
			}
			if (!selected)
			{
				continue;
			}
			if (matchingField.empty() && changed) return false;
			for (const auto& parameter : context.parameters)
			{
				constexpr std::string_view prefix = "field.";
				if (parameter.first.rfind(prefix, 0) != 0)
				{
					continue;
				}
				if (!SetListItemField(
						item,
						parameter.first.substr(prefix.size()),
						resolve(parameter.second)
					))
				{
					return false;
				}
			}
			changed = true;
		}
		if (!changed)
		{
			return false;
		}
        ++output.revision;
        registry_->SetList(target, std::move(output));
        return true;
    }
    return false;
}

}
