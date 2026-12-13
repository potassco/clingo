#include <algorithm>
#include <clingo/core/symbol.hh>

#include <clingo/util/compiler.hh>
#include <clingo/util/print.hh>
#include <clingo/util/small_vector.hh>
#include <clingo/util/unordered_set.hh>

#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <mutex>
#include <stdexcept>

// #define DEBUG_GC

// NOLINTBEGIN(readability-magic-numbers,modernize-avoid-c-arrays,cppcoreguidelines-pro-bounds-pointer-arithmetic,cppcoreguidelines-pro-type-reinterpret-cast,cppcoreguidelines-pro-bounds-constant-array-index,performance-no-int-to-ptr)

namespace CppClingo {

static_assert(sizeof(size_t) <= sizeof(uint64_t));

auto bigint_refcount(uint64_t repr) -> std::atomic_size_t &;

namespace {

using namespace SymbolRep;

//! Whether to collect garbage whenever it is safe to stress test marking.
#ifdef CLINGO_GC_STRESS
constexpr bool stress = true;
#else
constexpr bool stress = false;
#endif

struct Sized {
    uint64_t size : 63;
    uint64_t tag : 1;
};

auto alloc_size(void const *mem) -> size_t {
    return (reinterpret_cast<Sized const *>(mem) - 1)->size;
}

//! Simple thread-safe allocator prefixing pointers with a size.
//!
//! The size can be obtained using function alloc_size().
class SimpleAlloc {
  public:
    //! Allocated memory aligned to uint64_t.
    static auto alloc(size_t n) -> void * {
        auto k = n + sizeof(Sized);
        auto *data = reinterpret_cast<Sized *>(::operator new[](k));
        new (data) Sized{n, 1};
        return data + 1;
    }

    //! Deallocate the given memory.
    static void dealloc(void *mem) {
        if (mem != nullptr) {
            ::operator delete[](reinterpret_cast<Sized *>(mem) - 1);
        }
    }
};

//! A slotted allocator made for single-thread or locked multi-threaded use.
//!
//! Symbols are allocated in few distinct sizes, which this allocator serves
//! from per-size free lists.
class SlottedAlloc {
  public:
    struct Node {
        uint64_t size : 63;
        uint64_t tag : 1;
        Node *next;
    };
    struct Head {
        Node *node = nullptr;
        size_t use_count = 0;
    };
    struct SmallBlock {
        SmallBlock *prev;
        SmallBlock *next;
    };
    struct LargeNode {
        LargeNode *prev;
        LargeNode *next;
        Sized sized;
    };

    static constexpr size_t ptr_size = sizeof(Node *);
    static constexpr size_t max_slot = 256;
    static constexpr size_t max_alloc = 4096;
    static constexpr size_t page_size = 4096;

    SlottedAlloc() = default;
    SlottedAlloc(SlottedAlloc &&) = delete;
    auto operator=(SlottedAlloc &&) -> SlottedAlloc & = delete;
    ~SlottedAlloc() noexcept { release(); }

    void release() noexcept {
        for (auto &head : free_list_) {
            head.node = nullptr;
            head.use_count = 0;
        }
        while (small_head_ != nullptr) {
            auto *next = small_head_->next;
            ::operator delete[](small_head_);
            small_head_ = next;
        }
        while (large_head_ != nullptr) {
            auto *next = large_head_->next;
            ::operator delete[](large_head_);
            large_head_ = next;
        }
    }

    //! Allocate memory aligned to uint64_t.
    auto alloc(size_t n) -> void * {
        void *mem = nullptr;
        if (n < max_slot) {
            auto k = block_size_(n);
            auto &head = free_list_[n];
            auto &node = head.node;
            if (node == nullptr) {
                // use limited exponential growth scheme for allocation
                size_t m = (head.use_count < max_alloc ? head.use_count + 1 : max_alloc) * k;
                auto total = sizeof(SmallBlock) + m;
                // fill up to a multiple of page_size to avoid fragmentation
                if (auto rem = total % page_size; rem != 0) {
                    m += page_size - rem;
                }
                // subtract unusable bytes at the end that are too small to
                // hold a further node
                m -= m % k;
                static_assert(alignof(Node *) <= alignof(uint64_t));
                auto *block = reinterpret_cast<SmallBlock *>(::operator new[](sizeof(SmallBlock) + m));
                block->prev = nullptr;
                block->next = small_head_;
                if (small_head_ != nullptr) {
                    small_head_->prev = block;
                }
                small_head_ = block;
                node = reinterpret_cast<Node *>(block + 1);
                // tag the beginning of the memory block
                new (node) Node{m, 1, nullptr};
            }
            Node *old = node;
            if (node->size == k) {
                node = node->next;
            } else {
                node = reinterpret_cast<Node *>(reinterpret_cast<char *>(old) + k);
                new (node) Node{old->size - k, 0, old->next};
            }
            old->size = n;
            mem = reinterpret_cast<Sized *>(old) + 1;
            ++head.use_count;
        } else {
            auto *node = reinterpret_cast<LargeNode *>(::operator new[](sizeof(LargeNode) + n));
            node->prev = nullptr;
            node->next = large_head_;
            node->sized = Sized{n, 1};
            if (large_head_ != nullptr) {
                large_head_->prev = node;
            }
            large_head_ = node;
            mem = &node->sized + 1;
        }
        return mem;
    }

    //! Deallocate the given memory.
    void dealloc(void *mem) {
        if (mem != nullptr) {
            size_t n = alloc_size(mem);
            if (n < max_slot) {
                // put node in the free list
                auto &head = free_list_[n];
                auto *node = reinterpret_cast<Node *>(reinterpret_cast<Sized *>(mem) - 1);
                node->next = head.node;
                node->size = block_size_(n);
                head.node = node;
                --head.use_count;
                if (head.use_count == 0) {
                    free_head_(head);
                }
            } else {
                auto *sized = reinterpret_cast<Sized *>(mem) - 1;
                auto *node =
                    reinterpret_cast<LargeNode *>(reinterpret_cast<char *>(sized) - offsetof(LargeNode, sized));
                if (node->prev != nullptr) {
                    node->prev->next = node->next;
                } else {
                    large_head_ = node->next;
                }
                if (node->next != nullptr) {
                    node->next->prev = node->prev;
                }
                ::operator delete[](node);
            }
        }
    }

  private:
    static auto block_size_(size_t n) -> size_t {
        // the usable block must at least be able to hold a pointer
        auto l = (n < ptr_size ? ptr_size : n);
        // align the same as Sized
        // (restricts for which types the allocator can be used)
        auto r = l % alignof(Sized);
        if (r > 0) {
            l += alignof(Sized) - r;
        }
        // we have to store the size
        return l + sizeof(Sized);
    }

