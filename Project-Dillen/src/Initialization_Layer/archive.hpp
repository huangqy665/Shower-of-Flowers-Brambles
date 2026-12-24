#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <typeindex>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace dillen::initialization {

namespace detail {

struct FieldProbe
{
    template<class Type> operator Type() const noexcept;
};

template<class Type, std::size_t... Indices>
constexpr bool Accepts(std::index_sequence<Indices...>)
{
    return requires { Type{(static_cast<void>(Indices), FieldProbe{})...}; };
}

template<class Type, std::size_t Lower = 0, std::size_t Upper = 65>
constexpr std::size_t FieldCount()
{
    if constexpr (Lower == Upper) return Lower;
    else
    {
        constexpr std::size_t middle = (Lower + Upper + 1) / 2;
        if constexpr (Accepts<Type>(std::make_index_sequence<middle>{}))
            return FieldCount<Type, middle, Upper>();
        else return FieldCount<Type, Lower, middle - 1>();
    }
}

template<class Type, class Visitor>
void Visit(Type& object, Visitor& visitor)
{
    static_assert(std::is_aggregate_v<Type>, "Add an explicit initialization archive transfer");
    constexpr auto count = FieldCount<Type>();
    static_assert(count <= 64 && (count || std::is_empty_v<Type>), "Unsupported initialization record layout");
#define DILLEN_RECORD_FIELDS(number, ...) \
    if constexpr (count == number) { auto& [__VA_ARGS__] = object; visitor(__VA_ARGS__); }
#define DILLEN_MEMBERS_1 member1
#define DILLEN_MEMBERS_2 DILLEN_MEMBERS_1, member2
#define DILLEN_MEMBERS_3 DILLEN_MEMBERS_2, member3
#define DILLEN_MEMBERS_4 DILLEN_MEMBERS_3, member4
#define DILLEN_MEMBERS_5 DILLEN_MEMBERS_4, member5
#define DILLEN_MEMBERS_6 DILLEN_MEMBERS_5, member6
#define DILLEN_MEMBERS_7 DILLEN_MEMBERS_6, member7
#define DILLEN_MEMBERS_8 DILLEN_MEMBERS_7, member8
#define DILLEN_MEMBERS_9 DILLEN_MEMBERS_8, member9
#define DILLEN_MEMBERS_10 DILLEN_MEMBERS_9, member10
#define DILLEN_MEMBERS_11 DILLEN_MEMBERS_10, member11
#define DILLEN_MEMBERS_12 DILLEN_MEMBERS_11, member12
#define DILLEN_MEMBERS_13 DILLEN_MEMBERS_12, member13
#define DILLEN_MEMBERS_14 DILLEN_MEMBERS_13, member14
#define DILLEN_MEMBERS_15 DILLEN_MEMBERS_14, member15
#define DILLEN_MEMBERS_16 DILLEN_MEMBERS_15, member16
#define DILLEN_MEMBERS_17 DILLEN_MEMBERS_16, member17
#define DILLEN_MEMBERS_18 DILLEN_MEMBERS_17, member18
#define DILLEN_MEMBERS_19 DILLEN_MEMBERS_18, member19
#define DILLEN_MEMBERS_20 DILLEN_MEMBERS_19, member20
#define DILLEN_MEMBERS_21 DILLEN_MEMBERS_20, member21
#define DILLEN_MEMBERS_22 DILLEN_MEMBERS_21, member22
#define DILLEN_MEMBERS_23 DILLEN_MEMBERS_22, member23
#define DILLEN_MEMBERS_24 DILLEN_MEMBERS_23, member24
#define DILLEN_MEMBERS_25 DILLEN_MEMBERS_24, member25
#define DILLEN_MEMBERS_26 DILLEN_MEMBERS_25, member26
#define DILLEN_MEMBERS_27 DILLEN_MEMBERS_26, member27
#define DILLEN_MEMBERS_28 DILLEN_MEMBERS_27, member28
#define DILLEN_MEMBERS_29 DILLEN_MEMBERS_28, member29
#define DILLEN_MEMBERS_30 DILLEN_MEMBERS_29, member30
#define DILLEN_MEMBERS_31 DILLEN_MEMBERS_30, member31
#define DILLEN_MEMBERS_32 DILLEN_MEMBERS_31, member32
#define DILLEN_MEMBERS_33 DILLEN_MEMBERS_32, member33
#define DILLEN_MEMBERS_34 DILLEN_MEMBERS_33, member34
#define DILLEN_MEMBERS_35 DILLEN_MEMBERS_34, member35
#define DILLEN_MEMBERS_36 DILLEN_MEMBERS_35, member36
#define DILLEN_MEMBERS_37 DILLEN_MEMBERS_36, member37
#define DILLEN_MEMBERS_38 DILLEN_MEMBERS_37, member38
#define DILLEN_MEMBERS_39 DILLEN_MEMBERS_38, member39
#define DILLEN_MEMBERS_40 DILLEN_MEMBERS_39, member40
#define DILLEN_MEMBERS_41 DILLEN_MEMBERS_40, member41
#define DILLEN_MEMBERS_42 DILLEN_MEMBERS_41, member42
#define DILLEN_MEMBERS_43 DILLEN_MEMBERS_42, member43
#define DILLEN_MEMBERS_44 DILLEN_MEMBERS_43, member44
#define DILLEN_MEMBERS_45 DILLEN_MEMBERS_44, member45
#define DILLEN_MEMBERS_46 DILLEN_MEMBERS_45, member46
#define DILLEN_MEMBERS_47 DILLEN_MEMBERS_46, member47
#define DILLEN_MEMBERS_48 DILLEN_MEMBERS_47, member48
#define DILLEN_MEMBERS_49 DILLEN_MEMBERS_48, member49
#define DILLEN_MEMBERS_50 DILLEN_MEMBERS_49, member50
#define DILLEN_MEMBERS_51 DILLEN_MEMBERS_50, member51
#define DILLEN_MEMBERS_52 DILLEN_MEMBERS_51, member52
#define DILLEN_MEMBERS_53 DILLEN_MEMBERS_52, member53
#define DILLEN_MEMBERS_54 DILLEN_MEMBERS_53, member54
#define DILLEN_MEMBERS_55 DILLEN_MEMBERS_54, member55
#define DILLEN_MEMBERS_56 DILLEN_MEMBERS_55, member56
#define DILLEN_MEMBERS_57 DILLEN_MEMBERS_56, member57
#define DILLEN_MEMBERS_58 DILLEN_MEMBERS_57, member58
#define DILLEN_MEMBERS_59 DILLEN_MEMBERS_58, member59
#define DILLEN_MEMBERS_60 DILLEN_MEMBERS_59, member60
#define DILLEN_MEMBERS_61 DILLEN_MEMBERS_60, member61
#define DILLEN_MEMBERS_62 DILLEN_MEMBERS_61, member62
#define DILLEN_MEMBERS_63 DILLEN_MEMBERS_62, member63
#define DILLEN_MEMBERS_64 DILLEN_MEMBERS_63, member64
    DILLEN_RECORD_FIELDS(1, DILLEN_MEMBERS_1)
    DILLEN_RECORD_FIELDS(2, DILLEN_MEMBERS_2)
    DILLEN_RECORD_FIELDS(3, DILLEN_MEMBERS_3)
    DILLEN_RECORD_FIELDS(4, DILLEN_MEMBERS_4)
    DILLEN_RECORD_FIELDS(5, DILLEN_MEMBERS_5)
    DILLEN_RECORD_FIELDS(6, DILLEN_MEMBERS_6)
    DILLEN_RECORD_FIELDS(7, DILLEN_MEMBERS_7)
    DILLEN_RECORD_FIELDS(8, DILLEN_MEMBERS_8)
    DILLEN_RECORD_FIELDS(9, DILLEN_MEMBERS_9)
    DILLEN_RECORD_FIELDS(10, DILLEN_MEMBERS_10)
    DILLEN_RECORD_FIELDS(11, DILLEN_MEMBERS_11)
    DILLEN_RECORD_FIELDS(12, DILLEN_MEMBERS_12)
    DILLEN_RECORD_FIELDS(13, DILLEN_MEMBERS_13)
    DILLEN_RECORD_FIELDS(14, DILLEN_MEMBERS_14)
    DILLEN_RECORD_FIELDS(15, DILLEN_MEMBERS_15)
    DILLEN_RECORD_FIELDS(16, DILLEN_MEMBERS_16)
    DILLEN_RECORD_FIELDS(17, DILLEN_MEMBERS_17)
    DILLEN_RECORD_FIELDS(18, DILLEN_MEMBERS_18)
    DILLEN_RECORD_FIELDS(19, DILLEN_MEMBERS_19)
    DILLEN_RECORD_FIELDS(20, DILLEN_MEMBERS_20)
    DILLEN_RECORD_FIELDS(21, DILLEN_MEMBERS_21)
    DILLEN_RECORD_FIELDS(22, DILLEN_MEMBERS_22)
    DILLEN_RECORD_FIELDS(23, DILLEN_MEMBERS_23)
    DILLEN_RECORD_FIELDS(24, DILLEN_MEMBERS_24)
    DILLEN_RECORD_FIELDS(25, DILLEN_MEMBERS_25)
    DILLEN_RECORD_FIELDS(26, DILLEN_MEMBERS_26)
    DILLEN_RECORD_FIELDS(27, DILLEN_MEMBERS_27)
    DILLEN_RECORD_FIELDS(28, DILLEN_MEMBERS_28)
    DILLEN_RECORD_FIELDS(29, DILLEN_MEMBERS_29)
    DILLEN_RECORD_FIELDS(30, DILLEN_MEMBERS_30)
    DILLEN_RECORD_FIELDS(31, DILLEN_MEMBERS_31)
    DILLEN_RECORD_FIELDS(32, DILLEN_MEMBERS_32)
    DILLEN_RECORD_FIELDS(33, DILLEN_MEMBERS_33)
    DILLEN_RECORD_FIELDS(34, DILLEN_MEMBERS_34)
    DILLEN_RECORD_FIELDS(35, DILLEN_MEMBERS_35)
    DILLEN_RECORD_FIELDS(36, DILLEN_MEMBERS_36)
    DILLEN_RECORD_FIELDS(37, DILLEN_MEMBERS_37)
    DILLEN_RECORD_FIELDS(38, DILLEN_MEMBERS_38)
    DILLEN_RECORD_FIELDS(39, DILLEN_MEMBERS_39)
    DILLEN_RECORD_FIELDS(40, DILLEN_MEMBERS_40)
    DILLEN_RECORD_FIELDS(41, DILLEN_MEMBERS_41)
    DILLEN_RECORD_FIELDS(42, DILLEN_MEMBERS_42)
    DILLEN_RECORD_FIELDS(43, DILLEN_MEMBERS_43)
    DILLEN_RECORD_FIELDS(44, DILLEN_MEMBERS_44)
    DILLEN_RECORD_FIELDS(45, DILLEN_MEMBERS_45)
    DILLEN_RECORD_FIELDS(46, DILLEN_MEMBERS_46)
    DILLEN_RECORD_FIELDS(47, DILLEN_MEMBERS_47)
    DILLEN_RECORD_FIELDS(48, DILLEN_MEMBERS_48)
    DILLEN_RECORD_FIELDS(49, DILLEN_MEMBERS_49)
    DILLEN_RECORD_FIELDS(50, DILLEN_MEMBERS_50)
    DILLEN_RECORD_FIELDS(51, DILLEN_MEMBERS_51)
    DILLEN_RECORD_FIELDS(52, DILLEN_MEMBERS_52)
    DILLEN_RECORD_FIELDS(53, DILLEN_MEMBERS_53)
    DILLEN_RECORD_FIELDS(54, DILLEN_MEMBERS_54)
    DILLEN_RECORD_FIELDS(55, DILLEN_MEMBERS_55)
    DILLEN_RECORD_FIELDS(56, DILLEN_MEMBERS_56)
    DILLEN_RECORD_FIELDS(57, DILLEN_MEMBERS_57)
    DILLEN_RECORD_FIELDS(58, DILLEN_MEMBERS_58)
    DILLEN_RECORD_FIELDS(59, DILLEN_MEMBERS_59)
    DILLEN_RECORD_FIELDS(60, DILLEN_MEMBERS_60)
    DILLEN_RECORD_FIELDS(61, DILLEN_MEMBERS_61)
    DILLEN_RECORD_FIELDS(62, DILLEN_MEMBERS_62)
    DILLEN_RECORD_FIELDS(63, DILLEN_MEMBERS_63)
    DILLEN_RECORD_FIELDS(64, DILLEN_MEMBERS_64)
#undef DILLEN_MEMBERS_1
#undef DILLEN_MEMBERS_2
#undef DILLEN_MEMBERS_3
#undef DILLEN_MEMBERS_4
#undef DILLEN_MEMBERS_5
#undef DILLEN_MEMBERS_6
#undef DILLEN_MEMBERS_7
#undef DILLEN_MEMBERS_8
#undef DILLEN_MEMBERS_9
#undef DILLEN_MEMBERS_10
#undef DILLEN_MEMBERS_11
#undef DILLEN_MEMBERS_12
#undef DILLEN_MEMBERS_13
#undef DILLEN_MEMBERS_14
#undef DILLEN_MEMBERS_15
#undef DILLEN_MEMBERS_16
#undef DILLEN_MEMBERS_17
#undef DILLEN_MEMBERS_18
#undef DILLEN_MEMBERS_19
#undef DILLEN_MEMBERS_20
#undef DILLEN_MEMBERS_21
#undef DILLEN_MEMBERS_22
#undef DILLEN_MEMBERS_23
#undef DILLEN_MEMBERS_24
#undef DILLEN_MEMBERS_25
#undef DILLEN_MEMBERS_26
#undef DILLEN_MEMBERS_27
#undef DILLEN_MEMBERS_28
#undef DILLEN_MEMBERS_29
#undef DILLEN_MEMBERS_30
#undef DILLEN_MEMBERS_31
#undef DILLEN_MEMBERS_32
#undef DILLEN_MEMBERS_33
#undef DILLEN_MEMBERS_34
#undef DILLEN_MEMBERS_35
#undef DILLEN_MEMBERS_36
#undef DILLEN_MEMBERS_37
#undef DILLEN_MEMBERS_38
#undef DILLEN_MEMBERS_39
#undef DILLEN_MEMBERS_40
#undef DILLEN_MEMBERS_41
#undef DILLEN_MEMBERS_42
#undef DILLEN_MEMBERS_43
#undef DILLEN_MEMBERS_44
#undef DILLEN_MEMBERS_45
#undef DILLEN_MEMBERS_46
#undef DILLEN_MEMBERS_47
#undef DILLEN_MEMBERS_48
#undef DILLEN_MEMBERS_49
#undef DILLEN_MEMBERS_50
#undef DILLEN_MEMBERS_51
#undef DILLEN_MEMBERS_52
#undef DILLEN_MEMBERS_53
#undef DILLEN_MEMBERS_54
#undef DILLEN_MEMBERS_55
#undef DILLEN_MEMBERS_56
#undef DILLEN_MEMBERS_57
#undef DILLEN_MEMBERS_58
#undef DILLEN_MEMBERS_59
#undef DILLEN_MEMBERS_60
#undef DILLEN_MEMBERS_61
#undef DILLEN_MEMBERS_62
#undef DILLEN_MEMBERS_63
#undef DILLEN_MEMBERS_64
#undef DILLEN_RECORD_FIELDS
}

}

