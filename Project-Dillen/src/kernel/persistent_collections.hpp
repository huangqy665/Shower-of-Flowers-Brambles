#pragma once

// Structurally shared collections for MechanismValue.
//
// Copying either container is O(1): the copy shares every node with the
// original. A change first makes the part it touches exclusive -- the path
// from the root to the changed entry of a map, the element buffer of a list
// -- and leaves everything else shared. Different versions of one collection
// therefore cost what they differ by, not what they contain, which is what a
// transaction needs when it keeps every intermediate version of a field.
//
// Value semantics are those of std::map / std::vector: a copy never observes
// a later change to the original. Reference counts are atomic because
// published Query Snapshots are read on other threads; a node is only changed
// in place while its count is one, i.e. while nobody else can see it.
//
// Mutation is explicit. Iterators are read-only, so code that changes an
// element goes through operator[], at(), Mutable() or an insert/erase member,
// each of which makes the touched part exclusive first. A reference obtained
// from one of those must not be used after the container (or a container
// holding it) has been copied: the copy would share the node it points into.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace dillen::kernel {

// Sharing facts for memory accounting, reported per node or buffer.
struct PersistentStorageVisit
{
    const void* identity = nullptr;
    std::size_t bytes = 0;
    std::size_t references = 0;
    bool shared = false;
};

// Whether a value reaches a given list buffer. A list appends in place to a
// buffer other versions share; an element that reaches that same buffer
// would make the buffer own itself and never be freed, so such an append
// copies instead. Element types that cannot hold lists keep the default.
template <class T>
struct PersistentBufferReach
{
    static bool Reaches(const T&, const void*) { return false; }
};

template <class Key, class Value, class Compare = std::less<Key>>
class PersistentMap
{
public:
    using key_type = Key;
    using mapped_type = Value;
    using value_type = std::pair<const Key, Value>;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using key_compare = Compare;
    using reference = const value_type&;
    using const_reference = const value_type&;
    using pointer = const value_type*;
    using const_pointer = const value_type*;

private:
    struct Node
    {
        template <class KeyArgument, class ValueArgument>
        Node(KeyArgument&& key, ValueArgument&& value)
            : entry(std::forward<KeyArgument>(key), std::forward<ValueArgument>(value))
        {
        }

        template <class KeyTuple, class ValueTuple>
        Node(std::piecewise_construct_t, KeyTuple&& key, ValueTuple&& value)
            : entry(std::piecewise_construct, std::forward<KeyTuple>(key), std::forward<ValueTuple>(value))
        {
        }

        // A path copy: same entry and children, children now shared.
        Node(const Node& other)
            : height(other.height), left(other.left), right(other.right), entry(other.entry)
        {
            Retain(left);
            Retain(right);
        }

        Node& operator=(const Node&) = delete;

        std::atomic<std::uint32_t> references{1};
        std::int8_t height = 1;
        Node* left = nullptr;
        Node* right = nullptr;
        value_type entry;
    };

    // AVL height is below 1.45 * log2(n + 2); 64 covers any size that fits
    // in memory.
    static constexpr std::size_t kMaximumDepth = 64;

public:
    class const_iterator
    {
    public:
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = typename PersistentMap::value_type;
        using difference_type = std::ptrdiff_t;
        using pointer = const value_type*;
        using reference = const value_type&;

        const_iterator() noexcept = default;

        // Only the occupied part of the path is copied: find() and end() stay
        // cheap even though the path has room for any reachable depth.
        const_iterator(const const_iterator& other) noexcept
            : root_(other.root_), depth_(other.depth_)
        {
            std::copy(other.path_, other.path_ + other.depth_, path_);
        }

        const_iterator& operator=(const const_iterator& other) noexcept
        {
            root_ = other.root_;
            depth_ = other.depth_;
            std::copy(other.path_, other.path_ + other.depth_, path_);
            return *this;
        }

        reference operator*() const { return path_[depth_ - 1]->entry; }
        pointer operator->() const { return &path_[depth_ - 1]->entry; }

        const_iterator& operator++()
        {
            const Node* current = path_[depth_ - 1];
            if (current->right != nullptr)
            {
                Push(current->right);
                while (path_[depth_ - 1]->left != nullptr) Push(path_[depth_ - 1]->left);
                return *this;
            }
            while (true)
            {
                const Node* child = path_[--depth_];
                if (depth_ == 0 || path_[depth_ - 1]->left == child) break;
            }
            return *this;
        }

        const_iterator operator++(int)
        {
            const_iterator previous = *this;
            ++*this;
            return previous;
        }

