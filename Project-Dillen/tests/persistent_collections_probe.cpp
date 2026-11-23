// Structurally shared collections must behave exactly like std::map and
// std::vector -- and a copy must never observe a later change to the original.
//
// Every operation runs on a persistent container and on a std reference model
// side by side. Before each change some versions are kept (plain copies), and
// every kept version is compared against the snapshot of the model taken at the
// same moment for the rest of the run. A change that leaked into a shared node
// or buffer shows up as a kept version that no longer matches its snapshot.
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "mechanism_value.hpp"
#include "persistent_collections.hpp"

namespace {

using dillen::kernel::MechanismValue;
using dillen::kernel::PersistentList;
using dillen::kernel::PersistentMap;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        if (failures < 20) std::cerr << "persistent collections: " << what << '\n';
        ++failures;
    }
}

using Map = PersistentMap<std::string, int>;
using Model = std::map<std::string, int>;

bool Same(const Map& map, const Model& model)
{
    if (map.size() != model.size() || map.empty() != model.empty()) return false;
    auto expected = model.begin();
    for (const auto& entry : map)
    {
        if (expected == model.end() || entry.first != expected->first || entry.second != expected->second)
            return false;
        ++expected;
    }
    if (expected != model.end()) return false;
    // Reverse iteration and lookups agree too.
    auto reverse = model.rbegin();
    for (auto entry = map.rbegin(); entry != map.rend(); ++entry, ++reverse)
        if (reverse == model.rend() || entry->first != reverse->first) return false;
    for (const auto& entry : model)
    {
        const auto found = map.find(entry.first);
        if (found == map.end() || found->second != entry.second || map.count(entry.first) != 1) return false;
    }
    return true;
}

void CheckMapAgainstModel(std::uint32_t seed)
{
    std::mt19937 random(seed);
    Map map;
    Model model;
    std::vector<std::pair<Map, Model>> kept;
    const auto key = [&]() { return "k" + std::to_string(random() % 97); };
    for (int step = 0; step < 4000; ++step)
    {
        if (random() % 7 == 0) kept.emplace_back(map, model);
        if (kept.size() > 40) kept.erase(kept.begin() + static_cast<std::ptrdiff_t>(random() % kept.size()));
        const int operation = static_cast<int>(random() % 11);
        const std::string name = key();
        const int value = static_cast<int>(random() % 1000);
        switch (operation)
        {
        case 0: map.emplace(name, value); model.emplace(name, value); break;
        case 1: map.insert_or_assign(name, value); model.insert_or_assign(name, value); break;
        case 2: map[name] = value; model[name] = value; break;
        case 3: map.erase(name); model.erase(name); break;
        case 4:
            if (auto* member = map.Mutable(name)) *member += 1;
            if (auto found = model.find(name); found != model.end()) found->second += 1;
            break;
        case 5:
            if (map.count(name)) { map.at(name) = value; model.at(name) = value; }
            break;
        case 6:
        {
            // erase through an iterator returns the following entry
            auto found = map.find(name);
            auto modelFound = model.find(name);
            if (found != map.end())
            {
                const auto next = map.erase(found);
                const auto modelNext = model.erase(modelFound);
                Check((next == map.end()) == (modelNext == model.end())
                    && (next == map.end() || next->first == modelNext->first), "erase(iterator) result");
            }
            break;
        }
        case 7: map.try_emplace(name, value); model.try_emplace(name, value); break;
        case 8:
        {
            // copy, change the copy, keep the original
            Map copy = map;
            Model copyModel = model;
            copy[name] = value;
            copyModel[name] = value;
            Check(Same(copy, copyModel), "changed copy differs from its model");
            break;
        }
        case 9:
        {
            const auto lower = map.lower_bound(name);
            const auto modelLower = model.lower_bound(name);
            const auto upper = map.upper_bound(name);
            const auto modelUpper = model.upper_bound(name);
            Check((lower == map.end()) == (modelLower == model.end())
                && (lower == map.end() || lower->first == modelLower->first), "lower_bound");
            Check((upper == map.end()) == (modelUpper == model.end())
                && (upper == map.end() || upper->first == modelUpper->first), "upper_bound");
            break;
        }
        default:
            if (random() % 50 == 0) { map.clear(); model.clear(); }
            break;
        }
        Check(Same(map, model), "current version differs from the model at step " + std::to_string(step));
        if (step % 97 == 0)
            for (const auto& [version, snapshot] : kept)
                Check(Same(version, snapshot), "a kept version observed a later change");
    }
    for (const auto& [version, snapshot] : kept)
        Check(Same(version, snapshot), "a kept version observed a later change at the end");
    // Decrementing end() reaches the last entry.
    if (!map.empty()) Check(std::prev(map.end())->first == model.rbegin()->first, "--end()");
}