    void free_head_(Head &head) {
        Node *node = head.node;
        head.node = nullptr;
        head.use_count = 0;
        // filter allocated block starts
        Node *begin = nullptr;
        while (node != nullptr) {
            auto *next = node->next;
            if (node->tag == 1) {
                node->next = begin;
                begin = node;
            }
            node = next;
        }
        // delete allocated blocks
        while (begin != nullptr) {
            auto *next = begin->next;
            auto *block = reinterpret_cast<SmallBlock *>(reinterpret_cast<char *>(begin) - sizeof(SmallBlock));
            if (block->prev != nullptr) {
                block->prev->next = block->next;
            } else {
                small_head_ = block->next;
            }
            if (block->next != nullptr) {
                block->next->prev = block->prev;
            }
            ::operator delete[](block);
            begin = next;
        }
    }

    std::array<Head, max_slot> free_list_;
    SmallBlock *small_head_ = nullptr;
    LargeNode *large_head_ = nullptr;
};

constexpr auto dec_bit = static_cast<size_t>(1) << ((8 * sizeof(size_t)) - 1);
constexpr auto mark_bit = static_cast<size_t>(1) << ((8 * sizeof(size_t)) - 2);

[[maybe_unused]] auto held_ref(std::atomic_size_t const &ref) noexcept -> bool {
    return (ref.load(std::memory_order::relaxed) & ~(dec_bit | mark_bit)) != 0;
}

auto free_ref(std::atomic_size_t const &ref) noexcept -> bool {
    auto val = ref.load(std::memory_order::relaxed);
    return (val & ~(dec_bit | mark_bit)) == 0 && (val & dec_bit) == 0;
}

void clear_ref(std::atomic_size_t &ref) noexcept {
    ref.fetch_and(~dec_bit, std::memory_order::relaxed);
}

void inc_ref(std::atomic_size_t &ref) noexcept {
    ref.fetch_add(1, std::memory_order::relaxed);
}
void dec_ref(std::atomic_size_t &ref) noexcept {
    assert(held_ref(ref));
    ref.fetch_or(dec_bit, std::memory_order::relaxed);
    ref.fetch_sub(1, std::memory_order::relaxed);
}

auto mark_ref(std::atomic_size_t &ref, bool only_if_referenced = false) noexcept -> bool {
    // This function also considers a symbol as referenced if its dec bit is
    // set. This is important because it might have been the owner of another
    // symbol that another thread has taken ownership of unnoticed.
    auto val = ref.load(std::memory_order::relaxed);
    if ((val & mark_bit) == 0 && (!only_if_referenced || val != 0)) {
        ref.fetch_or(mark_bit, std::memory_order::relaxed);
        return true;
    }
    return false;
}
auto unmark_ref(std::atomic_size_t &ref) noexcept -> bool {
    return (ref.fetch_and(~mark_bit, std::memory_order::relaxed) & mark_bit) != 0;
}

//! Helper to manage the reference count of a symbol.
template <class T> class RefCounted {
  public:
    using value_type = T;
    static constexpr size_t adjust = std::is_same_v<T, char> ? 1 : 0;

    [[nodiscard]] static auto from_repr(uint64_t repr) -> RefCounted & { return *reinterpret_cast<RefCounted *>(repr); }
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    template <class Alloc> static auto alloc(Alloc &alloc, size_t n, bool referenced) -> RefCounted * {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,cppcoreguidelines-owning-memory)
        return new (alloc.alloc(sizeof(RefCounted) + (sizeof(value_type) * (n + adjust)))) RefCounted(referenced);
    }
    template <class Alloc> auto dealloc(Alloc &alloc) { alloc.dealloc(this); }
    auto data() -> T * {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay)
        return data_;
    }
    auto hash() const -> size_t { return hash_; }
    static constexpr auto hash_offset() -> size_t { return offsetof(RefCounted, hash_); }
    void compute_hash(size_t n) {
        if constexpr (std::is_same_v<T, char>) {
            hash_ = std::hash<std::string_view>{}(std::string_view(data(), n));
        } else {
            hash_ = Util::value_hash(std::span(data(), n));
        }
    }
    [[nodiscard]] auto span() noexcept -> std::span<T> { return {data(), size()}; }
    [[nodiscard]] auto head() noexcept -> T & { return *data(); }
    [[nodiscard]] auto tail() noexcept -> std::span<T> { return {data() + 1, size() - 1}; }
    [[nodiscard]] auto view() noexcept -> std::string_view { return {data(), size()}; }
    auto size() const -> size_t { return ((alloc_size(this) - sizeof(RefCounted)) / sizeof(value_type)) - adjust; }
    auto ref_count() noexcept -> std::atomic_size_t & { return ref_count_; }

  private:
    // NOLINTNEXTLINE(modernize-use-equals-default)
    explicit RefCounted(bool referenced) : ref_count_{referenced ? 1U : 0U} {}

    std::atomic_size_t mutable ref_count_;
    size_t hash_ = 0;
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_B
    T data_[0];
    CLINGO_IGNORE_ZERO_SIZED_ARRAY_E
};

using SymbolArray = RefCounted<Symbol>;
static_assert(SymbolArray::hash_offset() == SymbolRep::HASH_OFFSET);

//! Compute the hash of a symbol array consisting of an optional head symbol followed by the given symbols.
//!
//! This agrees with the hash computed by RefCounted<Symbol>::compute_hash,
//! which combines the hashes of the elements from left to right.
auto hash_symbols(std::optional<Symbol> head, SymbolSpan tail) -> size_t {
    auto it = tail.begin();
    auto seed = size_t{0};
    if (head.has_value()) {
        seed = Util::value_hash(*head);
    } else if (it != tail.end()) {
        seed = Util::value_hash(*it++);
    } else {
        return Util::hash_combine();
    }
    for (; it != tail.end(); ++it) {
        seed = Util::hash_combine(seed, Util::value_hash(*it));
    }
    return seed;
}

//! A view of a symbol array to look up keys without constructing them.
class SymbolArrayView {
  public:
    //! Construct a view of a tuple.
    explicit SymbolArrayView(SymbolSpan args) : tail_{args}, hash_{hash_symbols(std::nullopt, args)} {}

    //! Construct a view of a function with the given name symbol.
    SymbolArrayView(Symbol name, SymbolSpan args) : head_{name}, tail_{args}, hash_{hash_symbols(name, args)} {}

    //! Get the hash of the view.
    [[nodiscard]] auto hash() const noexcept -> size_t { return hash_; }

    //! Check whether the view matches the given symbols.
    [[nodiscard]] auto matches(SymbolSpan symbols) const -> bool {
        if (head_.has_value()) {
            return symbols.size() == tail_.size() + 1 && symbols.front() == *head_ &&
                   std::ranges::equal(symbols.subspan(1), tail_);
        }
        return std::ranges::equal(symbols, tail_);
    }

  private:
    std::optional<Symbol> head_;
    SymbolSpan tail_;
    size_t hash_;
};

class KeySymbolArray {
  public:
    KeySymbolArray() = default;

    template <class Alloc> KeySymbolArray(Alloc &alloc, SymbolSpan symbols, bool referenced) {
        static_assert(alignof(Symbol) <= alignof(uint64_t));
        size_t n = symbols.size();
        auto *data = SymbolArray::alloc(alloc, n, referenced);
        // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
        std::ranges::copy(symbols, data->data());
        data->compute_hash(n);
        assert(data->hash() == SymbolArrayView{symbols}.hash());
        repr_ = reinterpret_cast<uintptr_t>(data);
    }