        const_iterator& operator--()
        {
            if (depth_ == 0)
            {
                for (const Node* node = root_; node != nullptr; node = node->right) Push(node);
                return *this;
            }
            const Node* current = path_[depth_ - 1];
            if (current->left != nullptr)
            {
                Push(current->left);
                while (path_[depth_ - 1]->right != nullptr) Push(path_[depth_ - 1]->right);
                return *this;
            }
            while (true)
            {
                const Node* child = path_[--depth_];
                if (depth_ == 0 || path_[depth_ - 1]->right == child) break;
            }
            return *this;
        }

        const_iterator operator--(int)
        {
            const_iterator previous = *this;
            --*this;
            return previous;
        }

        bool operator==(const const_iterator& other) const noexcept
        {
            return Current() == other.Current();
        }

        bool operator!=(const const_iterator& other) const noexcept
        {
            return !(*this == other);
        }

    private:
        friend class PersistentMap;

        explicit const_iterator(const Node* root) : root_(root) {}

        const Node* Current() const noexcept { return depth_ == 0 ? nullptr : path_[depth_ - 1]; }

        void Push(const Node* node)
        {
            if (depth_ == kMaximumDepth) throw std::length_error("PersistentMap depth exceeded");
            path_[depth_++] = node;
        }

        const Node* root_ = nullptr;
        std::size_t depth_ = 0;
        // Entries at and past depth_ are never read.
        const Node* path_[kMaximumDepth];
    };

    using iterator = const_iterator;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;
    using reverse_iterator = const_reverse_iterator;

    // Iterates a tree that MutableItems() made exclusive; values may change,
    // keys and the tree shape may not until the iteration ends.
    class mutable_iterator
    {
    public:
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = typename PersistentMap::value_type;
        using difference_type = std::ptrdiff_t;
        using pointer = value_type*;
        using reference = value_type&;

        mutable_iterator() noexcept = default;

        // Nodes are never const objects; exclusivity makes the write private.
        reference operator*() const { return const_cast<value_type&>(*base_); }
        pointer operator->() const { return &**this; }
        mutable_iterator& operator++() { ++base_; return *this; }
        mutable_iterator operator++(int) { mutable_iterator previous = *this; ++base_; return previous; }
        mutable_iterator& operator--() { --base_; return *this; }
        mutable_iterator operator--(int) { mutable_iterator previous = *this; --base_; return previous; }
        bool operator==(const mutable_iterator& other) const noexcept { return base_ == other.base_; }
        bool operator!=(const mutable_iterator& other) const noexcept { return base_ != other.base_; }

    private:
        friend class PersistentMap;

        explicit mutable_iterator(const_iterator base) : base_(base) {}

        const_iterator base_;
    };

    struct MutableRange
    {
        mutable_iterator first;
        mutable_iterator last;
        mutable_iterator begin() const { return first; }
        mutable_iterator end() const { return last; }
    };

    PersistentMap() noexcept = default;

    PersistentMap(std::initializer_list<value_type> entries)
    {
        for (const auto& entry : entries) emplace(entry.first, entry.second);
    }

    template <class InputIterator,
        class = std::enable_if_t<!std::is_integral_v<InputIterator>>>
    PersistentMap(InputIterator first, InputIterator last)
    {
        for (; first != last; ++first) emplace(first->first, first->second);
    }

    PersistentMap(const std::map<Key, Value, Compare>& entries)
        : PersistentMap(entries.begin(), entries.end())
    {
    }

    PersistentMap(const PersistentMap& other) noexcept
        : root_(other.root_), size_(other.size_)
    {
        Retain(root_);
    }

    PersistentMap(PersistentMap&& other) noexcept
        : root_(std::exchange(other.root_, nullptr)), size_(std::exchange(other.size_, 0))
    {
    }

    PersistentMap& operator=(const PersistentMap& other) noexcept
    {
        if (root_ != other.root_)
        {
            Retain(other.root_);
            Release(root_);
            root_ = other.root_;
        }
        size_ = other.size_;
        return *this;
    }

    PersistentMap& operator=(PersistentMap&& other) noexcept
    {
        if (this != &other)
        {
            Release(root_);
            root_ = std::exchange(other.root_, nullptr);
            size_ = std::exchange(other.size_, 0);
        }
        return *this;
    }

    PersistentMap& operator=(std::initializer_list<value_type> entries)
    {
        *this = PersistentMap(entries);
        return *this;
    }

    ~PersistentMap() { Release(root_); }

    operator std::map<Key, Value, Compare>() const
    {
        return std::map<Key, Value, Compare>(begin(), end());
    }

    bool empty() const noexcept { return size_ == 0; }
    size_type size() const noexcept { return size_; }
    static constexpr size_type max_size() noexcept { return std::numeric_limits<size_type>::max() / sizeof(Node); }