using List = PersistentList<int>;
using ListModel = std::vector<int>;

bool Same(const List& list, const ListModel& model)
{
    return list.size() == model.size() && std::equal(list.begin(), list.end(), model.begin(), model.end());
}

void CheckListAgainstModel(std::uint32_t seed)
{
    std::mt19937 random(seed);
    List list;
    ListModel model;
    std::vector<std::pair<List, ListModel>> kept;
    for (int step = 0; step < 4000; ++step)
    {
        if (random() % 5 == 0) kept.emplace_back(list, model);
        if (kept.size() > 40) kept.erase(kept.begin() + static_cast<std::ptrdiff_t>(random() % kept.size()));
        // Branch from an older version: both extend the same buffer.
        if (!kept.empty() && random() % 23 == 0)
        {
            const auto& origin = kept[random() % kept.size()];
            list = origin.first;
            model = origin.second;
        }
        const int value = static_cast<int>(random() % 1000);
        switch (random() % 10)
        {
        case 0: case 1: case 2: list.push_back(value); model.push_back(value); break;
        case 3: if (!model.empty()) { list.pop_back(); model.pop_back(); } break;
        case 4: if (!model.empty()) { const auto at = random() % model.size(); list[at] = value; model[at] = value; } break;
        case 5:
        {
            const auto at = model.empty() ? 0 : random() % (model.size() + 1);
            list.insert(list.begin() + at, value);
            model.insert(model.begin() + static_cast<std::ptrdiff_t>(at), value);
            break;
        }
        case 6:
            if (!model.empty())
            {
                const auto at = random() % model.size();
                list.erase(list.begin() + at);
                model.erase(model.begin() + static_cast<std::ptrdiff_t>(at));
            }
            break;
        case 7:
        {
            const auto size = random() % 40;
            list.resize(size, value);
            model.resize(size, value);
            break;
        }
        case 8: list.reserve(random() % 64); break;
        default:
        {
            List copy = list;
            ListModel copyModel = model;
            copy.push_back(value);
            copyModel.push_back(value);
            if (!copyModel.empty()) { copy[0] = value + 1; copyModel[0] = value + 1; }
            Check(Same(copy, copyModel), "changed list copy differs from its model");
            break;
        }
        }
        Check(Same(list, model), "current list differs from the model at step " + std::to_string(step));
        if (step % 89 == 0)
            for (const auto& [version, snapshot] : kept)
                Check(Same(version, snapshot), "a kept list version observed a later change");
    }
    for (const auto& [version, snapshot] : kept)
        Check(Same(version, snapshot), "a kept list version observed a later change at the end");
}

// Appending to the newest version of a shared buffer must not copy, and N
// kept versions of a growing list must cost O(N) elements, not O(N^2).
void CheckSharingCost()
{
    List list;
    std::vector<List> versions;
    for (int index = 0; index < 1024; ++index)
    {
        versions.push_back(list);
        list.push_back(index);
    }
    std::vector<const void*> buffers;
    for (const auto& version : versions)
        if (version.StorageIdentity()) buffers.push_back(version.StorageIdentity());
    std::sort(buffers.begin(), buffers.end());
    buffers.erase(std::unique(buffers.begin(), buffers.end()), buffers.end());
    // Geometric growth: one buffer per reallocation.
    Check(buffers.size() < 24, "appending to kept versions copied the buffer " + std::to_string(buffers.size()) + " times");
    for (int index = 0; index < 1024; ++index)
        Check(versions[static_cast<std::size_t>(index)].size() == static_cast<std::size_t>(index),
            "a kept list version changed length");

    Map map;
    std::vector<Map> mapVersions;
    for (int index = 0; index < 1024; ++index)
    {
        mapVersions.push_back(map);
        map.emplace("member_" + std::to_string(index), index);
    }
    std::vector<const void*> nodes;
    for (const auto& version : mapVersions)
        version.InspectStorage([&](const auto&, const dillen::kernel::PersistentStorageVisit& visit) {
            nodes.push_back(visit.identity);
        });
    std::sort(nodes.begin(), nodes.end());
    nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
    // Path copying: about log2(n) new nodes per version, far below n^2 / 2.
    Check(nodes.size() < 1024 * 24, "1024 map versions use " + std::to_string(nodes.size()) + " distinct nodes");
    for (int index = 0; index < 1024; ++index)
        Check(mapVersions[static_cast<std::size_t>(index)].size() == static_cast<std::size_t>(index),
            "a kept map version changed size");
}

