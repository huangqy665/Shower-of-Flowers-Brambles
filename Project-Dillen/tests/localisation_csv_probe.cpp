#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#include "localisation_csv.hpp"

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
        Cleanup(root);
        std::cout << "Localisation CSV: passed (encoding, ordered last-wins, exclusions, CSV fields, byte provenance, strict invalid values)\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        Cleanup(root);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