class Archive
{
public:
    explicit Archive(std::string& output) : output_(&output) {}
    explicit Archive(std::string_view input) : remaining_(input) {}

    bool Reading() const noexcept { return !output_; }

    void Finish()
    {
        while (!pending_.empty())
        {
            auto step = std::move(pending_.front());
            pending_.pop_front();
            step();
        }
        if (!remaining_.empty()) throw std::runtime_error("Trailing initialization data");
        for (auto& action : complete_) action();
        complete_.clear();
    }

    void OnComplete(std::function<void()> action) { complete_.emplace_back(std::move(action)); }

    template<class Table>
    Table& References()
    {
        auto& table = references_[typeid(Table)];
        if (!table) table = std::make_shared<Table>();
        return *static_cast<Table*>(table.get());
    }

    void Charge(std::uint64_t bytes)
    {
        if (bytes > allocationBudget_) throw std::runtime_error("Initialization memory budget exceeded");
        allocationBudget_ -= bytes;
    }

    template<class Type>
    void Deferred(Type& value)
    {
        pending_.emplace_back([this, &value]() { (*this)(value); });
    }

    template<class... Types>
    void operator()(Types&... values)
    {
        (Item(values), ...);
    }

    std::uint32_t Count(std::size_t size)
    {
        if (size > std::numeric_limits<std::uint32_t>::max())
            throw std::runtime_error("Initialization collection is too large");
        auto count = static_cast<std::uint32_t>(size);
        Bytes(&count, sizeof(count));
        if (Reading() && count > remaining_.size())
            throw std::runtime_error("Invalid initialization collection length");
        return count;
    }

private:
    void Bytes(void* address, std::size_t length)
    {
        if (!length) return;
        if (output_) output_->append(static_cast<const char*>(address), length);
        else
        {
            if (length > remaining_.size()) throw std::runtime_error("Truncated initialization record");
            std::memcpy(address, remaining_.data(), length);
            remaining_.remove_prefix(length);
        }
    }

