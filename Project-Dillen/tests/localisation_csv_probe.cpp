#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#include "localisation_csv.hpp"
#include "presentation_asset.hpp"

namespace {

void Require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void Write(const std::filesystem::path& path, const std::string& bytes)
{
    std::ofstream stream(path, std::ios::binary);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    Require(static_cast<bool>(stream), "cannot write localisation fixture");
}

void Cleanup(const std::filesystem::path& root)
{
    Require(std::filesystem::weakly_canonical(root).parent_path() == std::filesystem::weakly_canonical(std::filesystem::temp_directory_path()), "refusing cleanup outside the fixture directory");
    std::filesystem::remove_all(root);
}

void CheckDeclared(const std::filesystem::path& root)
{
    namespace fs = std::filesystem;
    using Asset = dillen::presentation_contract::PresentationAsset;
    const auto base = root / "content", outside = root / "content-other";
    const auto strings = base / "strings", tables = base / "tables";
    fs::create_directories(strings);
    fs::create_directories(tables);
    fs::create_directories(outside);
#ifdef _WIN32
    const std::string earlyText = "\xc4\xe3\xba\xc3", encoding = "GBK";
#else
    const std::string earlyText = "你好", encoding = "UTF-8";
#endif
    const std::string order = "File\tEncoding\nz.csv\t" + encoding + "\na.csv\tUTF-8\n";
    const std::string exclusions = "File\tKey\na.csv\tdecision.title\n";
    Write(strings / "z.csv", "event.title;early;early third\ndecision.title;" + earlyText + ";decision third\n");
    Write(strings / "a.csv", "\xef\xbb\xbf" "event.title;\"事件;标题\\n$COUNTRY$\";event third\ndecision.title;excluded;excluded third\n");
    Write(strings / "unlisted.csv", "unlisted;not in manifest\n");
    Write(tables / "files.tsv", order);
    Write(tables / "skip.tsv", exclusions);

    Asset declared, unrelated;
    declared.kind = "localisation_csv";
    declared.canonicalName = "probe.translations";
    declared.source.physicalDirectory = outside.string();
    declared.properties = {{"directory", "strings"}, {"load_order", "tables/files.tsv"},
        {"exclusions", "tables/skip.tsv"}, {"text_column_one_based", "2"}};
    unrelated.kind = "unrelated";
    const auto changed = [&](const char* key, const std::string& value) {
        Asset copy = declared;
        copy.properties[key] = value;
        return copy;
    };
    dillen::presentation::LocalisationCsvCatalog catalog;
    std::string message;
    if (!catalog.LoadDeclared({unrelated, declared}, base, message)) throw std::runtime_error(message);
    const auto* event = catalog.Find("event.title");
    const auto* decision = catalog.Find("decision.title");
    Require(event && event->valid && dillen::presentation::ExpandLocalisationNewlines(event->text) == "事件;标题\n$COUNTRY$",
        "declared event text did not use the ordered second column");
    Require(decision && decision->valid && decision->text == "你好", "declared decision exclusion or decoding failed");
    Require(catalog.FileCount() == 2 && !catalog.Find("unlisted"), "loaded undeclared localisation files");
    if (!catalog.LoadDeclared({changed("text_column_one_based", "3")}, base, message)) throw std::runtime_error(message);
    Require(catalog.Find("event.title") && catalog.Find("event.title")->text == "event third", "declared text column was ignored");

    const auto reject = [&](const std::vector<Asset>& assets, const fs::path& hostBase, const char* label) {
        message.clear();
        if (catalog.LoadDeclared(assets, hostBase, message) || message.empty())
            throw std::runtime_error(std::string("expected declared localisation error: ") + label);
        const auto* retained = catalog.Find("event.title");
        Require(retained && retained->valid && retained->text == "event third" && catalog.FileCount() == 2,
            "rejected declaration partially replaced the active catalogue");
    };
    Asset second = declared, incomplete = declared;
    second.canonicalName = "probe.other_translations";
    incomplete.properties.erase("exclusions");
    reject({unrelated}, base, "missing declaration");
    reject({declared, second}, base, "ambiguous declaration");
    reject({incomplete}, base, "missing exclusions property");
    reject({changed("extra", "ignored")}, base, "unknown property");
    reject({declared}, {}, "empty host base");
    for (const char* invalid : {"", "0", "-1", "2x", "184467440737095516160"})
        reject({changed("text_column_one_based", invalid)}, base, "invalid one-based column");

    Write(outside / "files.tsv", order);
    Write(outside / "skip.tsv", exclusions);
    fs::copy_file(strings / "z.csv", outside / "z.csv");
    fs::copy_file(strings / "a.csv", outside / "a.csv");
    reject({changed("directory", "../content-other")}, base, "escaping directory");
    reject({changed("load_order", "../content-other/files.tsv")}, base, "escaping order");
    reject({changed("exclusions", "..\\content-other\\skip.tsv")}, base, "escaping exclusions");
    reject({changed("load_order", (tables / "files.tsv").string())}, base, "absolute declaration");
    Write(tables / "traversal.tsv", order + "../../content-other/z.csv\tUTF-8\n");
    reject({changed("load_order", "tables/traversal.tsv")}, base, "escaping CSV in order");
    std::error_code linkError;
    fs::create_symlink(outside / "files.tsv", tables / "linked.tsv", linkError);
    if (!linkError)
    {
        reject({changed("load_order", "tables/linked.tsv")}, base, "order symlink escapes base");
        fs::create_symlink(outside / "a.csv", strings / "linked.csv");
        Write(tables / "linked_sources.tsv", order + "linked.csv\tUTF-8\n");
        reject({changed("load_order", "tables/linked_sources.tsv")}, base, "CSV symlink escapes base");
    }
    else std::cerr << "Localisation symlink cases skipped: " << linkError.message() << '\n';
}

}

