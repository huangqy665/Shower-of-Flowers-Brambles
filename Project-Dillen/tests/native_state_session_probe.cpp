#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "declared_session.hpp"
#include "mechanism_ids.hpp"
#include "fixed_point.hpp"
#include "initialization_test_setting.hpp"
#include "package_content_digest.hpp"
#include "product_store.hpp"
#include "standalone_session.hpp"
#include "runtime_persistence.hpp"

namespace {

bool CheckSealedOpenings(dillen::host::StandaloneSessionConfig config, const std::vector<std::uint8_t>& baseline)
{
    using namespace dillen;
    config.eventRetention = runtime::WorldEventRetention::DispatchOnly;
    config.openings = authoring::SessionOpeningDeclaration{"sample.opening", "date"};
    std::vector<std::string> phases;
    config.progress = [&](const std::string& phase) { phases.push_back(phase); };
    host::StandaloneSessionReport report;
    auto prepared = host::StandaloneSession::Prepare(config, report);
    if (!prepared || std::count(phases.begin(), phases.end(), "initialization_complete") != 2
        || phases.back() != "openings_sealed: 2") return false;
    host::StandaloneSession session;
    host::StandaloneStartOptions options;
    options.eventRetention = config.eventRetention;
    options.worldClock = config.worldClock;
    options.progress = config.progress;
    const auto select = [&](std::uint32_t year) {
        phases.clear();
        options.nativeStateDate = parser::NativeStateDate{year, 1, 1};
        options.worldClock->initialDate = {year, 1, 1, 0};
        return session.StartPrepared(prepared, options, report) && session.FinishInitialization(report, options.progress)
            && phases == std::vector<std::string>{"opening_activated"};
    };
    const persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> image;
    if (!select(1936) || !persistence.Save(session.Runtime(), image) || image != baseline) return false;
    const auto* catalog = &session.Catalog();
    if (!session.Runtime().RunTick(1) || session.Runtime().CaptureOpening() || !select(1937) || &session.Catalog() != catalog
        || !persistence.Save(session.Runtime(), image) || image == baseline
        || select(1938) || session.IsReady() || !phases.empty()
        || !select(1936) || !persistence.Save(session.Runtime(), image) || image != baseline) return false;
    options.pauseAfterInitialProgram = "sample.resource.stage::checkpoint";
    if (select(1936) || session.IsReady() || !phases.empty()) return false;
    config.openings->dateField = "missing";
    if (host::StandaloneSession::Prepare(config, report) || report) return false;
    std::cout << "Sealed openings: unique dates, no selection replay, stable bytes, unknown date rejected\n";
    return true;
}

bool CheckOpeningProducts(dillen::host::StandaloneSessionConfig config)
{
    using namespace dillen;
    const tests::InitializationTestSetting root{"DILLEN_INITIALIZATION_CACHE"};
    const tests::InitializationTestSetting mode{"DILLEN_INITIALIZATION_MODE"};
    const auto cache = (config.contentRoot.parent_path() / "products").generic_u8string();
    if (!root.Set(reinterpret_cast<const char*>(cache.c_str())) || !mode.Set("auto")) return false;
    std::vector<std::string> phases;
    config.eventRetention = runtime::WorldEventRetention::DispatchOnly;
    config.prepareProducts = true;
    config.progress = [&](const std::string& phase) { phases.push_back(phase); };
    config.preparation = host::SessionPreparation::ContentOnly;
    host::StandaloneSessionReport report;
    const auto count = [&](const char* name) { return std::count(phases.begin(), phases.end(), name); };
    if (!host::StandaloneSession::Prepare(config, report) || count("build_world") || count("content_stored") != 1)
        return false;
    config.openings = authoring::SessionOpeningDeclaration{"sample.opening", "date"};
    config.preparation = host::SessionPreparation::ExportOpenings;
    phases.clear();
    if (!host::StandaloneSession::Prepare(config, report) || count("build_world") != 1
        || count("initialization_complete") != 2 || count("content_hit") != 1) return false;
    phases.clear();
    if (!host::StandaloneSession::Prepare(config, report) || count("bookmark_hit") != 2
        || count("build_world") || count("initialization_complete")) return false;
    config.preparation = host::SessionPreparation::Frozen;
    if (!host::StandaloneSession::Prepare(config, report)) return false;
    config.preparation = host::SessionPreparation::ExportOpenings;
    const initialization::ProductStore products(config);
    host::StandaloneStartOptions options;
    options.eventRetention = config.eventRetention;
    options.worldClock = config.worldClock;
    options.nativeStateDate = config.nativeStateDate;
    std::string saved;
    if (!products.Read(initialization::BookmarkProduct(options), saved)) return false;
    options.worldClock->initialDate.year = 1937;
    options.nativeStateDate->year = 1937;
    products.Write(initialization::BookmarkProduct(options), saved);
    for (const auto preparation : {host::SessionPreparation::ExportOpenings, host::SessionPreparation::Frozen})
    {
        config.preparation = preparation;
        phases.clear();
        if (host::StandaloneSession::Prepare(config, report) || count("initialization_complete")
            || report.message.find("1937.1.1: Prepared world clock does not match opening") == std::string::npos)
            return false;
    }
    std::cout << "Opening products: one baseline, cold and hot export, wrong-date payload rejected twice\n";
    return true;
}

bool CheckDeclaredOpening(const std::filesystem::path& directory, dillen::parser::NativeStateDate date,
    const std::vector<std::uint8_t>& baseline)
{
    using namespace dillen;
    const auto path = directory / "opening.dsession";
    {
        std::ofstream output(path);
        output << R"(session = {
            root = { name = sample.resource.root version = 1 }
            source = { name = standalone_content path = content }
            require_native_binding = yes retain_events = yes
            preview_until = sample.resource.stage::checkpoint
            clock = { entity_type = dillen.world.state entity = sample.resource.world component = dillen.world.clock version = 1
                calendar = calendar origin_units = origin_units origin_tick = origin_tick initialized = initialized
                units_per_day = units_per_day units_per_tick = units_per_tick month_lengths = month_lengths }
        })";
        if (!output) return false;
    }
    host::DeclaredSession session;
    host::StandaloneSessionReport report;
    if (!session.Prepare(path, report)) return false;
    std::weak_ptr<bool> previewLifetime;
    {
        auto deferred = std::make_shared<bool>(false);
        previewLifetime = deferred;
        if (!session.Select(date, report, [deferred](const std::string& phase) {
            if (phase == "initialization_deferred: sample.resource.stage::checkpoint") *deferred = true;
        }) || !*deferred) return false;
    }
    if (!previewLifetime.expired() || session.HasBegun() || !session.Session()->HasDeferredInitialization()) return false;
    const std::string program = "dillen.country.resource_initialization::initialize";
    std::vector<std::string> phases;
    const auto observe = [&](const std::string& phase) {
        std::cout << "Declared Begin: " << phase << std::endl;
        phases.push_back(phase);
    };
    std::vector<std::uint8_t> bytes;
    std::string message;
    if (!session.Begin(report, observe) || !session.HasBegun() || session.Session()->HasDeferredInitialization()
        || phases.size() != 6 || phases[0].rfind("initialization_resumed: workers=", 0) != 0
        || phases[1] != "initialize_program: " + program
        || phases[2].rfind("initialize_program_complete: " + program + " subjects=1 ", 0) != 0
        || phases[3] != "replay_history: " + program + " records=1" || phases[4] != "replay_history_complete: " + program
        || phases[5] != "initialization_complete" || !session.Save(bytes, message) || bytes != baseline) return false;
    phases.clear();
    if (!session.Begin(report, observe) || !phases.empty()) return false;
    if (!session.Select(date, report) || !session.Session()->Runtime().RunTick(1)
        || session.Begin(report) || report.status != host::StandaloneSessionStatus::InitialWorldProgramFailed) return false;
    if (session.Begin(report) || session.HasBegun())
    {
        std::cerr << "Begin accepted a discarded opening after a preview revision mismatch\n";
        return false;
    }
    return session.Select(date, report) && session.Session()->HasDeferredInitialization()
        && session.Begin(report) && session.Save(bytes, message) && bytes == baseline;
}