    const_iterator begin() const
    {
        const_iterator result(root_);
        for (const Node* node = root_; node != nullptr; node = node->left) result.Push(node);
        return result;
    }

    const_iterator end() const noexcept { return const_iterator(root_); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const noexcept { return end(); }
    const_reverse_iterator rbegin() const { return const_reverse_iterator(end()); }
    const_reverse_iterator rend() const { return const_reverse_iterator(begin()); }
    const_reverse_iterator crbegin() const { return rbegin(); }
    const_reverse_iterator crend() const { return rend(); }

    const_iterator find(const Key& key) const
    {
        const_iterator result(root_);
        for (const Node* node = root_; node != nullptr;)
        {
            result.Push(node);
            if (Compare{}(key, node->entry.first)) node = node->left;
            else if (Compare{}(node->entry.first, key)) node = node->right;
            else return result;
        }
        return end();
    }

    const_iterator lower_bound(const Key& key) const
    {
        return Bound(key, false);
    }

    const_iterator upper_bound(const Key& key) const
    {
        return Bound(key, true);
    }

    std::pair<const_iterator, const_iterator> equal_range(const Key& key) const
    {
        return {lower_bound(key), upper_bound(key)};
    }

    size_type count(const Key& key) const { return FindNode(key) == nullptr ? 0 : 1; }
    bool contains(const Key& key) const { return FindNode(key) != nullptr; }

    // Null when absent; never makes anything exclusive.
    const Value* get(const Key& key) const
    {
        const Node* node = FindNode(key);
        return node == nullptr ? nullptr : &node->entry.second;
    }

    const Value& at(const Key& key) const
    {
        const Node* node = FindNode(key);
        if (node == nullptr) throw std::out_of_range("PersistentMap::at");
        return node->entry.second;
    }

    Value& at(const Key& key)
    {
        if (FindNode(key) == nullptr) throw std::out_of_range("PersistentMap::at");
        return MutableValue(root_, key);
    }

    Value& operator[](const Key& key)
    {
        if (FindNode(key) == nullptr) InsertNew(new Node(key, Value{}));
        return MutableValue(root_, key);
    }

    Value& operator[](Key&& key)
    {
        if (FindNode(key) == nullptr)
        {
            Node* node = new Node(std::move(key), Value{});
            const Key& stored = node->entry.first;
            InsertNew(node);
            return MutableValue(root_, stored);
        }
        return MutableValue(root_, key);
    }

    // Exclusive access to an existing member, or null.
    Value* Mutable(const Key& key)
    {
        return FindNode(key) == nullptr ? nullptr : &MutableValue(root_, key);
    }

    // Every entry, writable. Makes the whole tree exclusive first (copying
    // the nodes another version shares), so it costs O(n) once.
    MutableRange MutableItems()
    {
        DetachAll(root_);
        return {mutable_iterator(begin()), mutable_iterator(end())};
    }

    template <class KeyArgument, class... Arguments>
    std::pair<const_iterator, bool> try_emplace(KeyArgument&& key, Arguments&&... arguments)
    {
        if (FindNode(key) != nullptr) return {find(key), false};
        Node* node = new Node(std::piecewise_construct,
            std::forward_as_tuple(std::forward<KeyArgument>(key)),
            std::forward_as_tuple(std::forward<Arguments>(arguments)...));
        const Key& stored = node->entry.first;
        InsertNew(node);
        return {find(stored), true};
    }

    template <class KeyArgument, class ValueArgument>
    std::pair<const_iterator, bool> emplace(KeyArgument&& key, ValueArgument&& value)
    {
        if (FindNode(key) != nullptr) return {find(key), false};
        Node* node = new Node(std::forward<KeyArgument>(key), std::forward<ValueArgument>(value));
        const Key& stored = node->entry.first;
        InsertNew(node);
        return {find(stored), true};
    }

    template <class First, class Second>
    std::pair<const_iterator, bool> emplace(std::pair<First, Second>&& entry)
    {
        return emplace(std::move(entry.first), std::move(entry.second));
    }

    template <class First, class Second>
    std::pair<const_iterator, bool> emplace(const std::pair<First, Second>& entry)
    {
        return emplace(entry.first, entry.second);
    }

    std::pair<const_iterator, bool> insert(const value_type& entry)
    {
        return emplace(entry.first, entry.second);
    }

    std::pair<const_iterator, bool> insert(value_type&& entry)
    {
        return emplace(entry.first, std::move(entry.second));
    }

    template <class InputIterator>
    void insert(InputIterator first, InputIterator last)
    {
        for (; first != last; ++first) emplace(first->first, first->second);
    }

    void insert(std::initializer_list<value_type> entries)
    {
        for (const auto& entry : entries) emplace(entry.first, entry.second);
    }

    template <class KeyArgument, class ValueArgument>
    std::pair<const_iterator, bool> insert_or_assign(KeyArgument&& key, ValueArgument&& value)
    {
        if (FindNode(key) == nullptr)
            return emplace(std::forward<KeyArgument>(key), std::forward<ValueArgument>(value));
        MutableValue(root_, key) = std::forward<ValueArgument>(value);
        return {find(key), false};
    }

    size_type erase(const Key& key)
    {
        if (FindNode(key) == nullptr) return 0;
        Erase(root_, key);
        --size_;
        return 1;
    }

    const_iterator erase(const_iterator position)
    {
        const_iterator next = position;
        ++next;
        if (next == end())
        {
            erase(Key(position->first));
            return end();
        }
        const Key following = next->first;
        erase(Key(position->first));
        return find(following);
    }

    const_iterator erase(const_iterator first, const_iterator last)
    {
        if (first == begin() && last == end())
        {
            clear();
            return end();
        }
        std::vector<Key> keys;
        for (; first != last; ++first) keys.push_back(first->first);
        const bool toEnd = last == end();
        const Key stop = toEnd ? Key{} : last->first;
        for (const auto& key : keys) erase(key);
        return toEnd ? end() : find(stop);
    }

    void clear() noexcept
    {
        Release(root_);
        root_ = nullptr;
        size_ = 0;
    }

    void swap(PersistentMap& other) noexcept
    {
        std::swap(root_, other.root_);
        std::swap(size_, other.size_);
    }

    friend void swap(PersistentMap& first, PersistentMap& second) noexcept { first.swap(second); }

    // Visits every node once per call, children after their parent. A node
    // reachable from another version reports references above one.
    template <class Visitor>
    void InspectStorage(Visitor&& visitor) const
    {
        Inspect(root_, false, visitor);
    }

    const void* StorageIdentity() const noexcept { return root_; }
    long StorageUseCount() const noexcept
    {
        return root_ == nullptr ? 0 : static_cast<long>(root_->references.load(std::memory_order_acquire));
    }
    static constexpr std::size_t NodeBytes() noexcept { return sizeof(Node); }

    // Element-wise, exactly as std::map. No shortcut on a shared root: a
    // collection holding NaN must stay unequal to itself, or whether a write
    // counts as a change would depend on sharing, which a reload discards.
    friend bool operator==(const PersistentMap& first, const PersistentMap& second)
    {
        if (first.size_ != second.size_) return false;
        return std::equal(first.begin(), first.end(), second.begin(),
            [](const value_type& left, const value_type& right) {
                return left.first == right.first && left.second == right.second;
            });
    }

    friend bool operator!=(const PersistentMap& first, const PersistentMap& second)
    {
        return !(first == second);
    }

    friend bool operator<(const PersistentMap& first, const PersistentMap& second)
    {
        return std::lexicographical_compare(first.begin(), first.end(), second.begin(), second.end(),
            [](const value_type& left, const value_type& right) {
                return left.first < right.first || (!(right.first < left.first) && left.second < right.second);
            });
    }

    friend bool operator>(const PersistentMap& first, const PersistentMap& second) { return second < first; }
    friend bool operator<=(const PersistentMap& first, const PersistentMap& second) { return !(second < first); }
    friend bool operator>=(const PersistentMap& first, const PersistentMap& second) { return !(first < second); }

private:
    static void Retain(Node* node) noexcept
    {
        if (node != nullptr) node->references.fetch_add(1, std::memory_order_relaxed);
    }

    static void Release(Node* node) noexcept
    {
        if (node != nullptr && node->references.fetch_sub(1, std::memory_order_acq_rel) == 1)
        {
            Release(node->left);
            Release(node->right);
            delete node;
        }
    }

    static bool Exclusive(const Node* node) noexcept
    {
        return node->references.load(std::memory_order_acquire) == 1;
    }

    // Makes the node in `slot` exclusive to this tree; its subtrees stay shared.
    static void Detach(Node*& slot)
    {
        if (Exclusive(slot)) return;
        Node* copy = new Node(*slot);
        Release(slot);
        slot = copy;
    }

    static void DetachAll(Node*& slot)
    {
        if (slot == nullptr) return;
        Detach(slot);
        DetachAll(slot->left);
        DetachAll(slot->right);
    }

    static int Height(const Node* node) noexcept { return node == nullptr ? 0 : node->height; }

    static void UpdateHeight(Node& node) noexcept
    {
        node.height = static_cast<std::int8_t>(1 + std::max(Height(node.left), Height(node.right)));
    }

    // Rotations relink exclusive nodes; entries never move, so a reference to
    // an entry of an exclusive tree survives inserts as it does in std::map.
    static void RotateLeft(Node*& slot)
    {
        Detach(slot->right);
        Node* promoted = slot->right;
        slot->right = promoted->left;
        UpdateHeight(*slot);
        promoted->left = slot;
        UpdateHeight(*promoted);
        slot = promoted;
    }

    static void RotateRight(Node*& slot)
    {
        Detach(slot->left);
        Node* promoted = slot->left;
        slot->left = promoted->right;
        UpdateHeight(*slot);
        promoted->right = slot;
        UpdateHeight(*promoted);
        slot = promoted;
    }

    static void Balance(Node*& slot)
    {
        UpdateHeight(*slot);
        const int balance = Height(slot->left) - Height(slot->right);
        if (balance > 1)
        {
            if (Height(slot->left->left) < Height(slot->left->right))
            {
                Detach(slot->left);
                RotateLeft(slot->left);
            }
            RotateRight(slot);
        }
        else if (balance < -1)
        {
            if (Height(slot->right->right) < Height(slot->right->left))
            {
                Detach(slot->right);
                RotateRight(slot->right);
            }
            RotateLeft(slot);
        }
    }

    const Node* FindNode(const Key& key) const
    {
        const Node* node = root_;
        while (node != nullptr)
        {
            if (Compare{}(key, node->entry.first)) node = node->left;
            else if (Compare{}(node->entry.first, key)) node = node->right;
            else return node;
        }
        return nullptr;
    }

    const_iterator Bound(const Key& key, bool upper) const
    {
        // Track the path to the last node satisfying the bound.
        const_iterator path(root_);
        const_iterator best(root_);
        for (const Node* node = root_; node != nullptr;)
        {
            path.Push(node);
            const bool goLeft = upper ? Compare{}(key, node->entry.first) : !Compare{}(node->entry.first, key);
            if (goLeft)
            {
                best = path;
                node = node->left;
            }
            else node = node->right;
        }
        return best;
    }

    static Value& MutableValue(Node*& slot, const Key& key)
    {
        Detach(slot);
        if (Compare{}(key, slot->entry.first)) return MutableValue(slot->left, key);
        if (Compare{}(slot->entry.first, key)) return MutableValue(slot->right, key);
        return slot->entry.second;
    }

    // Takes ownership of `node`, whose key is known to be absent.
    void InsertNew(Node* node)
    {
        try
        {
            Insert(root_, node);
        }
        catch (...)
        {
            delete node;
            throw;
        }
        ++size_;
    }

    static void Insert(Node*& slot, Node* node)
    {
        if (slot == nullptr)
        {
            slot = node;
            return;
        }
        Detach(slot);
        if (Compare{}(node->entry.first, slot->entry.first)) Insert(slot->left, node);
        else Insert(slot->right, node);
        Balance(slot);
    }

    // Unlinks the smallest node of a non-empty subtree and returns it, exclusive.
    static Node* TakeFirst(Node*& slot)
    {
        Detach(slot);
        if (slot->left == nullptr)
        {
            Node* first = slot;
            slot = first->right;
            first->right = nullptr;
            return first;
        }
        Node* first = TakeFirst(slot->left);
        Balance(slot);
        return first;
    }

    static void Erase(Node*& slot, const Key& key)
    {
        Detach(slot);
        if (Compare{}(key, slot->entry.first))
        {
            Erase(slot->left, key);
            Balance(slot);
            return;
        }
        if (Compare{}(slot->entry.first, key))
        {
            Erase(slot->right, key);
            Balance(slot);
            return;
        }
        Node* removed = slot;
        if (removed->left == nullptr || removed->right == nullptr)
        {
            slot = removed->left != nullptr ? removed->left : removed->right;
            removed->left = nullptr;
            removed->right = nullptr;
            Release(removed);
            return;
        }
        Node* successor = TakeFirst(removed->right);
        successor->left = removed->left;
        successor->right = removed->right;
        removed->left = nullptr;
        removed->right = nullptr;
        Release(removed);
        slot = successor;
        Balance(slot);
    }

    template <class Visitor>
    static void Inspect(const Node* node, bool inheritedShared, Visitor& visitor)
    {
        if (node == nullptr) return;
        const auto references = node->references.load(std::memory_order_acquire);
        const bool shared = inheritedShared || references > 1;
        visitor(node->entry, PersistentStorageVisit{node, sizeof(Node), references, shared});
        Inspect(node->left, shared, visitor);
        Inspect(node->right, shared, visitor);
    }

    Node* root_ = nullptr;
    size_type size_ = 0;
};

// A vector whose versions can share one element buffer.
//
// A version is a buffer and a length. Appending to the newest version of a
// buffer writes the next slot in place and leaves older versions untouched,
// since they never look past their own length -- so a transaction appending
// to one list N times keeps N versions in O(N) elements. Any other change on
// a shared buffer copies the version's elements first (each element copy is
// O(1) for nested collections).
template <class T>
class PersistentList
{
private:
    struct Buffer
    {
        std::atomic<std::uint32_t> references{1};
        std::atomic<std::size_t> used{0};
        std::size_t capacity = 0;
    };

public:
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference = const T&;
    using const_reference = const T&;
    using pointer = const T*;
    using const_pointer = const T*;
    using const_iterator = const T*;
    using iterator = const T*;
    using const_reverse_iterator = std::reverse_iterator<const T*>;
    using reverse_iterator = const_reverse_iterator;