    template <class Alloc> KeySymbolArray(Alloc &alloc, Symbol name, SymbolSpan symbols, bool referenced) {
        static_assert(alignof(Symbol) <= alignof(uint64_t));
        size_t n = symbols.size() + 1;
        auto *data = SymbolArray::alloc(alloc, n, referenced);
        // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
        *data->data() = name;
        std::ranges::copy(symbols, data->data() + 1);
        data->compute_hash(n);
        assert(data->hash() == (SymbolArrayView{name, symbols}.hash()));
        repr_ = reinterpret_cast<uintptr_t>(data);
    }

    template <class Alloc> void destroy(Alloc &alloc) const noexcept { repr().dealloc(alloc); }

    void unmark() const noexcept { repr_ |= mask_; }

    static auto to_repr(KeySymbolArray const &arr) -> uint64_t { return arr.repr_ & ~mask_; }

    [[nodiscard]] auto hash() const noexcept -> size_t { return repr().hash(); }
    [[maybe_unused]] friend auto operator==(KeySymbolArray const &a, KeySymbolArray const &b) -> bool {
        if (a.marked() || b.marked()) {
            auto sa = a.repr().span();
            auto sb = b.repr().span();
            return std::ranges::equal(sa, sb);
        }
        return KeySymbolArray::to_repr(a) == KeySymbolArray::to_repr(b);
    }
    //! Compare a key with a view by content.
    friend auto operator==(KeySymbolArray const &a, SymbolArrayView const &b) -> bool {
        return b.matches(a.repr().span());
    }

  private:
    explicit KeySymbolArray(uint64_t repr) : repr_{repr} {}
    [[nodiscard]] auto repr() const noexcept -> SymbolArray & {
        return *reinterpret_cast<SymbolArray *>(to_repr(*this));
    }
    [[nodiscard]] auto marked() const noexcept -> bool { return (repr_ & mask_) == 0; }

    static constexpr uint64_t mask_ = 1U;
    uint64_t mutable repr_ = 0U;
};

using CharArray = RefCounted<char>;
static_assert(CharArray::hash_offset() == SymbolRep::HASH_OFFSET);

//! A view of a string to look up keys without constructing them.
class CharArrayView {
  public:
    //! Construct a view of the given string.
    explicit CharArrayView(std::string_view str) : str_{str}, hash_{std::hash<std::string_view>{}(str)} {}

    //! Get the hash of the view.
    [[nodiscard]] auto hash() const noexcept -> size_t { return hash_; }

    //! Get the viewed string.
    [[nodiscard]] auto str() const noexcept -> std::string_view { return str_; }

  private:
    std::string_view str_;
    size_t hash_;
};

class KeyCharArray {
  public:
    KeyCharArray() = default;

    template <class Alloc> KeyCharArray(Alloc &alloc, std::string_view str, bool referenced) {
        static_assert(alignof(char) <= alignof(uint64_t));
        size_t n = str.size();
        auto *repr = CharArray::alloc(alloc, n, referenced);
        // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
        std::copy(str.begin(), str.end(), repr->data());
        std::fill_n(repr->data() + n, 1, '\0');
        repr->compute_hash(n);
        repr_ = reinterpret_cast<uintptr_t>(repr);
    }

    template <class Alloc> void destroy(Alloc &alloc) const noexcept { repr().dealloc(alloc); }

    void unmark() const noexcept { repr_ |= mask_; }
    static auto to_repr(KeyCharArray const &arr) -> uint64_t { return arr.repr_ & ~mask_; }

    [[nodiscard]] auto hash() const noexcept -> size_t { return repr().hash(); }
    [[maybe_unused]] friend auto operator==(KeyCharArray const &a, KeyCharArray const &b) -> bool {
        if (a.marked() || b.marked()) {
            return a.repr().view() == b.repr().view();
        }
        return KeyCharArray::to_repr(a) == KeyCharArray::to_repr(b);
    }
    //! Compare a key with a view by content.
    friend auto operator==(KeyCharArray const &a, CharArrayView const &b) -> bool { return a.repr().view() == b.str(); }

  private:
    explicit KeyCharArray(uint64_t repr) : repr_{repr} {}
    [[nodiscard]] auto repr() const noexcept -> CharArray & { return *reinterpret_cast<CharArray *>(to_repr(*this)); }
    [[nodiscard]] auto marked() const noexcept -> bool { return (repr_ & mask_) == 0; }

    static constexpr uint64_t mask_ = 1U;
    uint64_t mutable repr_ = 0;
};