    template<class Type>
    void Item(Type& value)
    {
        using Value = std::remove_const_t<Type>;
        if constexpr (std::is_const_v<Type>)
        {
            if (Reading()) throw std::runtime_error("Cannot restore into a const value");
            Item(const_cast<Value&>(value));
        }
        else if constexpr (std::is_same_v<Type, bool>)
        {
            std::uint8_t byte = value ? 1 : 0;
            Bytes(&byte, 1);
            if (byte > 1) throw std::runtime_error("Invalid initialization flag");
            if (Reading()) value = byte != 0;
        }
        else if constexpr (std::is_arithmetic_v<Type> || std::is_enum_v<Type>)
            Bytes(&value, sizeof(value));
        else if constexpr (requires { Transfer(*this, value); }) Transfer(*this, value);
        else detail::Visit(value, *this);
    }

    void Item(std::string& value)
    {
        const auto count = Count(value.size());
        if (Reading()) value.resize(count);
        Bytes(value.data(), count);
    }

    template<class Type, std::size_t Length>
    void Item(std::array<Type, Length>& values)
    {
        for (auto& item : values) Item(item);
    }

    template<class First, class Second>
    void Item(std::pair<First, Second>& value)
    {
        (*this)(value.first, value.second);
    }

    template<class... Types>
    void Item(std::tuple<Types...>& value)
    {
        std::apply([&](auto&... members) { (*this)(members...); }, value);
    }