int main()
{
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("dillen_localisation_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    try
    {
        const std::string source = "CODE;ENGLISH\r\ndup;first\r\ndup;second\r\nquoted;\"one;two \"\"quoted\"\"\"\r\n"
            "multi;\"first\r\nsecond\"\r\nempty;old\r\nempty;\r\nCase;upper\r\ncase;lower\r\nmask;disabled\r\n"
            "broken;old\r\nbroken;\xff\r\n";
        Write(root / "first.csv", source);
        Write(root / "last.csv", "dup;last file\nmask;active elsewhere\n");
        Write(root / "order.tsv", "File\tEncoding\nfirst.csv\tUTF-8\nlast.csv\tUTF-8\n");
        Write(root / "exclude.tsv", "File\tKey\nfirst.csv\tmask\n");
        dillen::presentation::LocalisationCsvCatalog catalog;
        std::string message;
        Require(catalog.Load(root, root / "order.tsv", root / "exclude.tsv", message), message.c_str());
        Require(catalog.FileCount() == 2 && catalog.Find("dup")->text == "last file", "last declared file did not win");
        Require(catalog.Find("quoted")->text == "one;two \"quoted\"", "CSV quotation/embedded delimiter failed");
        Require(catalog.Find("quoted")->line == 4 && catalog.Find("quoted")->byteOffset == source.find("quoted;"), "source byte/line tracking failed");
        Require(catalog.Find("multi")->text == "first\r\nsecond", "quoted multiline value failed");
        Require(catalog.Find("empty")->valid && catalog.Find("empty")->text.empty(), "empty final row fell back to an earlier value");
        Require(catalog.Find("Case")->text == "upper" && catalog.Find("case")->text == "lower", "case-sensitive keys were merged");
        Require(catalog.Find("mask")->text == "active elsewhere", "file-local exclusion became global");
        Require(!catalog.Find("broken")->valid && catalog.Diagnostics().size() == 1, "invalid final value silently fell back or decoded with replacement characters");
        Write(root / "order.tsv", "File\tEncoding\nlast.csv\tUTF-8\nfirst.csv\tUTF-8\n");
        Require(catalog.Load(root, root / "order.tsv", root / "exclude.tsv", message), message.c_str());
        Require(catalog.Find("dup")->text == "second", "same-file final row did not win after file-order reversal");
        Write(root / "order.tsv", "File\tEncoding\nfirst.csv\tunknown\n");
        Require(!catalog.Load(root, root / "order.tsv", root / "exclude.tsv", message) && catalog.Find("dup")->text == "second", "bad manifest partially replaced a working catalogue");
        Require(dillen::presentation::ExpandLocalisationNewlines("first\\nsecond $VALUE$") == "first\nsecond $VALUE$", "newline expansion invented token values");
        std::string text;
        Require(!dillen::presentation::DecodeEncodedText("\xff", "UTF-8", text), "invalid UTF-8 was accepted");
#ifdef _WIN32
        Require(dillen::presentation::DecodeEncodedText("\xc4\xe3\xba\xc3", "GBK", text) && text == "你好", "declared GBK did not convert to UTF-8");
        Write(root / "markup.csv", "offer;\xa7Y$ACTOR$\xa7! \xd1\xa7Y\ninvalid;\xa7 \n");
        Write(root / "order.tsv", "File\tEncoding\nmarkup.csv\tGBK\n");
        Write(root / "exclude.tsv", "File\tKey\n");
        Require(catalog.Load(root, root / "order.tsv", root / "exclude.tsv", message)
            && catalog.Find("offer") && catalog.Find("offer")->valid && catalog.Find("offer")->text == "§Y$ACTOR$§! 学Y"
            && catalog.Find("invalid") && !catalog.Find("invalid")->valid, "GBK formatting controls must not consume character trail bytes or mask invalid input");
#endif
        CheckDeclared(root);
        Cleanup(root);
        std::cout << "Localisation CSV: passed (declaration, path confinement, encoding, ordered last-wins, exclusions, CSV fields, byte provenance, strict invalid values)\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        Cleanup(root);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