    PersistentList() noexcept = default;

    PersistentList(std::initializer_list<T> values)
    {
        reserve(values.size());
        for (const auto& value : values) push_back(value);
    }

    template <class InputIterator,
        class = std::enable_if_t<!std::is_integral_v<InputIterator>>>
    PersistentList(InputIterator first, InputIterator last)
    {
        if constexpr (std::is_base_of_v<std::forward_iterator_tag,
                          typename std::iterator_traits<InputIterator>::iterator_category>)
            reserve(static_cast<size_type>(std::distance(first, last)));
        for (; first != last; ++first) emplace_back(*first);
    }

    explicit PersistentList(size_type count, const T& value = T{})
    {
        reserve(count);
        for (size_type index = 0; index < count; ++index) push_back(value);
    }

    PersistentList(const std::vector<T>& values) : PersistentList(values.begin(), values.end()) {}

    PersistentList(std::vector<T>&& values)
    {
        reserve(values.size());
        for (auto& value : values) push_back(std::move(value));
    }

    PersistentList(const PersistentList& other) noexcept
        : buffer_(other.buffer_), size_(other.size_)
    {
        Retain(buffer_);
    }

    PersistentList(PersistentList&& other) noexcept
        : buffer_(std::exchange(other.buffer_, nullptr)), size_(std::exchange(other.size_, 0))
    {
    }