template <class Allocator> class DefaultSymbolStore : public SymbolStore {
  public:
    DefaultSymbolStore() = default;
    DefaultSymbolStore(DefaultSymbolStore &&) noexcept = delete;
    ~DefaultSymbolStore() noexcept override { clear(); }

    [[nodiscard]] auto do_num(Number num, bool referenced) -> Symbol override {
        auto [jt, ins] = numbers_.insert(std::move(num));
        if (ins) {
            created_();
        }
        auto ret = Symbol::from_rep(Number::to_repr(*jt));
        // NOTE: the reference must be acquired while the store is locked
        if (referenced) {
            ret.acquire();
        }
        return ret;
    }

    [[nodiscard]] auto do_fun(String name, SymbolSpan args, bool sign, bool referenced) -> Symbol override {
        auto name_sym = SymbolStore::str_ref(name);
        auto [jt, ins] = insert_(tuples_, SymbolArrayView{name_sym, args}, name_sym, args, referenced);
        auto ret = Symbol::from_rep(KeySymbolArray::to_repr(*jt) | (sign ? REP_SIGNED_FUN : REP_FUN));
        if (!ins && referenced) {
            ret.acquire();
        }
        return ret;
    }

    [[nodiscard]] auto do_tup(SymbolSpan args, bool referenced) -> Symbol override {
        // Almost the same as for function except that the name does not have to be stored separately.
        auto [jt, ins] = insert_(tuples_, SymbolArrayView{args}, args, referenced);
        auto ret = Symbol::from_rep(KeySymbolArray::to_repr(*jt) | REP_TUP);
        if (!ins && referenced) {
            ret.acquire();
        }
        return ret;
    }

    [[nodiscard]] auto do_fun_find(String name, SymbolSpan args, bool sign) -> std::optional<Symbol> override {
        if (auto jt = find_(tuples_, SymbolArrayView{SymbolStore::str_ref(name), args}); jt != tuples_.end()) {
            return Symbol::from_rep(KeySymbolArray::to_repr(*jt) | (sign ? REP_SIGNED_FUN : REP_FUN));
        }
        return std::nullopt;
    }

    [[nodiscard]] auto do_tup_find(SymbolSpan args) -> std::optional<Symbol> override {
        if (auto jt = find_(tuples_, SymbolArrayView{args}); jt != tuples_.end()) {
            return Symbol::from_rep(KeySymbolArray::to_repr(*jt) | REP_TUP);
        }
        return std::nullopt;
    }

    [[nodiscard]] auto do_string(std::string_view str, bool referenced) -> String override {
        assert(!str.empty());
        auto [it, ins] = insert_(strings_, CharArrayView{str}, str, referenced);
        auto ret = String::from_rep(KeyCharArray::to_repr(*it));
        if (!ins && referenced) {
            ret.acquire();
        }
        return ret;
    }

    [[nodiscard]] auto do_static_string(std::string_view str) -> String override {
        if (str.empty()) {
            return String{};
        }
        // NOTE: static strings are not reference counted by the store but
        // excluded from garbage collection until the store is cleared
        auto ret = do_string(str, false);
        static_strings_.emplace(ret);
        return ret;
    }

    void clear() {
        numbers_ = NumberSet{};
        static_strings_ = StaticStringSet{};
        if constexpr (requires { alloc_.release(); }) {
            strings_ = StringSet{};
            tuples_ = TupleSet{};
            alloc_.release();
        } else {
            clear_(strings_);
            clear_(tuples_);
        }
    }

    void do_gc_block() override { ++blocked_; }

    void do_gc_unblock() noexcept override {
        assert(blocked_ > 0);
        if (--blocked_ == 0 && requested_) {
            serve();
        }
    }

    void do_gc_yield() override {
        // NOTE: in the single-threaded case, all blocks belong to the caller
        if ((stress || requested_) && blocked_ == 1) {
            serve();
        }
    }

    auto do_gc(bool shutdown, bool request) -> std::optional<GCStats> override {
        if (blocked_ > 0) {
            requested_ = requested_ || request;
            return std::nullopt;
        }
        return collect(shutdown);
    }

    //! Serve a collection request at a point where it is safe.
    //!
    //! Requests are advisory: if the collection fails, the exception is
    //! dropped and so is the request. The failed collection keeps all
    //! symbols.
    void serve() noexcept {
        try {
            std::ignore = collect(false);
        } catch (...) { // NOLINT(bugprone-empty-catch)
        }
    }

    void do_gc_configure(double factor, size_t minimum) override {
        if (!(factor >= 0) || std::isinf(factor)) {
            throw std::invalid_argument{"garbage collection factor must be finite and non-negative"};
        }
        factor_ = factor;
        minimum_ = minimum;
        rearm_();
    }

    //! Check whether a collection has been requested.
    [[nodiscard]] auto requested() const -> bool { return requested_; }

    void do_gc_add_owner(SymbolOwner const &owner) override { owners_.emplace(&owner); }

    void do_gc_del_owner(SymbolOwner const &owner) noexcept override { owners_.erase(&owner); }

    static constexpr auto tuple_ref = [](auto const &key) -> std::atomic_size_t & {
        return SymbolArray::from_repr(KeySymbolArray::to_repr(key)).ref_count();
    };
    static constexpr auto string_ref = [](auto const &key) -> std::atomic_size_t & {
        return CharArray::from_repr(KeyCharArray::to_repr(key)).ref_count();
    };
    static constexpr auto number_ref = [](auto const &key) -> std::atomic_size_t & {
        return bigint_refcount(Number::to_repr(key));
    };

    void clear_dec_() {
        auto clear = [](auto const &set, auto &&ref_fn) -> bool {
            for (auto const &key : set) {
                clear_ref(ref_fn(key));
            }
            return false;
        };
        clear(tuples_, tuple_ref) || clear(strings_, string_ref) || clear(numbers_, number_ref);
    }

    [[nodiscard]] auto held_() const -> bool {
        auto check = [](auto const &set, auto &&ref_fn) -> bool {
            return std::ranges::any_of(set, [&ref_fn](auto const &key) { return !free_ref(ref_fn(key)); });
        };
        return check(tuples_, tuple_ref) || check(strings_, string_ref) || check(numbers_, number_ref);
    }

    //! Run a collection independent of any blocks.
    //!
    //! If the collection fails, all symbols are kept and no marks are left
    //! behind.
    auto collect(bool shutdown) -> GCStats {
#ifdef DEBUG_GC
        printf("performing gc\n");
#endif
        requested_ = false;
        // clear decremented bits
        clear_dec_();
        // try to avoid mark and sweep on shutdown
        if (shutdown && owners_.empty() && !held_()) {
            auto collected = size_();
            clear();
            rearm_();
            return {0, 0, collected};
        }
        try {
            mark_();
        } catch (...) {
            // NOTE: marks left behind would make the next collection skip the
            // children of marked tuples; rearming avoids requesting further
            // collections that are likely to fail again
            unmark_();
            rearm_();
            throw;
        }
        return sweep_();
    }

  private:
    //! Mark all symbols that have to be kept.
    void mark_() {
        SymbolCollector collector;
        // mark referenced tuples
        for (auto const &key : tuples_) {
            if (auto &arr = SymbolArray::from_repr(KeySymbolArray::to_repr(key)); mark_ref(arr.ref_count(), true)) {
                // recursively mark children
                for (auto const &sym : arr.span()) {
                    collector.mark(sym);
                }
            }
        }
        // mark referenced strings
        for (auto const &key : strings_) {
            mark_ref(CharArray::from_repr(KeyCharArray::to_repr(key)).ref_count(), true);
        }
        // mark numbers
        for (auto const &key : numbers_) {
            mark_ref(bigint_refcount(Number::to_repr(key)), true);
        }
        // mark symbols held by owners
        for (auto const *owner : owners_) {
            owner->mark(collector);
        }
    }

    //! Remove all marks.
    void unmark_() noexcept {
        for (auto const &key : tuples_) {
            unmark_ref(tuple_ref(key));
        }
        for (auto const &key : strings_) {
            unmark_ref(string_ref(key));
        }
        for (auto const &key : numbers_) {
            unmark_ref(number_ref(key));
        }
    }

    //! Delete all unmarked symbols and remove the marks.
    auto sweep_() noexcept -> GCStats {
        // mark static strings, which are kept until the store is cleared but
        // only count as kept if they are referenced
        auto pinned = size_t{0};
        for (auto const &str : static_strings_) {
            if (mark_ref(CharArray::from_repr(String::to_rep(str)).ref_count())) {
                ++pinned;
            }
        }
        auto kept = size_t{0};
        auto collected = size_t{0};
        // destroy tuples
        for (auto it = tuples_.begin(); it != tuples_.end();) {
            if (unmark_ref(SymbolArray::from_repr(KeySymbolArray::to_repr(*it)).ref_count())) {
#ifdef DEBUG_GC
                printf("  keep tuple\n");
#endif
                ++kept;
                ++it;
            } else {
                ++collected;
                auto x = it.key();
                // NOTE: erase won't throw
                it = tuples_.erase(it);
                x.destroy(alloc_);
            }
        }
        // destroy strings
        for (auto it = strings_.begin(); it != strings_.end();) {
            if (unmark_ref(CharArray::from_repr(KeyCharArray::to_repr(*it)).ref_count())) {
#ifdef DEBUG_GC
                printf("  keep string: %s\n", CharArray::from_repr(KeyCharArray::to_repr(*it)).data());
#endif
                ++kept;
                ++it;
            } else {
#ifdef DEBUG_GC
                printf("  delete string: %s\n", CharArray::from_repr(KeyCharArray::to_repr(*it)).data());
#endif
                ++collected;
                auto x = it.key();
                // NOTE: erase won't throw
                it = strings_.erase(it);
                x.destroy(alloc_);
            }
        }
        // destroy numbers
        for (auto it = numbers_.begin(); it != numbers_.end();) {
            if (unmark_ref(bigint_refcount(Number::to_repr(*it)))) {
#ifdef DEBUG_GC
                printf("  keep number\n");
#endif
                ++kept;
                ++it;
            } else {
                ++collected;
                it = numbers_.erase(it);
            }
        }
#ifdef DEBUG_GC
        printf("  owners:    %zu\n", owners_.size());
        printf("  kept:      %zu\n", kept);
        printf("  collected: %zu\n", collected);
#endif
        rearm_();
        return {owners_.size(), kept - pinned, collected};
    }

    //! The number of symbols in the store.
    [[nodiscard]] auto size_() const -> size_t { return tuples_.size() + strings_.size() + numbers_.size(); }

    //! Count a newly created symbol and request a collection once the
    //! threshold for automatic collection is reached.
    void created_() noexcept {
        if (++created_count_ >= threshold_) {
            requested_ = true;
        }
    }

    //! Reset the threshold for automatic collection relative to the symbols
    //! in the store.
    void rearm_() noexcept {
        created_count_ = 0;
        threshold_ = std::numeric_limits<size_t>::max();
        if (factor_ > 0) {
            auto scaled = factor_ * static_cast<double>(size_());
            // NOTE: conversion of too large doubles is undefined
            if (scaled < static_cast<double>(threshold_)) {
                threshold_ = std::max(minimum_, static_cast<size_t>(scaled));
            }
        }
    }

    //! Hash owners by address.
    struct OwnerHash {
        auto operator()(SymbolOwner const *owner) const -> size_t {
            return Util::hash_mix(std::hash<SymbolOwner const *>{}(owner));
        }
    };
    using NumberSet = Util::unordered_set<Number>;
    using StringSet = Util::unordered_set<KeyCharArray>;
    using TupleSet = Util::unordered_set<KeySymbolArray>;
    using OwnerSet = Util::unordered_set<SymbolOwner const *, OwnerHash, std::equal_to<SymbolOwner const *>>;
    using StaticStringSet = Util::unordered_set<String>;

    //! Insert a value into the given table if it does not exist yet.
    //!
    //! The value is first looked up via the given view so that a key only
    //! has to be constructed if the value is not in the table yet.
    template <class T, class View, class... Args>
    auto insert_(T &table, View const &view, Args &&...args) -> std::pair<typename T::iterator, bool> {
        if (auto it = table.find(view, view.hash()); it != table.end()) {
            return {it, false};
        }
        typename T::value_type arr(alloc_, std::forward<Args>(args)...);
        try {
            auto [jt, ins] = table.emplace(arr);
            if (ins) {
                jt.key().unmark();
                created_();
            } else {
                arr.destroy(alloc_);
            }
            return {jt, ins};
        } catch (...) {
            arr.destroy(alloc_);
            throw;
        }
    }

    //! Find a value in the given table without inserting it.
    template <class T, class View> auto find_(T &table, View const &view) -> T::iterator {
        return table.find(view, view.hash());
    }

    template <class T> void clear_(T &table) noexcept {
        for (auto const &arr : table) {
            arr.destroy(alloc_);
        }
        table.clear();
    }

    Allocator alloc_;
    NumberSet numbers_;
    StringSet strings_;
    TupleSet tuples_;
    OwnerSet owners_;
    StaticStringSet static_strings_;
    size_t blocked_ = 0;
    //! Whether a collection has been requested while blocks were held.
    bool requested_ = false;
    //! The factor for automatic collection (zero if disabled).
    double factor_ = 0;
    //! The minimum number of symbols created before an automatic collection.
    size_t minimum_ = 0;
    //! The number of symbols created since the last collection.
    size_t created_count_ = 0;
    //! The number of created symbols triggering an automatic collection.
    size_t threshold_ = std::numeric_limits<size_t>::max();
};