    template<class Type>
    void Item(std::optional<Type>& value)
    {
        bool exists = value.has_value();
        Item(exists);
        if (!exists) { if (Reading()) value.reset(); return; }
        if (Reading()) value.emplace();
        Item(*value);
    }

    template<class Type>
    void Item(std::shared_ptr<Type>& value)
    {
        using Value = std::remove_const_t<Type>;
        const std::type_index type(typeid(Value));
        if (!Reading())
        {
            if (!value) { std::uint32_t empty = 0; Item(empty); return; }
            auto& cache = ids_[type];
            const auto [found, inserted] = cache.try_emplace(value.get(), static_cast<std::uint32_t>(cache.size() + 1));
            Item(found->second);
            if (inserted) Item(*value);
            return;
        }
        std::uint32_t index = 0;
        Item(index);
        if (!index) { value.reset(); return; }
        auto& table = objects_[type];
        if (index <= table.size()) value = std::static_pointer_cast<Value>(table[index-1]);
        else
        {
            if (index != table.size() + 1) throw std::runtime_error("Invalid initialization reference");
            auto instance = std::make_shared<Value>();
            table.emplace_back(instance);
            value = instance;
            Item(*instance);
        }
    }

    template<class Type>
    void Item(std::unique_ptr<Type>& value)
    {
        bool exists = static_cast<bool>(value);
        Item(exists);
        if (!exists) { if (Reading()) value.reset(); return; }
        if (!Reading()) Item(*value);
        else
        {
            auto instance = std::make_unique<std::remove_const_t<Type>>();
            Item(*instance);
            value = std::move(instance);
        }
    }