    PersistentList& operator=(const PersistentList& other) noexcept
    {
        if (buffer_ != other.buffer_)
        {
            Retain(other.buffer_);
            Release(buffer_);
            buffer_ = other.buffer_;
        }
        size_ = other.size_;
        return *this;
    }

    PersistentList& operator=(PersistentList&& other) noexcept
    {
        if (this != &other)
        {
            Release(buffer_);
            buffer_ = std::exchange(other.buffer_, nullptr);
            size_ = std::exchange(other.size_, 0);
        }
        return *this;
    }

    PersistentList& operator=(std::initializer_list<T> values)
    {
        *this = PersistentList(values);
        return *this;
    }

    ~PersistentList() { Release(buffer_); }

    operator std::vector<T>() const { return std::vector<T>(begin(), end()); }

    bool empty() const noexcept { return size_ == 0; }
    size_type size() const noexcept { return size_; }
    size_type capacity() const noexcept { return buffer_ == nullptr ? 0 : buffer_->capacity; }
    static constexpr size_type max_size() noexcept { return std::numeric_limits<difference_type>::max() / 64; }

    const T* data() const noexcept { return buffer_ == nullptr ? nullptr : Elements(buffer_); }
    const_iterator begin() const noexcept { return data(); }
    const_iterator end() const noexcept { return data() + size_; }
    const_iterator cbegin() const noexcept { return begin(); }
    const_iterator cend() const noexcept { return end(); }
    const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
    const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
    const_reverse_iterator crbegin() const noexcept { return rbegin(); }
    const_reverse_iterator crend() const noexcept { return rend(); }