bool CheckResourceStockpileInitialization()
{
    using namespace dillen;
    using Value = kernel::MechanismValue;
    std::map<std::string, std::string> files;
    const auto copySource = [&](const std::string& target, const std::string& source) {
        std::ifstream input(source, std::ios::binary);
        if (!input) return false;
        files[target] = std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        return true;
    };
    if (!copySource("components/resource_initialization.dcomponent", "Dillen-Game/country/contracts/components/resource_initialization.dcomponent")
        || !copySource("components/stockpiles.dcomponent", "Dillen-Game/country/contracts/components/stockpiles.dcomponent")
        || !copySource("components/sentiment.dcomponent", "Dillen-Game/country/contracts/components/sentiment.dcomponent")
        || !copySource("components/base_values.dcomponent", "Dillen-Game/map/contracts/components/base_values.dcomponent")
        || !copySource("components/origin.dcomponent", "Dillen-Game/common/contracts/components/initialization.dcomponent")
        || !copySource("components/clock.dcomponent", "Dillen-Game/common/contracts/components/clock.dcomponent")
        || !copySource("static/schemas/calendar.ddefschema", "Dillen-Game/common/static_contracts/static/schemas/calendar.ddefschema")
        || !copySource("static/schemas/resource_initialization.ddefschema", "Dillen-Game/country/contracts/static/schemas/resource_initialization.ddefschema")
        || !copySource("static/definitions/resource_initialization.dstatic", "Dillen-Game/country/native/static/definitions/resource_initialization.dstatic")
        || !copySource("initialization/resource_stockpiles.dsource", "Dillen-Game/country/native/initialization/resource_stockpiles.dsource")
        || !copySource("initialization/resource_stockpiles.txt", "Dillen-Game/country/native/initialization/resource_stockpiles.txt")
        || !copySource("relations/schemas/controller.drelation", "Dillen-Game/country/contracts/relations/schemas/controls_region.drelation")
        || !copySource("relations/schemas/owner.drelation", "Dillen-Game/country/contracts/relations/schemas/owns_region.drelation")) return false;
    files["components/identity.dcomponent"] = R"(
        component_schema = { name = sample.resource.identity version = 1 fields = {
            field = { name = code kind = string required = yes }
            field = { name = checkpoint kind = boolean required = yes default = no }
            field = { name = preview_events kind = list required = yes default = { list = {} } }
            field = { name = play_events kind = list required = yes default = { list = {} } }
        } }
    )";
    files["initialization/checkpoint.dsource"] = R"(
        source_layout = { binding = {
            name = sample.resource.checkpoint pattern = initialization/checkpoint.txt content_type = sample.resource.checkpoint
            interaction = { namespace = sample.resource.stage item_path = initializer identity = field:id subject_type = dillen.country
                predicate = trigger commit_predicate = trigger unguarded_invocation_field = invoke unguarded_invocation_value = explicit effect = effect }
            operator = { name = mark_checkpoint role = effect argument_type = boolean operation = set_component_field
                component = sample.resource.identity field = checkpoint }
        } binding = {
            name = sample.resource.commands pattern = commands/unused.txt content_type = sample.resource.commands
            operator = { name = change_marked role = effect argument_type = boolean body = {
                scope = { root = current name = country required_entity_type = dillen.country }
                minimum_matches = 1 require_trigger = yes
                trigger = { compare = { left = { field = { source = component component = sample.resource.identity name = checkpoint context = country } } op = eq right = yes } }
                sequence = { set_component_field = { target = country component = sample.resource.identity field = checkpoint value = "$argument" } }
            } }
            operator = { name = change role = effect argument_type = boolean body = {
                scope = { root = current }
                sequence = { apply_effect = { library = sample.resource.commands operator = change_marked target = current argument = "$argument" } }
            } }
        } }
    )";
    files["initialization/checkpoint.txt"] = R"(
        initializer = { id = checkpoint invoke = explicit effect = { mark_checkpoint = yes } }
        samples = { preview = { effect = { mark_checkpoint = no } } play = { effect = { mark_checkpoint = yes } } }
    )";
    files["static/schemas/opening.ddefschema"] = R"(
        static_definition_schema = { name = sample.opening version = 1
            fields = { field = { name = date kind = string required = yes } } }
    )";
    for (const std::string id : {"first", "alias", "second"})
        files["static/definitions/" + id + ".dstatic"] = "static_definition = { name = sample.opening." + id
            + " type = sample.opening schema_version = 1 fields = { date = \""
            + (id == "second" ? "1937.1.1" : "1936.1.1") + "\" } }";
    files["static/definitions/calendar.dstatic"] = R"(
        static_definition = { name = sample.resource.calendar type = dillen.calendar.definition schema_version = 1 fields = {
            units_per_day = 24 units_per_tick = 1 month_lengths = { list = { 31 28 31 30 31 30 31 31 30 31 30 31 } }
        } }
    )";
    files["entities/world.dentity"] = R"(
        entity_definition = { name = sample.resource.world entity_type = dillen.world.state components = {
            component = { type = dillen.world.clock schema_version = 1 fields = {
                calendar = { reference = { type = dillen.calendar.definition name = sample.resource.calendar } }
            } }
        } }
    )";
    for (const std::string code : {"a", "b", "c", "d", "e", "f", "g", "h"})
        files["entities/country_" + code + ".dentity"] =
            "entity_definition = { name = sample.resource.country_" + code + " entity_type = dillen.country components = { "
            "component = { type = sample.resource.identity schema_version = 1 fields = { code = " + code + " } } "
            "component = { type = dillen.country.stockpiles schema_version = 1 } "
            "component = { type = dillen.country.sentiment schema_version = 1 } "
            "component = { type = dillen.source.initialization schema_version = 1 } } }";
    for (const std::string code : {"1", "2", "3", "4"})
        files["entities/province_" + code + ".dentity"] =
            "entity_definition = { name = sample.resource.province_" + code + " entity_type = dillen.map.region components = { "
            "component = { type = sample.resource.identity schema_version = 1 fields = { code = \"" + code + "\" } } "
            "component = { type = dillen.map.base_values schema_version = 1 } "
            "component = { type = dillen.source.initialization schema_version = 1 } } }";
    files["relations/definitions/unknown.drelationtable"] = R"(
        relation_table = {
            relation = dillen.country.controls_region schema_version = 1 name_prefix = sample.resource.control.
            source_entity_type = dillen.country target_entity_type = dillen.map.region
            source_prefix = sample.resource.country_ target_prefix = sample.resource.province_
            rows = { row = { missing c 4 } }
        }
    )";
    std::string countryFields;
    for (const std::string resource : {"energy", "metal", "rare_materials", "crude_oil", "supplies", "fuel", "money"})
        countryFields += "field = { source = " + resource + " component = dillen.country.stockpiles target = amounts member = "
            + resource + " member_kind = decimal } ";
    std::string provinceFields;
    for (const std::string resource : {"energy", "metal", "rare_materials", "crude_oil"})
        provinceFields += "field = { source = " + resource + " component = dillen.map.base_values target = amounts member = "
            + resource + " member_kind = decimal } ";
    files["history/source_layout.dsource"] = R"(
        source_layout = {
            binding = { name = sample.resource.country pattern = history/countries/*.txt content_type = sample.resource.country mode = document state = {
                subject_type = dillen.country identity_component = sample.resource.identity identity_field = code identity_source_field = id
                date_format = ymd_dots precedence = baseline_then_chronological
                provenance_component = dillen.source.initialization provenance_field = history
                field = { source = preview_event component = sample.resource.identity target = preview_events operation = append_record record_value_member = name
                    replay_content_type = sample.resource.checkpoint replay_group = samples replay_effect = effect replay_after = sample.resource.stage::checkpoint }
                field = { source = play_event component = sample.resource.identity target = play_events operation = append_record record_value_member = name
                    replay_content_type = sample.resource.checkpoint replay_group = samples replay_effect = effect replay_after = dillen.country.resource_initialization::initialize }
    )" + countryFields + R"(
            } }
            binding = { name = sample.resource.province pattern = history/provinces/*.txt content_type = sample.resource.province mode = document state = {
                subject_type = dillen.map.region identity_component = sample.resource.identity identity_field = code identity_source_field = id
                date_format = ymd_dots precedence = baseline_then_chronological relation_baseline = empty
                provenance_component = dillen.source.initialization provenance_field = history
                relation = { source = controller type = dillen.country.controls_region direction = incoming operation = set
                    entity_type = dillen.country identity_component = sample.resource.identity identity_field = code }
                relation = { source = owner type = dillen.country.owns_region direction = incoming operation = set
                    entity_type = dillen.country identity_component = sample.resource.identity identity_field = code }
    )" + provinceFields + " } } }";
    files["history/countries/a.txt"] = "id = a energy = 0.0 supplies = 8.5 money = 2.0 preview_event = preview play_event = play";
    files["history/countries/b.txt"] = "id = b fuel = 0.0";
    files["history/countries/c.txt"] = "id = c metal = 55.0";
    files["history/countries/d.txt"] = "id = d";
    files["history/provinces/1.txt"] = "id = 1 owner = a controller = b energy = 3.5 metal = 2.0 1937.1.1 = { controller = a energy = 5.0 metal = 3.0 }";
    files["history/provinces/2.txt"] = "id = 2 owner = b controller = a energy = 4.0 metal = 1.25";
    files["history/provinces/3.txt"] = "id = 3 owner = b controller = a";
    files["rulesets/resources.druleset"] = R"(
        root_ruleset = { name = sample.resource.root version = 1
            required_packages = { requirement = { name = sample.resource.package minimum_major = 1 minimum_minor = 0 minimum_patch = 0 } }
            required_components = { sample.resource.identity = 1 dillen.country.stockpiles = 1 dillen.country.sentiment = 1
                dillen.map.base_values = 1 dillen.source.initialization = 1 dillen.world.clock = 1 dillen.country.resource_initialization = 1 }
            required_relations = { dillen.country.controls_region = 1 dillen.country.owns_region = 1 }
            required_static_definitions = { all = yes } required_entity_definitions = { all = yes } required_relation_definitions = { all = yes }
            required_context_programs = { sample.resource.stage::checkpoint dillen.country.resource_initialization::initialize }
            initial_entity_components = { attach = { source_package = sample.resource.package entity_type = dillen.country
                component = dillen.country.resource_initialization schema_version = 1 } }
            initial_world_programs = { program = { name = sample.resource.stage::checkpoint entity_type = dillen.country instruction_budget = 512 }
                program = { name = dillen.country.resource_initialization::initialize
                entity_type = dillen.world.state instruction_budget = 200000 } }
        }
    )";
    std::vector<kernel::PackageContentSource> sources;
    for (const auto& file : files) sources.push_back({file.first, file.second});
    files["packages/resources.dpackage"] = "package_manifest = { name = sample.resource.package version_major = 1 version_minor = 0 "
        "version_patch = 0 load_priority = 0 content_digest = \"" + kernel::ComputePackageContentDigest(sources) + "\" }";
    struct FixtureDirectory
    {
        std::filesystem::path path;
        ~FixtureDirectory()
        {
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
        }
    };
    const auto temporary = std::filesystem::temp_directory_path() / ("dillen_resource_initialization_"
        + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!std::filesystem::create_directory(temporary)) return false;
    const FixtureDirectory fixture{temporary};
    for (const auto& file : files)
    {
        const auto path = fixture.path / "content" / file.first;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary);
        output << file.second;
        if (!output) return false;
    }
    const auto country = [](const std::string& code) {
        return kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.country"), "sample.resource.country_" + code));
    };
    const auto province = [](const std::string& code) {
        return kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.map.region"), "sample.resource.province_" + code));
    };
    const auto world = kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.world.state"), "sample.resource.world"));
    std::vector<std::string> progressPhases;
    host::StandaloneSessionConfig config;
    config.progress = [&](const std::string& phase) { progressPhases.push_back(phase); };
    config.contentRoot = fixture.path / "content";
    config.rulesets.root = {kernel::StableRulesetId("sample.resource.root"), "sample.resource.root", 1};
    config.nativeStateDate = parser::NativeStateDate{1936, 1, 1};
    config.requireNativeSemanticBinding = true;
    config.worldClock = host::WorldClockConfiguration{
        {world, kernel::StableComponentTypeId("dillen.world.clock"), 1, "calendar", "origin_units", "origin_tick", "initialized",
            "units_per_day", "units_per_tick", "month_lengths"}, {1936, 1, 1, 0}};
    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    const auto start = [&] {
        progressPhases.clear();
        if (session.Start(config, report))
        {
            auto position = progressPhases.cbegin();
            for (const std::string phase : {"source_layouts", "parse_content", "resolve_and_freeze", "build_world",
                    "initialize_history", "initialize_program: dillen.country.resource_initialization::initialize"})
            {
                position = std::find(position, progressPhases.cend(), phase);
                if (position == progressPhases.cend())
                {
                    std::cerr << "Missing or out-of-order resource initialization progress: " << phase << '\n';
                    return false;
                }
                ++position;
            }
            return true;
        }
        std::cerr << report.message << '\n';
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return false;
    };
    if (!start()) return false;
    const auto read = [&](kernel::EntityId entity, const std::string& component, const std::string& field) -> const Value& {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, field);
        const auto* record = session.World().Components().Find(entity, type);
        if (!slot || !record) throw std::runtime_error("Missing resource initialization test field");
        return record->values.at(slot->value);
    };
    const auto stock = [&](const std::string& code) -> const Value::Object& {
        return std::get<Value::Object>(read(country(code), "dillen.country.stockpiles", "amounts").data);
    };
    const auto records = [&](const std::string& code) -> const Value::Object& {
        return std::get<Value::Object>(read(country(code), "dillen.country.resource_initialization", "records").data);
    };
    if (session.World().Tick() != 0 || stock("a").at("energy") != Value(0.0)
        || stock("a").at("metal") != Value(37.5) || stock("b").at("energy") != Value(105.0)
        || stock("b").at("metal") != Value(60.0) || stock("b").at("fuel") != Value(0.0)
        || stock("a").at("supplies") != Value(8.5) || stock("a").at("money") != Value(2.0)
        || stock("a").at("manpower") != Value(0.0)
        || read(country("a"), "dillen.country.sentiment", "dissent") != Value(0.0)
        || stock("c").count("energy") || stock("c").at("metal") != Value(55.0)
        || stock("d").at("energy") != Value(0.0) || stock("d").at("crude_oil") != Value(0.0)) return false;
    for (const std::string resource : {"supplies", "fuel", "money"})
    {
        const auto& missing = std::get<Value::Object>(records("d").at(resource).data);
        if (stock("d").count(resource) || missing.count("amount")
            || missing.at("status") != Value("missing_country_startup_production")
            || std::get<std::string>(missing.at("reason").data).empty()) return false;
    }
    const auto& metal = std::get<Value::Object>(records("a").at("metal").data);
    if (metal.at("base_total") != Value(1.25) || std::get<Value::List>(metal.at("provinces").data).size() != 2
        || std::get<Value::Object>(records("c").at("energy").data).at("status") != Value("missing_province_sources")) return false;
    for (const auto& entry : std::get<Value::List>(metal.at("provinces").data))
    {
        const auto& trace = std::get<Value::Object>(entry.data);
        const auto& reference = std::get<kernel::MechanismReference>(trace.at("province").data);
        if (trace.size() != 2 || !trace.count("amount") || reference.kind != kernel::MechanismReferenceKind::Entity
            || reference.type != kernel::StableEntityTypeId("dillen.map.region").value
            || (reference.value != province("2").value && reference.value != province("3").value)) return false;
        const auto& history = std::get<Value::Object>(read(kernel::EntityId{reference.value}, "dillen.source.initialization", "history").data);
        const auto& fields = std::get<Value::Object>(history.at("fields").data);
        const auto& resourceSource = std::get<Value::Object>(fields.at("metal").data);
        if (history.at("as_of") != Value(Value::List{Value(std::int64_t{1936}), Value(std::int64_t{1}), Value(std::int64_t{1})})
            || std::get<std::string>(history.at("path").data).empty() || std::get<std::string>(history.at("digest").data).empty()
            || std::get<Value::Object>(fields.at("controller").data).at("status") != Value("applied")
            || resourceSource.at("status") != Value(reference.value == province("2").value ? "applied" : "missing")
            || trace.at("amount") != Value(reference.value == province("2").value ? 1.25 : 0.0)) return false;
    }
    const auto& missingEnergy = std::get<Value::Object>(records("c").at("energy").data);
    const auto& missingProvinces = std::get<Value::List>(missingEnergy.at("missing").data);
    if (missingProvinces.size() != 1 || missingEnergy.count("amount")) return false;
    const auto& missingTrace = std::get<Value::Object>(missingProvinces.front().data);
    if (missingTrace.size() != 2 || missingTrace.at("province") != Value(kernel::MechanismReference{
            kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.map.region").value, province("4").value})
        || missingTrace.at("reason") != Value("missing_or_inconsistent_selected_history")) return false;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> baseline, altered, restored, unchanged;
    if (!persistence.Save(session.Runtime(), baseline)) return false;
    if (!CheckDeclaredOpening(fixture.path, *config.nativeStateDate, baseline)) return false;
    if (!CheckSealedOpenings(config, baseline)) return false;
    {
        host::StandaloneSession preview;
        if (preview.HasDeferredInitialization() || preview.FinishInitialization(report)) return false;
        auto frozenConfig = config;
        frozenConfig.nativeSourceRetention = host::NativeSourceRetention::Interactions;
        frozenConfig.requireNativeSemanticBinding = false;
        frozenConfig.rulesets.nativeCommandGroups = {
            {"sample.resource.checkpoint", "sample.resource.stage", "sample.resource.commands", {"change"}}
        };
        frozenConfig.workerThreads = 1;
        if (!CheckOpeningProducts(frozenConfig)) return false;
        auto prepared = host::StandaloneSession::Prepare(frozenConfig, report);
        host::StandaloneStartOptions options;
        options.nativeStateDate = config.nativeStateDate;
        options.worldClock = config.worldClock;
        options.workerThreads = 1;
        options.progress = config.progress;
        options.pauseAfterInitialProgram = "sample.resource.stage::absent";
        if (!prepared || preview.StartPrepared(prepared, options, report) || preview.IsReady()
            || report.status != host::StandaloneSessionStatus::InvalidConfiguration) return false;
        const auto historyFile = config.contentRoot / "history/countries/a.txt";
        const auto detachedHistory = fixture.path / "detached-history";
        std::filesystem::rename(historyFile, detachedHistory);
        options.pauseAfterInitialProgram = "dillen.country.resource_initialization::initialize";
        if (!preview.StartPrepared(prepared, options, report) || preview.HasDeferredInitialization()
            || !persistence.Save(preview.Runtime(), restored) || restored != baseline) return false;
        options.pauseAfterInitialProgram = "sample.resource.stage::checkpoint";
        if (!preview.StartPrepared(prepared, options, report)) return false;
        const auto identity = kernel::StableComponentTypeId("sample.resource.identity");
        const auto marker = preview.Catalog().ResolveComponentFieldSlot(identity, 1, "checkpoint");
        if (!marker) return false;
        kernel::WorldTransaction edit;
        edit.commands.push_back(kernel::WorldCommand::SetComponentField(country("b"), identity, *marker, Value(false)));
        if (!preview.Runtime().ApplyImmediate(edit, 0) || preview.FinishInitialization(report) || preview.IsReady()) return false;
        progressPhases.clear();
        if (!preview.StartPrepared(prepared, options, report) || !preview.IsReady() || !preview.HasDeferredInitialization()) return false;
        for (const std::string phase : {"source_layouts", "parse_content", "resolve_and_freeze", "build_world",
                "initialize_program: dillen.country.resource_initialization::initialize"})
            if (std::find(progressPhases.begin(), progressPhases.end(), phase) != progressPhases.end()) return false;
        prepared.reset();
        const auto previewField = [&](const std::string& code, const std::string& component, const std::string& field, const Value& expected) {
            const auto type = kernel::StableComponentTypeId(component);
            const auto slot = preview.Catalog().ResolveComponentFieldSlot(type, 1, field);
            const auto* record = preview.World().Components().Find(country(code), type);
            return slot && record && record->values[slot->value] == expected;
        };
        const auto* runtime = &preview.Runtime();
        const auto* worldInstance = &preview.World();
        if (!previewField("b", "sample.resource.identity", "checkpoint", Value(true))
            || !previewField("a", "sample.resource.identity", "checkpoint", Value(false))
            || !previewField("a", "dillen.country.resource_initialization", "initialized", Value(false))
            || !preview.FinishInitialization(report) || preview.HasDeferredInitialization()
            || !previewField("a", "sample.resource.identity", "checkpoint", Value(true))
            || &preview.Runtime() != runtime || &preview.World() != worldInstance
            || !persistence.Save(preview.Runtime(), restored) || restored != baseline
            || !preview.FinishInitialization(report)
            || !persistence.Save(preview.Runtime(), unchanged) || unchanged != baseline) return false;
        for (const auto& document : preview.NativeSources())
            if (!document->Operators().empty()) return false;
        const auto* command = preview.FindNativeEffectCommand("sample.resource.commands", "change");
        if (!command || preview.FindNativeEffectCommand("sample.resource.commands", "change_marked")
            || session.FindNativeEffectCommand("sample.resource.commands", "change")) return false;
        kernel::AlgorithmSemanticBuildReport build;
        kernel::AlgorithmSemanticContextTransaction transaction;
        if (authoring::ResolveNativeEffectCommand(*command, {Value(std::int64_t{1})}, preview.Catalog(), transaction, build)
            || transaction.resolved || !authoring::ResolveNativeEffectCommand(*command, {Value(false)}, preview.Catalog(), transaction, build))
            return false;
        runtime::SemanticEffectArguments input;
        input.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, country("a").value, {}};
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 512;
        const auto apply = [&] { return preview.Runtime().ApplySemanticTransaction(transaction, input, preview.World().Tick(), policy); };
        const auto changed = apply();
        if (!changed || !changed.commit || !changed.commit->Changed() || !previewField("a", "sample.resource.identity", "checkpoint", Value(false)))
            return false;
        const auto revision = preview.World().Revision();
        if (apply().status != runtime::SemanticTransactionStatus::EffectsRejected || preview.World().Revision() != revision) return false;
        std::filesystem::rename(detachedHistory, historyFile);
    }
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
        kernel::StableEntityTypeId("dillen.world.state").value, world.value, {}};
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 200000;
    const auto invoke = [&] {
        return session.Runtime().ApplyContextProgram(kernel::StableContextProgramId("dillen.country.resource_initialization::initialize"),
            std::nullopt, arguments, session.World().Tick(), policy);
    };
    const auto initialRevision = session.World().Revision();
    const auto repeated = invoke();
    if (!repeated || !repeated.effects.commands.empty() || session.World().Revision() != initialRevision
        || !persistence.Load(session.Runtime(), baseline)) return false;
    const auto write = [&](kernel::WorldTransaction& transaction, kernel::EntityId entity, const std::string& component,
                           const std::string& field, Value value) {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, field);
        if (!slot) throw std::runtime_error("Missing resource initialization write slot");
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(value)));
    };
    std::size_t contributionCommandCount = 0;
    for (const bool singleProvince : {false, true})
    {
        if (!persistence.Load(session.Runtime(), baseline)) return false;
        auto missingStock = stock("a");
        missingStock.erase("metal");
        kernel::WorldTransaction reset;
        write(reset, country("a"), "dillen.country.resource_initialization", "initialized", Value(false));
        write(reset, country("a"), "dillen.country.stockpiles", "amounts", Value(missingStock));
        if (singleProvince)
            reset.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(
                kernel::StableRelationTypeId("dillen.country.controls_region"), country("a"), province("3"))));
        if (!session.Runtime().ApplyImmediate(reset, 0)) return false;
        const auto result = invoke();
        if (!result || stock("a").at("metal") != Value(37.5)) return false;
        const auto& rebuilt = std::get<Value::Object>(records("a").at("metal").data);
        if (std::get<Value::List>(rebuilt.at("provinces").data).size() != (singleProvince ? 1u : 2u)
            || !std::get<Value::List>(rebuilt.at("missing").data).empty()) return false;
        if (!singleProvince) contributionCommandCount = result.effects.commands.size();
        else if (result.effects.commands.size() != contributionCommandCount) return false;
    }
    std::size_t missingCommandCount = 0;
    for (const bool additionalMissing : {false, true})
    {
        if (!persistence.Load(session.Runtime(), baseline)) return false;
        kernel::WorldTransaction reset;
        write(reset, country("c"), "dillen.country.resource_initialization", "initialized", Value(false));
        if (additionalMissing)
        {
            reset.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(
                kernel::StableRelationTypeId("dillen.country.controls_region"), country("a"), province("3"))));
            reset.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.country.controls_region"),
                country("c"), province("3")));
            write(reset, province("3"), "dillen.source.initialization", "history", Value(Value::Object{}));
        }
        if (!session.Runtime().ApplyImmediate(reset, 0)) return false;
        const auto result = invoke();
        if (!result || stock("c").count("energy")) return false;
        const auto& rebuilt = std::get<Value::Object>(records("c").at("energy").data);
        const auto& missing = std::get<Value::List>(rebuilt.at("missing").data);
        if (missing.size() != (additionalMissing ? 2u : 1u) || rebuilt.count("amount")) return false;
        for (const auto& entry : missing)
        {
            const auto& trace = std::get<Value::Object>(entry.data);
            const auto& reference = std::get<kernel::MechanismReference>(trace.at("province").data);
            if (trace.size() != 2 || trace.at("reason") != Value("missing_or_inconsistent_selected_history")
                || reference.kind != kernel::MechanismReferenceKind::Entity
                || reference.type != kernel::StableEntityTypeId("dillen.map.region").value
                || (reference.value != province("4").value && (!additionalMissing || reference.value != province("3").value))) return false;
        }
        if (!additionalMissing) missingCommandCount = result.effects.commands.size();
        else if (result.effects.commands.size() != missingCommandCount) return false;
    }
    if (!persistence.Load(session.Runtime(), baseline)) return false;
    auto spent = stock("b");
    spent["energy"] = Value(1.0);
    kernel::WorldTransaction spendAndTransfer;
    write(spendAndTransfer, country("b"), "dillen.country.stockpiles", "amounts", Value(spent));
    spendAndTransfer.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(
        kernel::StableRelationTypeId("dillen.country.controls_region"), country("b"), province("1"))));
    spendAndTransfer.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.country.controls_region"), country("a"), province("1")));
    if (!session.Runtime().ApplyImmediate(spendAndTransfer, 0)) return false;
    const auto spentRevision = session.World().Revision();
    const auto afterTransfer = invoke();
    if (!afterTransfer || !afterTransfer.effects.commands.empty() || session.World().Revision() != spentRevision
        || stock("b").at("energy") != Value(1.0) || stock("a").at("metal") != Value(37.5)
        || !persistence.Save(session.Runtime(), altered) || !persistence.Load(session.Runtime(), altered)
        || !persistence.Save(session.Runtime(), restored) || restored != altered) return false;
    for (const Value invalid : {Value("not_a_decimal"), Value(100000000000000.0)})
    {
        if (!persistence.Load(session.Runtime(), baseline)) return false;
        auto missingStock = stock("b");
        missingStock.erase("energy");
        auto corrupted = std::get<Value::Object>(read(province("1"), "dillen.map.base_values", "amounts").data);
        corrupted["energy"] = invalid;
        kernel::WorldTransaction corrupt;
        write(corrupt, country("b"), "dillen.country.resource_initialization", "initialized", Value(false));
        write(corrupt, country("b"), "dillen.country.stockpiles", "amounts", Value(missingStock));
        write(corrupt, province("1"), "dillen.map.base_values", "amounts", Value(corrupted));
        if (!session.Runtime().ApplyImmediate(corrupt, 0) || !persistence.Save(session.Runtime(), altered)
            || invoke() || !persistence.Save(session.Runtime(), unchanged) || unchanged != altered) return false;
    }
    config.nativeStateDate = parser::NativeStateDate{1937, 1, 1};
    config.worldClock->initialDate = {1937, 1, 1, 0};
    if (!start() || stock("a").at("metal") != Value(127.5) || stock("b").at("energy") != Value(0.0)
        || !persistence.Load(session.Runtime(), baseline)
        || !persistence.Save(session.Runtime(), restored) || restored != baseline) return false;
    const auto afterLoad = invoke();
    if (!afterLoad || !afterLoad.effects.commands.empty() || stock("b").at("energy") != Value(105.0)) return false;
    std::cout << "Resource initialization: dated control, source gaps, explicit stocks, overflow rollback and reload passed\n";
    return true;
}

// Interactions retention keeps only interaction documents, detaches every
// operator table and drops all state documents once history is bound -- and
// the world it builds, and what an interaction does to it, is byte for byte
// the world of a session that kept everything.
bool CheckInteractionRetention(dillen::host::StandaloneSessionConfig config)
{
    using namespace dillen;
    config.nativeStateDate = parser::NativeStateDate{1936, 1, 1};
    const auto run = [&](host::NativeSourceRetention retention, host::StandaloneSession& session,
                         std::vector<std::uint8_t>& saved, std::vector<std::string>& phases) {
        auto current = config;
        current.nativeSourceRetention = retention;
        current.progress = [&](const std::string& phase) { phases.push_back(phase); };
        host::StandaloneSessionReport report;
        if (!session.Start(current, report))
        {
            std::cerr << "retention session failed: " << report.message << '\n';
            for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
            return false;
        }
        const auto& interactions = session.BoundNativeInteractions();
        parser::DiagnosticBag diagnostics;
        kernel::AlgorithmSemanticContextTransaction invocation;
        // Dereferences the bound interaction's syntax pointers.
        if (interactions.size() != 1 || !authoring::ResolveNativeInteractionTransaction(
                interactions.front(), "select", session.Catalog(), invocation, diagnostics)) return false;
        const auto actorType = kernel::StableEntityTypeId("sample.native_state.actor");
        const auto actor = kernel::StableEntityId(kernel::StableEntityDefinitionId(actorType, "sample.native_state.first"));
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{
            kernel::AlgorithmSemanticScopeSubjectKind::Entity, actorType.value, actor.value, {}};
        arguments.roles = {std::vector<kernel::MechanismReference>{
            {kernel::MechanismReferenceKind::Entity, actorType.value, actor.value}}};
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 512;
        const auto programId = kernel::StableContextProgramId("sample.native_state::sample");
        session.Runtime().ApplyContextProgram(programId, kernel::StableContextEntryId(programId, "select"),
            arguments, 0, policy);
        persistence::RuntimePersistenceService persistence;
        return static_cast<bool>(persistence.Save(session.Runtime(), saved));
    };
    host::StandaloneSession all, retained;
    std::vector<std::uint8_t> allSaved, retainedSaved;
    std::vector<std::string> allPhases, retainedPhases;
    if (!run(host::NativeSourceRetention::All, all, allSaved, allPhases)
        || !run(host::NativeSourceRetention::Interactions, retained, retainedSaved, retainedPhases))
    {
        std::cerr << "retention: a session did not start or its interaction did not resolve\n";
        return false;
    }
    bool stateKept = false;
    for (const auto& document : all.NativeSources()) stateKept = stateKept || (document && document->stateLayout);
    if (!stateKept)
    {
        std::cerr << "retention: the All session kept no state document, so the check below is vacuous\n";
        return false;
    }
    if (retained.NativeSources().empty() || retained.NativeSources().size() >= all.NativeSources().size())
    {
        std::cerr << "retention: Interactions kept " << retained.NativeSources().size() << " of "
                  << all.NativeSources().size() << " documents\n";
        return false;
    }
    for (const auto& document : retained.NativeSources())
    {
        if (!document || document->interactions.empty() || document->stateLayout)
        {
            std::cerr << "retention: kept a document that is not an interaction document\n";
            return false;
        }
        if (document->SharedOperators())
        {
            std::cerr << "retention: a kept document still holds its operator table\n";
            return false;
        }
    }
    if (std::find_if(retainedPhases.begin(), retainedPhases.end(), [](const std::string& phase) {
            return phase.rfind("native_sources_released: stage=history", 0) == 0; }) == retainedPhases.end()
        || std::find_if(allPhases.begin(), allPhases.end(), [](const std::string& phase) {
            return phase.rfind("native_sources_released", 0) == 0; }) != allPhases.end())
    {
        std::cerr << "retention: release progress does not match the policy\n";
        return false;
    }
    if (retainedSaved != allSaved)
    {
        std::cerr << "retention: the world differs from a session that kept every document\n";
        return false;
    }
    return true;
}

bool CheckClock(dillen::host::StandaloneSessionConfig config)
{
    using namespace dillen;
    const auto entity = kernel::StableEntityId(kernel::StableEntityDefinitionId(
        kernel::StableEntityTypeId("sample.native_state.actor"), "sample.native_state.first"));
    const auto component = kernel::StableComponentTypeId("sample.clock");
    const host::WorldClockBinding binding{entity, component, 1, "profile", "epoch", "started_at", "ready", "day_units", "step_units", "periods"};
    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    host::WorldClockReading reading;
    std::string message;
    std::uint64_t completed = 0;
    if (!session.Start(config, report) || host::ReadWorldClock(session.Runtime(), binding, reading, message)
        || host::AdvanceWorldClock(session.Runtime(), binding, 1, completed, message) || session.World().Tick()) return false;
    config.worldClock = host::WorldClockConfiguration{binding, {2, 1, 2, 0}};
    if (!session.Start(config, report)) { std::cerr << report.message << '\n'; return false; }
    if (!host::ReadWorldClock(session.Runtime(), binding, reading, message)
        || reading.date.year != 2 || reading.date.month != 1 || reading.date.day != 2 || reading.date.unit != 0
        || host::InitializeWorldClock(session.Runtime(), *config.worldClock, message)) return false;
    const auto countComponent = kernel::StableComponentTypeId("sample.native_state.values");
    const auto countSlot = session.Catalog().ResolveComponentFieldSlot(countComponent, 1, "count");
    if (!countSlot) return false;
    kernel::WorldTransaction delayed;
    delayed.commands.push_back(kernel::WorldCommand::SetComponentField(entity, countComponent, *countSlot, kernel::MechanismValue(std::int64_t{42})));
    session.Runtime().Enqueue(delayed, 4);
    if (!host::AdvanceWorldClock(session.Runtime(), binding, 3, completed, message) || completed != 3
        || !host::ReadWorldClock(session.Runtime(), binding, reading, message) || reading.date.unit != 9
        || session.Runtime().Commands().Size() != 1) return false;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> saved, after, replayed;
    if (!persistence.Save(session.Runtime(), saved)
        || !host::AdvanceWorldClock(session.Runtime(), binding, 1, completed, message)
        || !host::ReadWorldClock(session.Runtime(), binding, reading, message)
        || reading.tick != 4 || reading.date.year != 2 || reading.date.month != 2 || reading.date.day != 1 || reading.date.unit != 2
        || session.World().Components().Find(entity, countComponent)->values[countSlot->value] != kernel::MechanismValue(std::int64_t{42})
        || session.Runtime().Commands().Size() != 0 || !persistence.Save(session.Runtime(), after)) return false;
    config.worldClock->initialDate = {7, 2, 3, 1};
    if (!session.Start(config, report) || !persistence.Load(session.Runtime(), saved)
        || !host::ReadWorldClock(session.Runtime(), binding, reading, message) || reading.date.year != 2 || reading.tick != 3
        || !host::AdvanceWorldClock(session.Runtime(), binding, 1, completed, message)
        || !persistence.Save(session.Runtime(), replayed) || replayed != after) return false;
    const auto tick = session.World().Tick();
    const auto revision = session.World().Revision();
    if (host::AdvanceWorldClock(session.Runtime(), binding, std::numeric_limits<std::uint64_t>::max(), completed, message)
        || completed || session.World().Tick() != tick || session.World().Revision() != revision) return false;
    auto invalidBinding = binding;
    invalidBinding.originUnitsField = invalidBinding.originTickField;
    if (host::ReadWorldClock(session.Runtime(), invalidBinding, reading, message)) return false;
    const auto originTick = session.Catalog().ResolveComponentFieldSlot(component, 1, binding.originTickField);
    if (!originTick) return false;
    kernel::WorldTransaction corrupt;
    corrupt.commands.push_back(kernel::WorldCommand::SetComponentField(entity, component, *originTick, kernel::MechanismValue(std::int64_t{100})));
    if (!session.Runtime().ApplyImmediate(corrupt, tick) || host::ReadWorldClock(session.Runtime(), binding, reading, message)) return false;
    config.worldClock->initialDate = {2, 1, 3, 0};
    if (session.Start(config, report) || report.status != host::StandaloneSessionStatus::ClockInitializationFailed || session.IsReady()) return false;
    host::FixedCalendar calendar{24, 1, {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}};
    std::uint64_t units = 0;
    host::CalendarDate date;
    if (!calendar.Encode({1936, 2, 28, 23}, units, message) || !calendar.Decode(units + 1, date, message)
        || date.year != 1936 || date.month != 3 || date.day != 1 || date.unit != 0
        || calendar.Encode({1936, 2, 29, 0}, units, message)
        || !calendar.Encode({1936, 12, 31, 23}, units, message) || !calendar.Decode(units + 1, date, message)
        || date.year != 1937 || date.month != 1 || date.day != 1 || date.unit != 0
        || calendar.Encode({0, 1, 1, 0}, units, message)
        || calendar.Encode({std::numeric_limits<std::uint64_t>::max(), 1, 1, 0}, units, message)) return false;
    calendar.monthLengths = {0};
    if (calendar.Decode(0, date, message)) return false;
    std::cout << "World clock: content calendar, typed source, saved anchor, queued transaction replay and date boundaries passed\n";
    return true;
}

}

int main()
{
    using namespace dillen;
    if (!CheckResourceStockpileInitialization())
    {
        std::cerr << "Resource stockpile initialization contract failed\n";
        return 55;
    }
    host::StandaloneSessionConfig config;
    config.contentRoot =
        "Project-Dillen/tests/fixtures/native_state_session";
    config.requireNativeSemanticBinding = true;
    config.rulesets.root = {
        kernel::StableRulesetId("sample.native_state.root"),
        "sample.native_state.root", 1
    };
    if (!CheckClock(config)) { std::cerr << "World clock contract failed\n"; return 54; }
    if (!CheckInteractionRetention(config)) { std::cerr << "Native source retention contract failed\n"; return 56; }
    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        std::cerr << "Uninitialized native state session failed: "
                  << report.message << '\n';
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << diagnostic << '\n';
        }
        return 1;
    }
    const auto& interactions = session.BoundNativeInteractions();
    if (interactions.size() != 1 || interactions.front().fields.size() != 5
        || !interactions.front().fields[1].resolvedPredicate
        || !interactions.front().fields[2].resolvedPredicate
        || !interactions.front().fields[3].resolvedEffect
        || !interactions.front().fields[4].resolvedEffect
        || interactions.front().commitPredicateIndices != std::vector<std::size_t>{1}
        || !interactions.front().fields[3].resolvedEffect->block.blocks.front()
            .scope.contextRole)
    {
        std::cerr << "Strict session did not resolve native predicates, effects and roles\n";
        return 10;
    }
    const kernel::EntityDefinitionId definition =
        kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId("sample.native_state.actor"),
            "sample.native_state.first"
        );
    const kernel::ComponentTypeId component =
        kernel::StableComponentTypeId("sample.native_state.values");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(
        component, 1, "count"
    );
    const auto readCount = [&]() -> const kernel::MechanismValue*
    {
        const world::ComponentRecord* record = session.World().Components().Find(
            kernel::StableEntityId(definition), component
        );
        return record && slot ? &record->values[slot->value] : nullptr;
    };
    if (!slot || !readCount()
        || *readCount() != kernel::MechanismValue(std::int64_t{0}))
    {
        std::cerr << "Native state applied without an explicit date\n";
        return 2;
    }
    parser::DiagnosticBag interactionDiagnostics;
    kernel::AlgorithmSemanticContextTransaction invocation;
    if (!authoring::ResolveNativeInteractionTransaction(interactions.front(), "select",
            session.Catalog(), invocation, interactionDiagnostics))
    {
        std::cerr << "Declared commit predicate and selected choice did not resolve\n";
        return 11;
    }
    const auto actor = kernel::StableEntityId(definition);
    const auto programId = kernel::StableContextProgramId("sample.native_state::sample");
    const auto entryId = kernel::StableContextEntryId(programId, "select");
    const auto gateId = kernel::StableContextPredicateId(programId, "gate");
    const auto displayId = kernel::StableContextPredicateId(programId, "display_gate");
    const auto* registered = session.Catalog().FindContextProgram(programId);
    if (session.Catalog().ContextProgramCount() != 1 || !registered
        || registered->entries.size() != 1 || registered->entries.front().id != entryId
        || registered->predicates.size() != 2 || !registered->Precondition().resolved
        || session.Catalog().Describe(displayId) != "context_predicate.v1:sample.native_state::sample::display_gate"
        || registered->entries.front().transaction.catalogFingerprint != session.Catalog().Fingerprint()
        || session.Catalog().Describe(programId) != "context_program.v1:sample.native_state::sample"
        || session.Catalog().Describe(entryId) != "context_entry.v1:sample.native_state::sample::select") return 21;
    const auto* declarationSource = session.AuthoringSourceMap().FindDocument(registered->sourceSpan.begin.source);
    const auto* roleSource = session.AuthoringSourceMap().FindDocument(
        registered->entries.front().transaction.effects.subject.roles.front().sourceSpan.begin.source);
    if (!declarationSource || !roleSource
        || declarationSource->canonicalPath.find("interactions/story.txt") == std::string::npos
        || roleSource->canonicalPath.find("interactions/source_layout.dsource") == std::string::npos) return 24;
    const auto& frozenDisplay = registered->predicates.at(displayId);
    const auto* predicateSource = session.AuthoringSourceMap().FindDocument(
        frozenDisplay.predicate.sourceSpan.begin.source);
    if (!predicateSource || predicateSource->canonicalPath.find("interactions/story.txt") == std::string::npos
        || frozenDisplay.predicate.sourceSpan.begin.line != 4) return 31;
    auto invalidGuard = interactions.front();
    for (const auto index : {std::size_t{1}, std::size_t{3}, invalidGuard.fields.size()})
    {
        invalidGuard.commitPredicateIndices = {index};
        invalidGuard.fields[1].predicate.reset();
        parser::DiagnosticBag guardDiagnostics;
        auto staleProgram = invocation;
        if (authoring::ResolveNativeInteractionTransaction(invalidGuard, "select",
                session.Catalog(), staleProgram, guardDiagnostics)
            || staleProgram.resolved || !guardDiagnostics.HasErrors()) return 20;
    }
    const auto actorType = kernel::StableEntityTypeId("sample.native_state.actor");
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{
        kernel::AlgorithmSemanticScopeSubjectKind::Entity, actorType.value, actor.value, {}};
    arguments.roles = {std::vector<kernel::MechanismReference>{
        {kernel::MechanismReferenceKind::Entity, actorType.value, actor.value}}};
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 512;
    const auto invoke = [&] { return session.Runtime().ApplyContextProgram(
        programId, entryId, arguments, 0, policy); };
    if (session.Runtime().ApplyContextProgram(programId, std::nullopt, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::EntryMissing
        || session.Runtime().ApplyContextProgram(programId, kernel::ContextEntryId{}, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::EntryMissing
        || session.Runtime().ApplyContextProgram(kernel::ContextProgramId{}, entryId, arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::ProgramMissing
        || session.Runtime().ApplyContextProgram(programId,
            kernel::StableContextEntryId(programId, "unknown"), arguments, 0, policy).status
            != runtime::SemanticTransactionStatus::EntryMissing) return 22;
    const auto rejected = invoke();
    if (rejected.status != runtime::SemanticTransactionStatus::PreconditionRejected
        || rejected.precondition.outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch
        || rejected.commit || !rejected.effects.commands.empty()) return 12;
    const auto setCount = [&](std::int64_t value) {
        kernel::WorldTransaction transaction;
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField(
            actor, component, *slot, kernel::MechanismValue(value)));
        return session.Runtime().ApplyImmediate(transaction, 0);
    };
    if (!setCount(2)) return 13;
    const auto retainedSnapshot = session.Runtime().AcquireQuerySnapshot();
    const auto queryRevision = session.World().Revision();
    if (session.Runtime().QueryContextPredicate(programId, gateId, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Match
        || session.Runtime().QueryContextPredicate(programId, displayId, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::NoMatch
        || session.Runtime().CheckContextProgram(programId, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Match
        || session.World().Revision() != queryRevision) return 32;
    auto invalidSubject = arguments;
    invalidSubject.subject.reset();
    if (session.Runtime().QueryContextPredicate(programId, gateId, invalidSubject, policy).outcome
        != kernel::AlgorithmSemanticPredicateOutcome::Missing) return 35;
    invalidSubject.subject = arguments.subject;
    invalidSubject.subject->type = kernel::StableEntityTypeId("sample.wrong").value;
    if (session.Runtime().QueryContextPredicate(programId, gateId, invalidSubject, policy).outcome
        != kernel::AlgorithmSemanticPredicateOutcome::Fault) return 36;
    runtime::AlgorithmExecutionBudget queryBudget(policy);
    runtime::SemanticQueryContext query{
        session.Runtime().Query(), session.Runtime().Snapshot(), session.Catalog(), queryBudget};
    query.subject = arguments.subject;
    const auto initiallyEligible = runtime::EvaluateSemanticPredicate(invocation.Precondition(), query);
    const auto independent = runtime::EvaluateSemanticPredicate(
        *interactions.front().fields[2].resolvedPredicate, query);
    if (initiallyEligible.outcome != kernel::AlgorithmSemanticPredicateOutcome::Match
        || independent.outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch
        || !setCount(0)) return 14;
    const auto stale = invoke();
    runtime::AlgorithmExecutionBudget retainedBudget(policy);
    runtime::SemanticQueryContext retainedQuery{*retainedSnapshot, retainedSnapshot->Mechanisms(),
        session.Catalog(), retainedBudget};
    retainedQuery.subject = arguments.subject;
    retainedQuery.roles = arguments.roles;
    if (runtime::EvaluateContextProgramPredicate(programId, gateId, retainedQuery).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::Match
        || session.Runtime().CheckContextProgram(programId, arguments, policy).outcome
            != kernel::AlgorithmSemanticPredicateOutcome::NoMatch) return 33;
    if (stale.status != runtime::SemanticTransactionStatus::PreconditionRejected
        || *readCount() != kernel::MechanismValue(std::int64_t{0}) || !setCount(2)) return 15;
    const auto revision = session.World().Revision();
    auto missingSource = arguments;
    missingSource.roles.clear();
    const auto missing = session.Runtime().ApplySemanticTransaction(invocation, missingSource, 0, policy);
    if (missing.status != runtime::SemanticTransactionStatus::EffectsRejected || missing.commit
        || !missing.effects.commands.empty() || session.World().Revision() != revision
        || *readCount() != kernel::MechanismValue(std::int64_t{2})) return 16;
    auto wrongCatalog = invocation;
    wrongCatalog.catalogFingerprint.high ^= 1;
    if (session.Runtime().ApplySemanticTransaction(wrongCatalog, arguments, 0, policy).status
        != runtime::SemanticTransactionStatus::CatalogMismatch) return 17;
    auto tiny = policy;
    tiny.instructionBudget = 1;
    const auto queryStarved = session.Runtime().QueryContextPredicate(programId, displayId, arguments, tiny);
    if (!queryStarved.budgetExceeded || queryStarved.outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault
        || queryStarved.sourceSpan.begin.source == 0) return 34;
    const auto starved = session.Runtime().ApplySemanticTransaction(invocation, arguments, 0, tiny);
    if (starved.status != runtime::SemanticTransactionStatus::PreconditionRejected
        || !starved.precondition.budgetExceeded || starved.commit) return 18;
    const auto applied = invoke();
    if (!applied || !applied.commit || !*applied.commit || applied.effects.commands.size() != 3
        || *readCount() != kernel::MechanismValue(std::int64_t{5})) return 19;
    bool incrementChecked = false;
    for (const auto& source : session.NativeSources())
    {
        if (source->interactions.empty()) continue;
        parser::NativeSourceDocument incrementSource;
        incrementSource.structured = source->structured;
        incrementSource.interactions = source->interactions;
        auto operators = source->Operators();
        for (auto& declaration : operators)
            if (declaration.name == "counter" && declaration.role == "effect")
                declaration.properties["operation"] = "add_component_field";
        incrementSource.SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
        std::vector<authoring::BoundNativeInteraction> incrementInteractions;
        parser::DiagnosticBag incrementDiagnostics;
        kernel::AlgorithmSemanticContextTransaction incrementTransaction;
        if (!authoring::BindNativeSourceDocument(incrementSource, incrementInteractions, incrementDiagnostics)
            || !authoring::ResolveNativeInteractionTransaction(incrementInteractions.front(), "select",
                session.Catalog(), incrementTransaction, incrementDiagnostics)
            || !setCount(2)) return 25;
        const auto incremented = session.Runtime().ApplySemanticTransaction(
            incrementTransaction, arguments, 0, policy);
        if (!incremented || incremented.effects.commands.size() != 3
            || *readCount() != kernel::MechanismValue(std::int64_t{14})) return 26;
        const auto beforeOverflow = std::numeric_limits<std::int64_t>::max() - 4;
        if (!setCount(beforeOverflow)) return 27;
        const auto overflowRevision = session.World().Revision();
        const auto overflowed = session.Runtime().ApplySemanticTransaction(
            incrementTransaction, arguments, 0, policy);
        if (overflowed.status != runtime::SemanticTransactionStatus::EffectsRejected
            || overflowed.commit || !overflowed.effects.commands.empty()
            || session.World().Revision() != overflowRevision
            || *readCount() != kernel::MechanismValue(beforeOverflow)) return 28;
        for (auto& declaration : operators)
            if (declaration.name == "counter" && declaration.role == "effect")
                declaration.properties["field"] = "settings";
        incrementSource.SetOperators(std::make_shared<const parser::NativeOperatorTable>(operators));
        parser::DiagnosticBag invalidDiagnostics;
        if (!authoring::BindNativeSourceDocument(incrementSource, incrementInteractions, invalidDiagnostics)
            || authoring::ResolveNativeInteractionTransaction(incrementInteractions.front(), "select",
                session.Catalog(), incrementTransaction, invalidDiagnostics)
            || incrementTransaction.resolved) return 29;
        incrementChecked = true;
    }
    if (!incrementChecked) return 30;
    config.nativeStateDate = parser::NativeStateDate{1935, 12, 31};
    if (!session.Start(config, report) || !readCount()
        || *readCount() != kernel::MechanismValue(std::int64_t{9}))
    {
        std::cerr << "Native baseline was not applied: "
                  << report.message << '\n';
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << diagnostic << '\n';
        }
        return 3;
    }
    config.nativeStateDate = parser::NativeStateDate{1936, 1, 1};
    if (!session.Start(config, report) || !readCount()
        || *readCount() != kernel::MechanismValue(std::int64_t{7}))
    {
        std::cerr << "Dated native state did not override baseline: "
                  << report.message << '\n';
        return 4;
    }
    const auto settingsSlot = session.Catalog().ResolveComponentFieldSlot(
        component, 1, "settings"
    );
    const auto entriesSlot = session.Catalog().ResolveComponentFieldSlot(
        component, 1, "entries"
    );
    const auto* record = session.World().Components().Find(
        kernel::StableEntityId(definition), component
    );
    using Value = kernel::MechanismValue;
    if (!record || !settingsSlot || !entriesSlot
        || record->values[settingsSlot->value] != Value(Value::Object{
            {"retained", Value(true)},
            {"nested", Value(Value::Object{
                {"first", Value(std::int64_t{1})},
                {"second", Value(std::int64_t{2})}})}})
        || record->values[entriesSlot->value] != Value(Value::List{
            Value(std::int64_t{0}), Value(std::int64_t{1}),
            Value(std::int64_t{2})}))
    {
        std::cerr << "Structured native state was not merged at startup\n";
        return 6;
    }
    const auto amountsSlot = session.Catalog().ResolveComponentFieldSlot(component, 1, "amounts");
    const auto markersSlot = session.Catalog().ResolveComponentFieldSlot(component, 1, "markers");
    if (!markersSlot || record->values[markersSlot->value] != Value(Value::Object{
            {"retained", Value(true)}, {"second", Value(true)}})) return 44;
    const auto originSlot = session.Catalog().ResolveComponentFieldSlot(component, 1, "origin");
    if (!amountsSlot || !originSlot
        || record->values[amountsSlot->value] != Value(Value::Object{
            {"power", Value(2.5)}, {"capacity", Value(std::int64_t{4})}})) return 39;
    const auto& origin = std::get<Value::Object>(record->values[originSlot->value].data);
    const auto& originFields = std::get<Value::Object>(origin.at("fields").data);
    const auto status = [&](const std::string& key) {
        return std::get<std::string>(std::get<Value::Object>(originFields.at(key).data).at("status").data);
    };
    if (status("credit") != "missing" || status("power") != "applied" || status("pending") != "unbound"
        || origin.at("as_of") != Value(Value::List{Value(std::int64_t{1936}), Value(std::int64_t{1}), Value(std::int64_t{1})})
        || std::get<Value::List>(std::get<Value::Object>(originFields.at("power").data).at("assignments").data).size() != 2) return 40;
    persistence::RuntimePersistenceService persistence;
    std::vector<std::uint8_t> saved, restored;
    if (!persistence.Save(session.Runtime(), saved)) return 41;
    const auto expectedOrigin = record->values[originSlot->value];
    host::StandaloneSession restoredSession;
    auto restoredConfig = config;
    restoredConfig.nativeStateDate = parser::NativeStateDate{1935, 1, 1};
    if (!restoredSession.Start(restoredConfig, report)
        || !persistence.Load(restoredSession.Runtime(), saved)
        || !persistence.Save(restoredSession.Runtime(), restored) || restored != saved) return 42;
    const auto* restoredRecord = restoredSession.World().Components().Find(kernel::StableEntityId(definition), component);
    if (!restoredRecord || restoredRecord->values[originSlot->value] != expectedOrigin
        || restoredRecord->values[markersSlot->value] != record->values[markersSlot->value]
        || restoredRecord->values[amountsSlot->value] != record->values[amountsSlot->value]) return 43;
    config.nativeStateDate = parser::NativeStateDate{1937, 1, 1};
    if (session.Start(config, report) || session.IsReady()
        || report.status != host::StandaloneSessionStatus::NativeStateBindFailed)
    {
        std::cerr << "Cross-document conflict left a partial native state session\n";
        return 7;
    }
    bool conflictReported = false;
    for (const std::string& diagnostic : report.diagnostics)
    {
        if (diagnostic.find("native_state.cross_document_conflict")
                != std::string::npos
            && diagnostic.find("history/actors/") != std::string::npos)
            conflictReported = true;
    }
    if (!conflictReported)
    {
        std::cerr << "Cross-document conflict lost its source location\n";
        return 8;
    }
    config.nativeStateDate = parser::NativeStateDate{1935, 1, 1};
    if (!session.Start(config, report) || !readCount()
        || *readCount() != Value(std::int64_t{9}))
    {
        std::cerr << "Session could not restart cleanly after a state conflict\n";
        return 9;
    }
    config.nativeStateDate = parser::NativeStateDate{1936, 0, 1};
    if (session.Start(config, report) || session.IsReady()
        || report.status != host::StandaloneSessionStatus::InvalidConfiguration)
    {
        std::cerr << "Invalid native state date was accepted\n";
        return 5;
    }
    std::cout << "Native state session probe: passed\n";
    config.nativeStateDate.reset();
    config.requireNativeSemanticBinding = false;
    if (!session.Start(config, report) || session.Catalog().ContextProgramCount() != 1
        || !setCount(2) || !invoke() || *readCount() != kernel::MechanismValue(std::int64_t{5})) return 23;
    host::StandaloneSessionConfig generated;
    generated.contentRoot = "Project-Dillen/tests/fixtures/native_static_definition";
    generated.rulesets.root = {kernel::StableRulesetId("sample.static.root"), "sample.static.root", 1};
    host::StandaloneSession initialized;
    if (initialized.Start(generated, report) || initialized.IsReady()
        || report.status != host::StandaloneSessionStatus::InvalidConfiguration) return 34;
    generated.nativeStateDate = parser::NativeStateDate{1, 1, 1};
    if (!initialized.Start(generated, report) || initialized.World().Entities().Size() != 5)
    {
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return 35;
    }
    const auto readinessType = kernel::StableComponentTypeId("sample.readiness");
    const auto readinessSlot = initialized.Catalog().ResolveComponentFieldSlot(readinessType, 1, "ready");
    if (!readinessSlot) return 36;
    for (const auto& entity : initialized.World().Entities().All())
    {
        if (entity.second.type != kernel::StableEntityTypeId("sample.actor")) continue;
        const auto* record = initialized.World().Components().Find(entity.first, readinessType);
        if (!record || record->values[readinessSlot->value] != Value(true)) return 37;
    }
    if (!initialized.Start(generated, report) || initialized.World().Entities().Size() != 5) return 38;
    const auto generatedIdentityType = kernel::StableComponentTypeId("sample.identity");
    const auto selectedSlot = initialized.Catalog().ResolveComponentFieldSlot(generatedIdentityType, 1, "selected");
    const auto selectedActor = kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("sample.actor"), "sample.actor.a"));
    const auto* selectedRecord = initialized.World().Components().Find(selectedActor, generatedIdentityType);
    const auto staticType = kernel::StableStaticDefinitionTypeId("sample.static.country");
    const auto expectedReference = Value(kernel::MakeStaticDefinitionReference(staticType,
        kernel::StableStaticDefinitionId(staticType, "sample.country.shared")));
    if (!selectedSlot || !selectedRecord || selectedRecord->values[selectedSlot->value] != expectedReference) return 45;
    if (!persistence.Save(initialized.Runtime(), saved) || !persistence.Load(initialized.Runtime(), saved)
        || !persistence.Save(initialized.Runtime(), restored) || restored != saved) return 46;
    const auto personType = kernel::StableEntityTypeId("sample.person");
    const auto personComponent = kernel::StableComponentTypeId("sample.person.state");
    const auto personValues = initialized.Catalog().ResolveComponentFieldSlot(personComponent, 1, "values");
    const auto personOrigin = initialized.Catalog().ResolveComponentFieldSlot(personComponent, 1, "origin");
    if (!personValues || !personOrigin) return 47;
    const auto readPerson = [&](const host::StandaloneSession& current, const std::string& id) {
        return current.World().Components().Find(kernel::StableEntityId(
            kernel::StableEntityDefinitionId(personType, "sample.person." + id)), personComponent);
    };
    const auto* firstPerson = readPerson(initialized, "7");
    const auto* secondPerson = readPerson(initialized, "8");
    if (!firstPerson || !secondPerson || readPerson(initialized, "9") || readPerson(initialized, "10")
        || firstPerson->values[personValues->value] != Value(Value::Object{{"number", Value(2.5)}})
        || secondPerson->values[personValues->value] != Value(Value::Object{})) return 48;
    const auto& personSource = std::get<Value::Object>(firstPerson->values[personOrigin->value].data);
    const auto& personFields = std::get<Value::Object>(personSource.at("fields").data);
    if (personSource.at("path") != Value("people/a.txt")
        || personSource.at("record_identity") != Value("7")
        || personSource.at("record_line") != Value(std::int64_t{7})
        || std::get<Value::Object>(personFields.at("rank").data).at("status") != Value("missing")) return 49;
    for (const auto year : {std::uint32_t{2}, std::uint32_t{3}})
    {
        generated.nativeStateDate = parser::NativeStateDate{year, 1, 1};
        if (!initialized.Start(generated, report)) return 50;
        firstPerson = readPerson(initialized, "7");
        secondPerson = readPerson(initialized, "8");
        if (!firstPerson || !secondPerson || firstPerson->values[personValues->value] != Value(Value::Object{
                {"number", Value(2.5)}, {"rank", Value(std::int64_t{year == 2 ? 4 : 0})}})
            || secondPerson->values[personValues->value] != Value(Value::Object{})) return 51;
    }
    if (!persistence.Save(initialized.Runtime(), saved)) return 52;
    generated.nativeStateDate = parser::NativeStateDate{1, 1, 1};
    if (!initialized.Start(generated, report) || !persistence.Load(initialized.Runtime(), saved)
        || !persistence.Save(initialized.Runtime(), restored) || restored != saved) return 53;
    return 0;
}