    template<class Sequence>
    void Elements(Sequence& values)
    {
        const auto count = Count(values.size());
        if (Reading())
        {
            const auto bytes = static_cast<std::uint64_t>(count) * sizeof(typename Sequence::value_type);
            Charge(bytes);
            values.resize(count);
        }
        for (auto& item : values) Item(item);
    }

    template<class Type> void Item(std::vector<Type>& values) { Elements(values); }
    template<class Type> void Item(std::deque<Type>& values) { Elements(values); }

    void Item(std::vector<bool>& values)
    {
        const auto count = Count(values.size());
        if (Reading()) values.resize(count);
        for (std::size_t index = 0; index < count; ++index)
        {
            bool bit = values[index];
            Item(bit);
            if (Reading()) values[index] = bit;
        }
    }

    template<class Key, class Value, class Compare>
    void Item(std::map<Key, Value, Compare>& values)
    {
        const auto count = Count(values.size());
        if (!Reading()) { for (auto& item : values) Item(item); return; }
        values.clear();
        for (std::uint32_t index = 0; index < count; ++index)
        {
            Key key{};
            Item(key);
            if (!values.empty() && !values.key_comp()(values.rbegin()->first, key))
                throw std::runtime_error("Unordered initialization keys");
            auto row = values.try_emplace(values.end(), std::move(key));
            Item(row->second);
        }
    }

