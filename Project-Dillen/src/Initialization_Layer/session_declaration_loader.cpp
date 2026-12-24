#include "session_declaration_loader.hpp"

#include <fstream>

#include "product_store.hpp"

namespace dillen::host {

bool LoadSessionDeclaration(const std::filesystem::path& path,
    authoring::SessionDeclaration& declaration, StandaloneSessionConfig& config,
    StandaloneSessionReport& report)
{
    report = {};
    const auto fail = [&](const std::string& message) {
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message = message;
        return false;
    };
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > 1024 * 1024) return fail("Session declaration is missing or exceeds 1 MiB");
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return fail("Cannot open session declaration");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!stream || stream.peek() != std::char_traits<char>::eof()) return fail("Session declaration changed during reading");
    auto source = std::make_shared<parser::SourceBuffer>(1, path.generic_string(), path.generic_string(), std::move(bytes));
    parser::DiagnosticBag diagnostics;
    parser::ParseArtifact parsed;
    authoring::SessionDeclaration candidate;
    bool valid = frontend::ParseLanguageDocument(source, 0, 0, diagnostics, parsed);
    const auto* document = parsed.As<frontend::LanguageDocumentPtr>();
    valid = valid && document && *document
        && authoring::BindSessionDeclaration(*document, candidate, diagnostics);
    for (const auto& diagnostic : diagnostics.All()) report.diagnostics.push_back(parser::FormatDiagnostic(diagnostic, path.generic_string()));
    if (!valid) return fail("Invalid session declaration");
    StandaloneSessionConfig selected;
    selected.rulesets.root = {kernel::StableRulesetId(candidate.root.name), candidate.root.name, candidate.root.version};
    for (const auto& extension : candidate.extensions)
        selected.rulesets.extensions.push_back({kernel::StableRulesetId(extension.name), extension.name, extension.version});
    for (const auto& layer : candidate.sources)
    {
        StandaloneSourceLayerConfig configLayer;
        configLayer.name = layer.name;
        configLayer.root = (path.parent_path() / std::filesystem::u8path(layer.path)).lexically_normal();
        configLayer.priority = layer.priority;
        configLayer.virtualPrefix = layer.virtualPrefix;
        configLayer.includePatterns = layer.includes;
        configLayer.replacePaths = layer.replaces;
        selected.sources.push_back(std::move(configLayer));
    }
    selected.requireNativeSemanticBinding = candidate.requireNativeBinding;
    selected.prepareProducts = candidate.previewUntil.empty() && !candidate.requireNativeBinding
        && !candidate.retainAllSources && !candidate.retainEvents;
    selected.progress = initialization::InitializationTrace();
    selected.nativeSourceRetention = candidate.retainAllSources ? NativeSourceRetention::All : NativeSourceRetention::Interactions;
    selected.eventRetention = candidate.retainEvents ? runtime::WorldEventRetention::Retained : runtime::WorldEventRetention::DispatchOnly;
    if (candidate.clock)
    {
        const auto& clock = *candidate.clock;
        selected.worldClock.emplace();
        selected.worldClock->binding = {
            kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId(clock.entityType), clock.entityDefinition)),
            kernel::StableComponentTypeId(clock.component), clock.version,
            clock.calendar, clock.originUnits, clock.originTick, clock.initialized,
            clock.unitsPerDay, clock.unitsPerTick, clock.monthLengths};
    }
    config = std::move(selected);
    declaration = std::move(candidate);
    return true;
}

}