    const T& operator[](size_type index) const { return data()[index]; }
    const T& at(size_type index) const
    {
        if (index >= size_) throw std::out_of_range("PersistentList::at");
        return data()[index];
    }
    const T& front() const { return data()[0]; }
    const T& back() const { return data()[size_ - 1]; }

    // Exclusive access; copies the elements first when the buffer is shared.
    T& operator[](size_type index) { return MutableData()[index]; }
    T& at(size_type index)
    {
        if (index >= size_) throw std::out_of_range("PersistentList::at");
        return MutableData()[index];
    }
    T& front() { return MutableData()[0]; }
    T& back() { return MutableData()[size_ - 1]; }
    T* MutableData()
    {
        MakeExclusive(size_);
        return buffer_ == nullptr ? nullptr : Elements(buffer_);
    }
    T* MutableBegin() { return MutableData(); }
    T* MutableEnd() { return MutableData() + size_; }

    struct MutableRange
    {
        T* first = nullptr;
        T* last = nullptr;
        T* begin() const noexcept { return first; }
        T* end() const noexcept { return last; }
    };

    // Every element, writable; the length must not change while it is used.
    MutableRange MutableItems()
    {
        T* elements = MutableData();
        return {elements, elements == nullptr ? nullptr : elements + size_};
    }