//! Simple thread-safe symbol store.
//!
//! No thread ever waits for another one except for the mutex, which is never
//! held while waiting or calling back into user code. Garbage collections
//! requested while blocks are held are run by the first thread that reaches a
//! point where this is safe: when the last block is released or when the only
//! blocking thread yields.
//!
//! More fine-grained locking is possible and also a shared lock is interesting.
template <class Alloc> class SharedSymbolStore : public SymbolStore {
  public:
    [[nodiscard]] auto do_num(Number num, bool referenced) -> Symbol override {
        std::unique_lock ulock{mutex_};
        return forward_(store_.do_num(std::move(num), referenced));
    }

    [[nodiscard]] auto do_fun(String name, SymbolSpan args, bool sign, bool referenced) -> Symbol override {
        std::unique_lock ulock{mutex_};
        return forward_(store_.do_fun(name, args, sign, referenced));
    }

    [[nodiscard]] auto do_tup(SymbolSpan args, bool referenced) -> Symbol override {
        std::unique_lock ulock{mutex_};
        return forward_(store_.do_tup(args, referenced));
    }

    [[nodiscard]] auto do_fun_find(String name, SymbolSpan args, bool sign) -> std::optional<Symbol> override {
        std::unique_lock ulock{mutex_};
        return store_.do_fun_find(name, args, sign);
    }

    [[nodiscard]] auto do_tup_find(SymbolSpan args) -> std::optional<Symbol> override {
        std::unique_lock ulock{mutex_};
        return store_.do_tup_find(args);
    }

    [[nodiscard]] auto do_string(std::string_view str, bool referenced) -> String override {
        assert(!str.empty());
        std::unique_lock ulock{mutex_};
        return forward_(store_.do_string(str, referenced));
    }

    [[nodiscard]] auto do_static_string(std::string_view str) -> String override {
        std::unique_lock ulock{mutex_};
        return forward_(store_.do_static_string(str));
    }

    void do_gc_block() override {
        std::unique_lock ulock{mutex_};
        auto &depth = depth_entry_();
        depth.first = this;
        ++depth.second;
        ++blocked_;
    }

    void do_gc_unblock() noexcept override {
        std::unique_lock ulock{mutex_};
        auto &depths = depths_();
        auto it = std::ranges::find(depths, this, &Depths::value_type::first);
        assert(blocked_ > 0 && it != depths.end() && it->second > 0);
        // NOTE: an entry with zero blocks is free to be reused; the check
        // only guards against unbalanced calls from the wrong thread
        if (it != depths.end() && --it->second == 0) {
            it->first = nullptr;
        }
        if (--blocked_ == 0 && requested_.load(std::memory_order_relaxed)) {
            serve_();
        }
    }

    void do_gc_yield() override {
        if (!stress && !requested_.load(std::memory_order_relaxed)) {
            return;
        }
        // NOTE: the depth is thread local and can be checked without locking;
        // a thread holding further blocks might still use floating symbols
        if (depth_() != 1) {
            return;
        }
        std::unique_lock ulock{mutex_};
        // NOTE: if other threads block, the request is left to them
        if (blocked_ == 1 && (stress || requested_.load(std::memory_order_relaxed))) {
            serve_();
        }
    }

    void do_gc_configure(double factor, size_t minimum) override {
        std::unique_lock ulock{mutex_};
        store_.gc_configure(factor, minimum);
    }

    void do_gc_add_owner(SymbolOwner const &owner) override {
        std::unique_lock ulock{mutex_};
        store_.gc_add_owner(owner);
    }

    void do_gc_del_owner(SymbolOwner const &owner) noexcept override {
        std::unique_lock ulock{mutex_};
        store_.gc_del_owner(owner);
    }

    auto do_gc(bool shutdown, bool request) -> std::optional<GCStats> override {
        std::unique_lock ulock{mutex_};
        if (blocked_ > 0) {
            if (request) {
                requested_.store(true, std::memory_order_relaxed);
            }
            return std::nullopt;
        }
        requested_.store(false, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order::seq_cst);
        return store_.collect(shutdown);
    }

    ~SharedSymbolStore() noexcept override {
        std::unique_lock ulock{mutex_};
        store_.clear();
    }

  private:
    //! The blocks held by a thread per store.
    //!
    //! A thread typically blocks a single store, so a few entries are kept
    //! inline to avoid allocating; entries are reused but never removed.
    using Depths = Util::small_vector<std::pair<SharedSymbolStore const *, size_t>, 4>;

    //! Get the blocks held by the calling thread on all stores.
    //!
    //! Only entries of stores with blocks are associated with their stores;
    //! the others hold null pointers and can be reused.
    static auto depths_() -> Depths & {
        thread_local Depths depths;
        return depths;
    }

    //! Forward a collection request of the wrapped store, which requests
    //! automatic collections, with the mutex locked.
    template <class T> auto forward_(T &&res) -> T {
        if (store_.requested()) {
            requested_.store(true, std::memory_order_relaxed);
        }
        return std::forward<T>(res);
    }

    //! Serve a collection request with the mutex locked.
    void serve_() noexcept {
        requested_.store(false, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order::seq_cst);
        store_.serve();
    }

    //! Get the number of blocks the calling thread holds on this store.
    [[nodiscard]] auto depth_() const -> size_t {
        auto &depths = depths_();
        auto it = std::ranges::find(depths, this, &Depths::value_type::first);
        return it != depths.end() ? it->second : 0;
    }

    //! Get the entry of this store, which is free if the calling thread holds
    //! no blocks.
    auto depth_entry_() -> Depths::value_type & {
        auto &depths = depths_();
        if (auto it = std::ranges::find(depths, this, &Depths::value_type::first); it != depths.end()) {
            return *it;
        }
        if (auto it = std::ranges::find(depths, nullptr, &Depths::value_type::first); it != depths.end()) {
            return *it;
        }
        depths.emplace_back(nullptr, 0);
        return depths.back();
    }

    std::mutex mutex_;
    DefaultSymbolStore<Alloc> store_;
    //! The number of blocks held by all threads.
    size_t blocked_ = 0;
    //! Whether a collection has been requested while blocks were held.
    //!
    //! The flag is only modified with the mutex locked but read without
    //! locking when yielding.
    std::atomic_bool requested_ = false;
};