// Nested MechanismValues: a copy of the outer value shares everything, a
// change through the outer copy reaches only that copy.
void CheckNestedValues()
{
    MechanismValue::Object inner;
    inner.emplace("count", MechanismValue(std::int64_t{1}));
    MechanismValue::Object outer;
    outer.emplace("inner", MechanismValue(inner));
    outer.emplace("list", MechanismValue(MechanismValue::List{MechanismValue(std::int64_t{7})}));
    const MechanismValue original(outer);
    MechanismValue changed = original;
    auto& changedOuter = std::get<MechanismValue::Object>(changed.data);
    std::get<MechanismValue::Object>(changedOuter.at("inner").data).insert_or_assign("count", MechanismValue(std::int64_t{2}));
    std::get<MechanismValue::List>(changedOuter.at("list").data).push_back(MechanismValue(std::int64_t{8}));
    const auto& originalOuter = std::get<MechanismValue::Object>(original.data);
    Check(std::get<MechanismValue::Object>(originalOuter.at("inner").data).at("count") == MechanismValue(std::int64_t{1}),
        "nested Object change leaked into the original");
    Check(std::get<MechanismValue::List>(originalOuter.at("list").data).size() == 1,
        "nested List change leaked into the original");
    Check(changed != original, "changed copy compares equal to the original");
    MechanismValue rebuilt(MechanismValue::Object{
        {"inner", MechanismValue(MechanismValue::Object{{"count", MechanismValue(std::int64_t{1})}})},
        {"list", MechanismValue(MechanismValue::List{MechanismValue(std::int64_t{7})})}});
    Check(rebuilt == original, "independently built equal value compares unequal");

    // Appending a value that holds this very buffer must not write it in
    // place: the buffer would own itself and never be released.
    MechanismValue::List self{MechanismValue(std::int64_t{1})};
    self.reserve(8);
    const MechanismValue::List earlier = self;
    self.push_back(MechanismValue(earlier));
    Check(self.StorageIdentity() != earlier.StorageIdentity(),
        "a list appended a value holding its own buffer in place");
    MechanismValue::List nested{MechanismValue(std::int64_t{1})};
    nested.reserve(8);
    const MechanismValue::List older = nested;
    nested.push_back(MechanismValue(MechanismValue::Object{{"inner", MechanismValue(older)}}));
    Check(nested.StorageIdentity() != older.StorageIdentity(),
        "a list appended an Object holding its own buffer in place");
    MechanismValue::List plain{MechanismValue(std::int64_t{1})};
    plain.reserve(8);
    const MechanismValue::List before = plain;
    plain.push_back(MechanismValue(MechanismValue::Object{{"inner", MechanismValue(std::int64_t{2})}}));
    Check(plain.StorageIdentity() == before.StorageIdentity(),
        "an unrelated append to the newest version stopped sharing the buffer");

    // NaN inside a collection keeps a value unequal to itself, shared or not.
    const MechanismValue withNan(MechanismValue::List{MechanismValue(std::numeric_limits<double>::quiet_NaN())});
    const MechanismValue sharedNan = withNan;
    Check(!(withNan == sharedNan) && !(withNan == withNan), "a collection holding NaN compared equal to itself");
}

// Versions read on other threads while the newest version keeps changing.
void CheckConcurrentReaders()
{
    Map map;
    for (int index = 0; index < 512; ++index) map.emplace("k" + std::to_string(index), index);
    List list;
    for (int index = 0; index < 512; ++index) list.push_back(index);
    const Map frozenMap = map;
    const List frozenList = list;
    bool readersAgree = true;
    std::thread reader([&]() {
        for (int round = 0; round < 200 && readersAgree; ++round)
        {
            long long sum = 0;
            for (const auto& entry : frozenMap) sum += entry.second;
            for (const int value : frozenList) sum += value;
            if (sum != 2LL * (511LL * 512LL / 2LL)) readersAgree = false;
        }
    });
    for (int round = 0; round < 2000; ++round)
    {
        map.insert_or_assign("k" + std::to_string(round % 512), -round);
        map.erase("k" + std::to_string((round * 7) % 512));
        list.push_back(round);
        if (round % 3 == 0) list[static_cast<std::size_t>(round % 512)] = -round;
    }
    reader.join();
    Check(readersAgree, "a frozen version changed while another thread read it");
}

}

int main()
{
    for (std::uint32_t seed = 1; seed <= 12; ++seed)
    {
        CheckMapAgainstModel(seed);
        CheckListAgainstModel(seed * 7919u);
    }
    CheckSharingCost();
    CheckNestedValues();
    CheckConcurrentReaders();
    if (failures != 0)
    {
        std::cerr << "persistent collections: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "persistent collections: passed (map and list match std models; kept versions never change)\n";
    return 0;
}