    void push_back(const T& value) { emplace_back(value); }
    void push_back(T&& value) { emplace_back(std::move(value)); }

    template <class... Arguments>
    T& emplace_back(Arguments&&... arguments)
    {
        T value(std::forward<Arguments>(arguments)...);
        // An exclusive buffer cannot be reached from the element: the
        // element's own reference would make it shared.
        if (buffer_ != nullptr && size_ < buffer_->capacity
            && (Exclusive(buffer_) || !PersistentBufferReach<T>::Reaches(value, buffer_)))
        {
            std::size_t expected = size_;
            if (buffer_->used.compare_exchange_strong(expected, size_ + 1, std::memory_order_acq_rel))
                return Construct(std::move(value));
            if (Exclusive(buffer_))
            {
                Truncate(buffer_, size_);
                buffer_->used.store(size_ + 1, std::memory_order_release);
                return Construct(std::move(value));
            }
        }
        Reallocate(Grow(size_ + 1));
        buffer_->used.store(size_ + 1, std::memory_order_release);
        return Construct(std::move(value));
    }

    void pop_back()
    {
        MakeExclusive(size_);
        Truncate(buffer_, size_ - 1);
        --size_;
    }

    void reserve(size_type count)
    {
        if (count > capacity()) Reallocate(count);
    }

    void shrink_to_fit()
    {
        if (buffer_ != nullptr && capacity() != size_) Reallocate(size_);
    }

    void resize(size_type count)
    {
        resize(count, T{});
    }

    void resize(size_type count, const T& value)
    {
        if (count <= size_)
        {
            MakeExclusive(size_);
            if (buffer_ != nullptr) Truncate(buffer_, count);
            size_ = count;
            return;
        }
        reserve(count);
        while (size_ < count) push_back(value);
    }

    void clear() noexcept
    {
        Release(buffer_);
        buffer_ = nullptr;
        size_ = 0;
    }

    template <class InputIterator,
        class = std::enable_if_t<!std::is_integral_v<InputIterator>>>
    void assign(InputIterator first, InputIterator last)
    {
        *this = PersistentList(first, last);
    }

    void assign(size_type count, const T& value) { *this = PersistentList(count, value); }
    void assign(std::initializer_list<T> values) { *this = PersistentList(values); }

    const_iterator insert(const_iterator position, const T& value) { return insert(position, size_type{1}, value); }
    const_iterator insert(const_iterator position, T&& value)
    {
        const size_type index = Index(position);
        emplace_back(std::move(value));
        T* elements = MutableData();
        std::rotate(elements + index, elements + size_ - 1, elements + size_);
        return begin() + index;
    }

    const_iterator insert(const_iterator position, size_type count, const T& value)
    {
        const size_type index = Index(position);
        reserve(size_ + count);
        for (size_type added = 0; added < count; ++added) push_back(value);
        T* elements = MutableData();
        std::rotate(elements + index, elements + size_ - count, elements + size_);
        return begin() + index;
    }

    template <class InputIterator,
        class = std::enable_if_t<!std::is_integral_v<InputIterator>>>
    const_iterator insert(const_iterator position, InputIterator first, InputIterator last)
    {
        const size_type index = Index(position);
        const size_type before = size_;
        for (; first != last; ++first) emplace_back(*first);
        T* elements = MutableData();
        std::rotate(elements + index, elements + before, elements + size_);
        return begin() + index;
    }

    const_iterator insert(const_iterator position, std::initializer_list<T> values)
    {
        return insert(position, values.begin(), values.end());
    }

    template <class... Arguments>
    const_iterator emplace(const_iterator position, Arguments&&... arguments)
    {
        return insert(position, T(std::forward<Arguments>(arguments)...));
    }

    const_iterator erase(const_iterator position) { return erase(position, position + 1); }

    const_iterator erase(const_iterator first, const_iterator last)
    {
        const size_type from = Index(first);
        const size_type to = Index(last);
        if (from == to) return begin() + from;
        T* elements = MutableData();
        std::move(elements + to, elements + size_, elements + from);
        Truncate(buffer_, size_ - (to - from));
        size_ -= to - from;
        return begin() + from;
    }

    void swap(PersistentList& other) noexcept
    {
        std::swap(buffer_, other.buffer_);
        std::swap(size_, other.size_);
    }

    friend void swap(PersistentList& first, PersistentList& second) noexcept { first.swap(second); }