auto default_symbol_store_() -> USymbolStore & {
    static USymbolStore store;
    return store;
}

} // namespace

// StringRef

auto String::c_str() const -> const char * {
    return rep_ != 0 ? CharArray::from_repr(rep_).data() : "";
}

auto String::view() const -> std::string_view {
    return rep_ != 0 ? CharArray::from_repr(rep_).view() : std::string_view{};
}

auto String::data() const -> char const * {
    return c_str();
}

auto String::empty() const -> bool {
    // NOTE: empty strings are never stored
    return rep_ == 0;
}

auto String::size() const -> size_t {
    return rep_ != 0 ? CharArray::from_repr(rep_).size() : 0;
}

auto String::starts_with(std::string_view prefix) const -> bool {
    return view().starts_with(prefix);
}

auto String::hash() const -> size_t {
    return rep_ != 0 ? CharArray::from_repr(rep_).hash() : 0;
}

auto operator<<(std::ostream &out, String const &str) -> std::ostream & {
    out << str.view();
    return out;
}

auto operator<<(Util::OutputBuffer &out, String const &str) -> Util::OutputBuffer & {
    out.append(str.view());
    return out;
}

void String::acquire_() const noexcept {
    if (rep_ != 0) {
        inc_ref(CharArray::from_repr(rep_).ref_count());
    }
}

void String::release_() const noexcept {
    if (rep_ != 0) {
        dec_ref(CharArray::from_repr(rep_).ref_count());
    }
}

// SymbolRef

void Symbol::acquire_() const noexcept {
    auto val = rep_ & ~TYPE_MASK;
    switch (rep_ & TYPE_MASK) {
        case REP_ID:
        case REP_SIGNED_ID:
        case REP_STR: {
            if (val != 0) {
                inc_ref(CharArray::from_repr(val).ref_count());
            }
            break;
        }
        case REP_SIGNED_FUN:
        case REP_FUN:
        case REP_TUP: {
            if (val != 0) {
                inc_ref(SymbolArray::from_repr(val).ref_count());
            }
            break;
        }
        case REP_BIGINT: {
            inc_ref(bigint_refcount(rep_));
            break;
        }
        default: {
            break;
        }
    }
}

void Symbol::release_() const noexcept {
    auto val = rep_ & ~TYPE_MASK;
    switch (rep_ & TYPE_MASK) {
        case REP_ID:
        case REP_SIGNED_ID:
        case REP_STR: {
            if (val != 0) {
                dec_ref(CharArray::from_repr(val).ref_count());
            }
            break;
        }
        case REP_SIGNED_FUN:
        case REP_FUN:
        case REP_TUP: {
            if (val != 0) {
                dec_ref(SymbolArray::from_repr(val).ref_count());
            }
            break;
        }
        case REP_BIGINT: {
            dec_ref(bigint_refcount(rep_));
            break;
        }
        default: {
            break;
        }
    }
}

auto Symbol::num() const noexcept -> Number const & {
    assert(type() == SymbolType::number);
    return *reinterpret_cast<Number const *>(this);
}

auto Symbol::str() const noexcept -> String {
    assert(type() == SymbolType::string);
    return String::from_rep(rep_ & ~TYPE_MASK);
}

auto Symbol::name() const noexcept -> String {
    assert(type() == SymbolType::function);
    switch (rep_ & TYPE_MASK) {
        case REP_ID:
        case REP_SIGNED_ID: {
            return String::from_rep(rep_ & ~TYPE_MASK);
        }
        default: {
            return SymbolArray::from_repr(rep_ & ~TYPE_MASK).head().str();
        }
    }
}