    template<class Key, class Compare>
    void Item(std::set<Key, Compare>& values)
    {
        const auto count = Count(values.size());
        if (!Reading()) { for (const auto& item : values) Item(item); return; }
        values.clear();
        for (std::uint32_t index = 0; index < count; ++index)
        {
            Key key{};
            Item(key);
            values.emplace_hint(values.end(), std::move(key));
        }
        if (values.size() != count) throw std::runtime_error("Duplicate initialization keys");
    }

    template<std::size_t Index = 0, class... Types>
    void Variant(std::uint32_t index, std::variant<Types...>& value)
    {
        if constexpr (Index == sizeof...(Types)) throw std::runtime_error("Invalid initialization variant");
        else if (index == Index)
        {
            if (Reading()) value.template emplace<Index>();
            Item(std::get<Index>(value));
        }
        else Variant<Index+1>(index, value);
    }

    template<class... Types>
    void Item(std::variant<Types...>& value)
    {
        auto index = static_cast<std::uint32_t>(value.index());
        Item(index);
        Variant(index, value);
    }

    std::string* output_ = nullptr;
    std::string_view remaining_;
    std::uint64_t allocationBudget_ = 8ull << 30;
    std::unordered_map<std::type_index, std::shared_ptr<void>> references_;
    std::unordered_map<std::type_index, std::unordered_map<const void*, std::uint32_t>> ids_;
    std::unordered_map<std::type_index, std::vector<std::shared_ptr<void>>> objects_;
    std::deque<std::function<void()>> pending_;
    std::vector<std::function<void()>> complete_;
};

}
