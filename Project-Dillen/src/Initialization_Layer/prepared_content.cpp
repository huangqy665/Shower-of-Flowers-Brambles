#include "prepared_content.hpp"

#include "catalog_archive.hpp"
#include "native_archive.hpp"

namespace dillen::host {

namespace {

void Content(initialization::Archive& archive, StandaloneSessionContent& content, std::vector<std::string>& diagnostics)
{
    archive(content.data, content.sourceMap, content.nativeSources, content.initialWorldPrograms, diagnostics);
    archive.Finish();
    if (!content.data || !content.data->catalog.IsFrozen())
        throw std::runtime_error("Missing initialization catalog");
}

void History(initialization::Archive& archive, PreparedHistory& history)
{
    archive(history.stateSources, history.assemblies, history.replaySources);
    archive.Finish();
}

}

void StandaloneSession::ReleaseStaging(const Prepared& prepared)
{
    if (!prepared || !prepared->products.Enabled()) return;
    std::shared_ptr<const PreparedHistory> retired;
    {
        std::lock_guard lock(prepared->historyMutex);
        retired.swap(prepared->history);
    }
}

bool RestoreContent(StandaloneSessionPreparation& prepared, std::size_t workers)
{
    std::string bytes;
    if (!prepared.products.Read("content.pack", bytes)) return false;
    auto content = std::make_shared<StandaloneSessionContent>();
    initialization::Archive reader{std::string_view(bytes)};
    reader.References<initialization::ScriptPreparation>().workers = workers;
    Content(reader, *content, prepared.diagnostics);
    prepared.content = std::move(content);
    return true;
}

void StoreContent(const StandaloneSessionPreparation& prepared, const PreparedHistory& history)
{
    if (!prepared.products.Enabled()) return;
    std::string bytes;
    {
        initialization::Archive writer(bytes);
        History(writer, const_cast<PreparedHistory&>(history));
    }
    prepared.products.Write("history.pack", bytes);
    bytes.clear();
    {
        initialization::Archive writer(bytes);
        Content(writer, const_cast<StandaloneSessionContent&>(*prepared.content),
            const_cast<std::vector<std::string>&>(prepared.diagnostics));
    }
    prepared.products.Write("content.pack", bytes);
}

void RestoreHistory(const StandaloneSessionPreparation& prepared, PreparedHistory& history)
{
    std::string bytes;
    if (!prepared.products.Read("history.pack", bytes)) throw std::runtime_error("Missing initialization history");
    initialization::Archive reader{std::string_view(bytes)};
    History(reader, history);
}

}