auto Symbol::args() const noexcept -> SymbolSpan {
    switch (rep_ & TYPE_MASK) {
        case REP_SIGNED_ID:
        case REP_ID: {
            return SymbolSpan{};
        }
        case REP_SIGNED_FUN:
        case REP_FUN: {
            return SymbolArray::from_repr(rep_ & ~TYPE_MASK).tail();
        }
        default: {
            assert((rep_ & TYPE_MASK) == REP_TUP);
            auto ptr = rep_ & ~TYPE_MASK;
            return ptr != 0 ? SymbolArray::from_repr(ptr).span() : SymbolSpan{};
        }
    }
}

auto Symbol::has_classical_sign() const -> bool {
    switch (rep_ & TYPE_MASK) {
        case REP_SIGNED_ID:
        case REP_SIGNED_FUN: {
            return true;
        }
        default: {
            return false;
        }
    }
}

auto Symbol::has_sign() const -> bool {
    switch (rep_ & TYPE_MASK) {
        case REP_NUM_OR_CONSTANT: {
            if ((rep_ & EXT_TYPE_MASK) == EXT_REP_NUM) {
                return static_cast<int>(rep_ >> 32) < 0;
            }
            return false;
        }
        case REP_SIGNED_ID:
        case REP_SIGNED_FUN: {
            return true;
        }
        case REP_BIGINT: {
            return num() < 0;
        }
        default: {
            return false;
        }
    }
}

auto Symbol::signature() const -> std::optional<std::tuple<String, size_t, bool>> {
    auto s = false;
    switch (rep_ & TYPE_MASK) {
        case REP_SIGNED_ID: {
            s = true;
            [[fallthrough]];
        }
        case REP_ID: {
            auto n = String::from_rep(rep_ & ~TYPE_MASK);
            return std::tuple{n, 0, s};
        }
        case REP_SIGNED_FUN: {
            s = true;
            [[fallthrough]];
        }
        case REP_FUN: {
            auto &a = SymbolArray::from_repr(rep_ & ~TYPE_MASK);
            return std::tuple{a.head().str(), a.size() - 1, s};
        }
        default: {
            return std::nullopt;
        }
    }
}

auto Symbol::flip_classical_sign() const -> std::optional<Symbol> {
    switch (rep_ & TYPE_MASK) {
        case REP_SIGNED_ID: {
            return Symbol{(rep_ & ~TYPE_MASK) | REP_ID};
        }
        case REP_SIGNED_FUN: {
            return Symbol{(rep_ & ~TYPE_MASK) | REP_FUN};
        }
        case REP_ID: {
            return Symbol{(rep_ & ~TYPE_MASK) | REP_SIGNED_ID};
        }
        case REP_FUN: {
            return Symbol{(rep_ & ~TYPE_MASK) | REP_SIGNED_FUN};
        }
        default: {
            return std::nullopt;
        }
    }
}

namespace {

template <class T> void output_symbol(T &out, Symbol const &sym) {
    switch (sym.type()) {
        case SymbolType::inf: {
            out << "#inf";
            break;
        }
        case SymbolType::sup: {
            out << "#sup";
            break;
        }
        case SymbolType::number: {
            out << sym.num();
            break;
        }
        case SymbolType::string: {
            out << Util::p_quoted(sym.str().view());
            break;
        }
        case SymbolType::tuple: {
            auto args = sym.args();
            out << "(" << Util::p_range(args, ",") << (args.size() == 1 ? ",)" : ")");
            break;
        }
        case SymbolType::function: {
            auto args = sym.args();
            if (sym.has_classical_sign()) {
                out << "-";
            }
            out << sym.name();
            if (args.empty()) {
                out << Util::p_range(args, ",");
            } else {
                out << "(" << Util::p_range(args, ",") << ")";
            }
            break;
        }
    }
}

} // namespace

auto operator<<(std::ostream &out, Symbol const &sym) -> std::ostream & {
    output_symbol(out, sym);
    return out;
}

auto operator<<(Util::OutputBuffer &out, Symbol const &sym) -> Util::OutputBuffer & {
    output_symbol(out, sym);
    return out;
}

// Symbol

void SymbolCollector::mark(Symbol const &sym) {
    stack_.emplace_back(sym);
    while (!stack_.empty()) {
        auto rep = Symbol::to_rep(stack_.back());
        stack_.pop_back();
        auto typ = rep & TYPE_MASK;
        auto val = rep & ~TYPE_MASK;
        switch (typ) {
            case REP_TUP:
            case REP_SIGNED_FUN:
            case REP_FUN: {
                if (val != 0) {
                    if (auto &arr = SymbolArray::from_repr(val); mark_ref(arr.ref_count())) {
                        for (auto const &arg : arr.span()) {
                            stack_.emplace_back(arg);
                        }
                    }
                }
                break;
            }
            case REP_ID:
            case REP_SIGNED_ID:
            case REP_STR: {
                if (val != 0) {
                    mark_ref(CharArray::from_repr(val).ref_count());
                }
                break;
            }
            case REP_BIGINT: {
                mark_ref(bigint_refcount(rep));
                break;
            }
            default: {
                break;
            }
        }
    }
}

void SymbolCollector::mark(String const &str) {
    static_cast<void>(this);
    if (auto rep = String::to_rep(str); rep != 0) {
        mark_ref(CharArray::from_repr(rep).ref_count());
    }
}

// SymbolStore

auto SymbolStore::static_string(std::string_view str) -> StaticString {
    return StaticString{do_static_string(str)};
}

auto SymbolStore::string(std::string_view str) -> SharedString {
    if (str.empty()) {
        return {};
    }
    return SharedString{do_string(str, true), false};
}

auto SymbolStore::sup() noexcept -> Symbol {
    return Symbol::from_rep(EXT_REP_SUP);
}

auto SymbolStore::inf() noexcept -> Symbol {
    return Symbol::from_rep(EXT_REP_INF);
}

auto SymbolStore::str(String str) noexcept -> SharedSymbol {
    return SymbolStore::str(SharedString{str});
}

auto SymbolStore::str(SharedString str) noexcept -> SharedSymbol {
    return SharedSymbol::from_rep(SharedString::to_rep(std::move(str)) | REP_STR);
}

auto SymbolStore::num(Number num) noexcept -> SharedSymbol {
    if (auto res = num.as_int(); res) {
        return SharedSymbol{Symbol::from_rep(Number::to_repr(num)), false};
    }
    return SharedSymbol{do_num(std::move(num), true), false};
}

auto SymbolStore::num(int32_t num) noexcept -> SharedSymbol {
    return SharedSymbol{Symbol::from_rep(Number::to_repr(Number(num))), false};
}

auto SymbolStore::tup(SharedSymbolSpan args) -> SharedSymbol {
    return tup(SymbolSpan{reinterpret_cast<Symbol const *>(args.data()), args.size()});
}

auto SymbolStore::tup(SymbolSpan args) -> SharedSymbol {
    if (args.empty()) {
        return SharedSymbol{Symbol::from_rep(REP_TUP), false};
    }
    return SharedSymbol{do_tup(args, true), false};
}