    template <class Visitor>
    void InspectStorage(Visitor&& visitor) const
    {
        if (buffer_ == nullptr) return;
        const auto references = buffer_->references.load(std::memory_order_acquire);
        visitor(PersistentStorageVisit{buffer_, HeaderBytes() + buffer_->capacity * sizeof(T),
            references, references > 1});
    }

    const void* StorageIdentity() const noexcept { return buffer_; }
    long StorageUseCount() const noexcept
    {
        return buffer_ == nullptr ? 0 : static_cast<long>(buffer_->references.load(std::memory_order_acquire));
    }
    static constexpr std::size_t HeaderBytes() noexcept
    {
        return (sizeof(Buffer) + alignof(T) - 1) / alignof(T) * alignof(T);
    }

    // Element-wise, exactly as std::vector; see PersistentMap::operator==.
    friend bool operator==(const PersistentList& first, const PersistentList& second)
    {
        if (first.size_ != second.size_) return false;
        return std::equal(first.begin(), first.end(), second.begin());
    }

    friend bool operator!=(const PersistentList& first, const PersistentList& second)
    {
        return !(first == second);
    }

    friend bool operator<(const PersistentList& first, const PersistentList& second)
    {
        return std::lexicographical_compare(first.begin(), first.end(), second.begin(), second.end());
    }

    friend bool operator>(const PersistentList& first, const PersistentList& second) { return second < first; }
    friend bool operator<=(const PersistentList& first, const PersistentList& second) { return !(second < first); }
    friend bool operator>=(const PersistentList& first, const PersistentList& second) { return !(first < second); }

private:
    static T* Elements(Buffer* buffer) noexcept
    {
        return reinterpret_cast<T*>(reinterpret_cast<char*>(buffer) + HeaderBytes());
    }

    static const T* Elements(const Buffer* buffer) noexcept
    {
        return reinterpret_cast<const T*>(reinterpret_cast<const char*>(buffer) + HeaderBytes());
    }

    static Buffer* Allocate(size_type capacity)
    {
        void* storage = ::operator new(HeaderBytes() + capacity * sizeof(T));
        Buffer* buffer = new (storage) Buffer();
        buffer->capacity = capacity;
        return buffer;
    }

    static void Truncate(Buffer* buffer, size_type length) noexcept
    {
        const size_type used = buffer->used.load(std::memory_order_acquire);
        T* elements = Elements(buffer);
        for (size_type index = length; index < used; ++index) elements[index].~T();
        buffer->used.store(std::min(used, length), std::memory_order_release);
    }

    static void Retain(Buffer* buffer) noexcept
    {
        if (buffer != nullptr) buffer->references.fetch_add(1, std::memory_order_relaxed);
    }

    static void Release(Buffer* buffer) noexcept
    {
        if (buffer != nullptr && buffer->references.fetch_sub(1, std::memory_order_acq_rel) == 1)
        {
            Truncate(buffer, 0);
            buffer->~Buffer();
            ::operator delete(buffer);
        }
    }

    static bool Exclusive(const Buffer* buffer) noexcept
    {
        return buffer->references.load(std::memory_order_acquire) == 1;
    }

    size_type Grow(size_type needed) const noexcept
    {
        const size_type current = capacity();
        const size_type doubled = current < 4 ? 4 : current + current / 2;
        return std::max(needed, doubled);
    }

    size_type Index(const_iterator position) const noexcept
    {
        return position == nullptr ? 0 : static_cast<size_type>(position - data());
    }

    // Copies this version's elements into a fresh buffer of `capacity`.
    void Reallocate(size_type capacity)
    {
        Buffer* replacement = Allocate(capacity);
        T* target = Elements(replacement);
        size_type built = 0;
        try
        {
            const bool exclusive = buffer_ != nullptr && Exclusive(buffer_);
            for (; built < size_; ++built)
            {
                if (exclusive) new (target + built) T(std::move(Elements(buffer_)[built]));
                else new (target + built) T(Elements(buffer_)[built]);
            }
        }
        catch (...)
        {
            replacement->used.store(built, std::memory_order_release);
            Release(replacement);
            throw;
        }
        replacement->used.store(size_, std::memory_order_release);
        Release(buffer_);
        buffer_ = replacement;
    }

    // Makes the buffer exclusive and drops slots past this version.
    void MakeExclusive(size_type capacity)
    {
        if (buffer_ == nullptr) return;
        if (!Exclusive(buffer_))
        {
            Reallocate(std::max(capacity, size_));
            return;
        }
        Truncate(buffer_, size_);
    }

    T& Construct(T&& value) noexcept
    {
        T* slot = new (Elements(buffer_) + size_) T(std::move(value));
        ++size_;
        return *slot;
    }

    Buffer* buffer_ = nullptr;
    size_type size_ = 0;
};

}