auto SymbolStore::fun(SharedString const &name, SharedSymbolSpan args, bool sign) -> SharedSymbol {
    return fun(*name, SymbolSpan{reinterpret_cast<Symbol const *>(args.data()), args.size()}, sign);
}

auto SymbolStore::fun(String name, SymbolSpan args, bool sign) -> SharedSymbol {
    // The string is passed by const ref here. In principle, an acquire could
    // be avoided providing an overload by value. I don't think it's worth to
    // clutter the interface, though.
    if (args.empty()) {
        auto rep = (sign ? REP_SIGNED_ID : REP_ID) | String::to_rep(name);
        return SharedSymbol{Symbol::from_rep(rep), true};
    }
    return SharedSymbol{do_fun(name, args, sign, true), false};
}

auto SymbolStore::str_ref(String str) noexcept -> Symbol {
    return Symbol::from_rep(String::to_rep(str) | REP_STR);
}

auto SymbolStore::num_ref(Number num) noexcept -> Symbol {
    if (auto res = num.as_int(); res) {
        return Symbol::from_rep(Number::to_repr(num));
    }
    return do_num(std::move(num), false);
}

auto SymbolStore::tup_ref(SymbolSpan args) -> Symbol {
    if (args.empty()) {
        return Symbol::from_rep(REP_TUP);
    }
    return do_tup(args, false);
}

auto SymbolStore::fun_ref(String name, SymbolSpan args, bool sign) -> Symbol {
    if (args.empty()) {
        auto rep = (sign ? REP_SIGNED_ID : REP_ID) | String::to_rep(name);
        return Symbol::from_rep(rep);
    }
    return do_fun(name, args, sign, false);
}

auto SymbolStore::tup_find(SymbolSpan args) -> std::optional<Symbol> {
    if (args.empty()) {
        return Symbol::from_rep(REP_TUP);
    }
    return do_tup_find(args);
}

auto SymbolStore::fun_find(String name, SymbolSpan args, bool sign) -> std::optional<Symbol> {
    if (args.empty()) {
        return fun_ref(name, args, sign);
    }
    return do_fun_find(name, args, sign);
}

auto SymbolStore::string_ref(std::string_view str) -> String {
    if (str.empty()) {
        return {};
    }
    return do_string(str, false);
}

void init_default_symbol_store(USymbolStore store) {
    auto &default_store = default_symbol_store_();
    if (default_store.get() != nullptr) {
        throw std::runtime_error("the default symbol store can be set only once");
    }
    default_store = std::move(store);
}

auto default_symbol_store() -> SymbolStore & {
    auto &default_store = default_symbol_store_();
    if (default_store.get() == nullptr) {
        default_store = std::make_unique<DefaultSymbolStore<SlottedAlloc>>();
    }
    return *default_store;
}

auto make_symbol_store(bool slotted, bool shared) -> USymbolStore {
#ifdef CLINGO_GC_STRESS
    // NOTE: freed symbols must not be reused right away so that sanitizers
    // detect accesses to collected symbols
    slotted = false;
#endif
    if (shared) {
        if (slotted) {
            return std::make_unique<SharedSymbolStore<SlottedAlloc>>();
        }
        return std::make_unique<SharedSymbolStore<SimpleAlloc>>();
    }
    if (slotted) {
        return std::make_unique<DefaultSymbolStore<SlottedAlloc>>();
    }
    return std::make_unique<DefaultSymbolStore<SimpleAlloc>>();
}

auto NameGen::new_name() -> String {
    while (true) {
        auto [it, res] = names_.emplace(store_.string(prefix_ + std::to_string(num_)));
        ++num_;
        if (res) {
            return *it.key();
        }
    }
}

auto compare(Number const &a, Symbol const &b) -> int {
    return compare(reinterpret_cast<Symbol const &>(a), b);
}

auto compare(Symbol const &a, Number const &b) -> int {
    return compare(a, reinterpret_cast<Symbol const &>(b));
}

auto compare(Symbol const &a, Symbol const &b) -> int {
    if (a == b) {
        return 0;
    }
    // NOTE: The order follows clingo 5:
    //
    //   #inf < numbers < constants < strings < tuples and functions < #sup
    //
    // Constants, tuples, and functions are compared by their classical sign
    // (positive first), arity, name (tuples have the empty name), and
    // arguments. The empty tuple is a constant with the empty name.
    enum class Class : uint8_t { inf, number, constant, string, compound, sup };
    auto classify = [](Symbol const &x) -> Class {
        switch (x.rep_ & TYPE_MASK) {
            case REP_NUM_OR_CONSTANT: {
                switch (x.rep_ & EXT_TYPE_MASK) {
                    case EXT_REP_NUM: {
                        return Class::number;
                    }
                    case EXT_REP_INF: {
                        return Class::inf;
                    }
                    default: {
                        return Class::sup;
                    }
                }
            }
            case REP_BIGINT: {
                return Class::number;
            }
            case REP_STR: {
                return Class::string;
            }
            case REP_ID:
            case REP_SIGNED_ID: {
                return Class::constant;
            }
            case REP_TUP: {
                return (x.rep_ & ~TYPE_MASK) == 0 ? Class::constant : Class::compound;
            }
            default: {
                return Class::compound;
            }
        }
    };
    auto class_a = classify(a);
    auto class_b = classify(b);
    if (class_a != class_b) {
        return class_a < class_b ? -1 : 1;
    }
    switch (class_a) {
        case Class::number: {
            return compare(a.num(), b.num());
        }
        case Class::string: {
            // NOTE: strings are compared by their views because they might contain null characters
            return a.str().view().compare(b.str().view());
        }
        case Class::constant:
        case Class::compound: {
            if (auto sign_a = a.has_classical_sign(), sign_b = b.has_classical_sign(); sign_a != sign_b) {
                return sign_a ? 1 : -1;
            }
            auto args_a = a.args();
            auto args_b = b.args();
            if (args_a.size() != args_b.size()) {
                return args_a.size() < args_b.size() ? -1 : 1;
            }
            auto name = [](Symbol const &x) {
                return x.type() == SymbolType::function ? x.name().view() : std::string_view{};
            };
            if (auto cmp = name(a).compare(name(b)); cmp != 0) {
                return cmp;
            }
            for (auto it = args_a.begin(), jt = args_b.begin(), ie = args_a.end(); it != ie; ++it, ++jt) {
                if (auto cmp = compare(*it, *jt); cmp != 0) {
                    return cmp;
                }
            }
            return 0;
        }
        case Class::inf:
        case Class::sup: {
            return 0;
        }
    }
    Util::unreachable();
}

} // namespace CppClingo

// NOLINTEND(readability-magic-numbers,modernize-avoid-c-arrays,cppcoreguidelines-pro-bounds-pointer-arithmetic,cppcoreguidelines-pro-type-reinterpret-cast,cppcoreguidelines-pro-bounds-constant-array-index,performance-no-int-to-ptr)
