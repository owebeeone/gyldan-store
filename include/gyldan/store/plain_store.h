#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <utility>
#include <vector>
#include <gyldan/store/detail/directory.h>
#include <gyldan/store/reference.h>

namespace gyldan::store {
// Replaceable host-memory collaborator. Logical placement is independent of
// the address returned by this policy. Deallocate must not throw.
struct HostMemory {
    static std::byte *allocate(base::ByteCount size, base::Alignment alignment) {
        return static_cast<std::byte *>(
            ::operator new(static_cast<std::size_t>(base::NumberAccess::raw(size)),
                           std::align_val_t(base::NumberAccess::raw(alignment))));
    }

    static void deallocate(std::byte *address, base::ByteCount,
                           base::Alignment alignment) noexcept {
        ::operator delete(address, std::align_val_t(base::NumberAccess::raw(alignment)));
    }
};

enum class Operation { read, create, copy, write, repeated_write, remove, absent, assign, refused };
enum class TraceCompleteness { complete, truncated };

struct CallRecord {
    Operation operation;
    ObjectType type;
    TransactionNumber transaction;
};

struct CallTrace {
    std::vector<CallRecord> records;
    TraceCompleteness completeness;
};

struct AllocationImage {
    ObjectType type;
    base::ByteOffset position;
    std::vector<std::byte> bytes;
    friend bool operator==(const AllocationImage &, const AllocationImage &) = default;
};

using CanonicalImage = std::vector<AllocationImage>;

namespace detail {
enum class Life { open, published, abandoned };
enum class Kind { copied, fixed };

struct AtomicCounters {
    std::atomic<std::uint64_t> reads{}, write_requests{}, first_copies{}, repeated_writes{},
        creation_attempts{}, creations{}, removal_requests{}, removals{}, assignments{};

    Counters snapshot() const noexcept {
        return {OperationCount::of(reads.load(std::memory_order_relaxed)),
                OperationCount::of(write_requests.load(std::memory_order_relaxed)),
                OperationCount::of(first_copies.load(std::memory_order_relaxed)),
                OperationCount::of(repeated_writes.load(std::memory_order_relaxed)),
                OperationCount::of(creation_attempts.load(std::memory_order_relaxed)),
                OperationCount::of(creations.load(std::memory_order_relaxed)),
                OperationCount::of(removal_requests.load(std::memory_order_relaxed)),
                OperationCount::of(removals.load(std::memory_order_relaxed)),
                OperationCount::of(assignments.load(std::memory_order_relaxed))};
    }
};

struct Block {
    std::byte *bytes = nullptr;
    base::ByteCount size = base::ByteCount::zero();
    base::Alignment alignment = base::Alignment::word();
    base::ByteOffset position = base::ByteOffset::zero();
    State *owner = nullptr;
    ObjectType type = ObjectType::none();
    AtomicCounters *counters = nullptr;
    std::uint64_t identity = 0;
    Kind kind = Kind::fixed;
    bool initializing = true;
    bool valid = false;
};

struct State {
    std::atomic<Life> life{Life::open};
    TransactionNumber number = TransactionNumber::initial();
    std::vector<Block *> objects{nullptr};
    std::uint64_t fixed_limit = 0;
    std::uint64_t cursor = 0;
    bool preparing_allocation = false;
};

class AllocationPreparation {
  public:
    explicit AllocationPreparation(State &state) : state_(state) {
        if (state_.preparing_allocation) {
            throw InvalidTransaction(TransactionFault::allocation_in_progress);
        }
        state_.preparing_allocation = true;
    }

    AllocationPreparation(const AllocationPreparation &) = delete;
    AllocationPreparation &operator=(const AllocationPreparation &) = delete;

    ~AllocationPreparation() {
        state_.preparing_allocation = false;
    }

  private:
    State &state_;
};

template <class T> constexpr ObjectType type_of() noexcept {
    if constexpr (requires { T::store_type; }) {
        return T::store_type;
    } else {
        return ObjectType::none();
    }
}
} // namespace detail

// A deliberately simple in-memory provider. Snapshot roots are dense immutable
// directories; payloads and transaction epochs are retained until destruction.
// Production segment/object-table providers implement the same facade without
// depending on this test provider's private metadata.
template <Checking Policy, class Memory = HostMemory> class BasicStore {
    using Self = BasicStore;
    using Block = detail::Block;
    using State = detail::State;
    static constexpr std::uint64_t page_bytes = 4096;
    static constexpr unsigned page_shift = 12;
    static constexpr std::size_t trace_capacity = 4096;

    struct TraceEntry {
        CallRecord record{Operation::read, ObjectType::none(), TransactionNumber::initial()};
        std::atomic<bool> ready{false};
    };

    struct Diagnostics {
        std::map<ObjectType, detail::AtomicCounters> counts;
        std::array<TraceEntry, trace_capacity> trace{};
        std::atomic<std::size_t> used{0};
    };

    struct NoDiagnostics {};

    using DiagnosticState =
        std::conditional_t<Policy == Checking::checked, Diagnostics, NoDiagnostics>;

  public:
    static constexpr Checking checking = Policy;
    using byte_count = base::ByteCount;
    using byte_offset = base::ByteOffset;
    using alignment = base::Alignment;
    using transaction_number = TransactionNumber;
    using object_type = ObjectType;
    template <class T> using ref = Reference<T, Self, true>;
    template <class T> using fixed_ref = Reference<T, Self, false>;
    template <class T> using stored_ref = StoredReference<T, Self, true>;
    template <class T> using stored_fixed_ref = StoredReference<T, Self, false>;

    // A provider-owned runtime context. Generic leases do not name State,
    // Block, the dense directory, or any production segment implementation.
    class lease_context {
        friend class BasicStore;
        Self *owner_;
        State *state_;
        Block *block_;

        lease_context(Self *owner, State *state, Block *block) noexcept
            : owner_(owner), state_(state), block_(block) {}

      public:
        void validate() const {
            owner_->validate_lease(state_, block_);
        }

        template <class Value> void validate_assignment(const Value &value) const {
            owner_->validate_assignment(state_, value);
        }

        void assigned(const void *field) const noexcept {
            owner_->assigned(field);
        }
    };

    class published {
        friend class BasicStore;
        Self *owner_;
        State *state_;

        published(Self *owner, State *state) noexcept : owner_(owner), state_(state) {}

      public:
        using store_type = Self;

        Self &owner() const noexcept {
            return *owner_;
        }

        TransactionNumber number() const noexcept {
            return state_->number;
        }
    };

    class transaction {
        friend class BasicStore;
        Self *owner_;
        State *state_;

        transaction(Self *owner, State *state) noexcept : owner_(owner), state_(state) {}

      public:
        using store_type = Self;
        transaction(const transaction &) = delete;
        transaction &operator=(const transaction &) = delete;

        transaction(transaction &&source) noexcept
            : owner_(source.owner_), state_(std::exchange(source.state_, nullptr)) {}

        transaction &operator=(transaction &&source) noexcept {
            if (this != &source) {
                owner_->abandon_if_active(state_);
                owner_ = source.owner_;
                state_ = std::exchange(source.state_, nullptr);
            }
            return *this;
        }

        ~transaction() {
            owner_->abandon_if_active(state_);
        }

        Self &owner() const noexcept {
            return *owner_;
        }

        TransactionNumber number() const {
            owner_->check_open(state_);
            return state_->number;
        }
    };

    explicit BasicStore(AllocationLimits limits = AllocationLimits::host())
        : limits_(limits), diagnostics_(std::make_unique<DiagnosticState>()) {
        auto initial = std::make_unique<State>();
        initial->life = detail::Life::published;
        latest_.store(initial.get(), std::memory_order_relaxed);
        states_.push_back(std::move(initial));
    }

    BasicStore(const BasicStore &) = delete;
    BasicStore &operator=(const BasicStore &) = delete;

    ~BasicStore() {
        for (const auto &block : blocks_) {
            Memory::deallocate(block->bytes, block->size, base::Alignment::bytes(page_bytes));
        }
    }

    published latest() const noexcept {
        return {const_cast<Self *>(this), latest_.load(std::memory_order_acquire)};
    }

    transaction begin() {
        if (active_ != nullptr) {
            throw InvalidTransaction(TransactionFault::writer_active);
        }
        const State *previous = latest_.load(std::memory_order_acquire);
        auto candidate = std::make_unique<State>();
        candidate->number = previous->number.next();
        candidate->objects = previous->objects;
        candidate->fixed_limit = previous->fixed_limit;
        candidate->cursor = previous->cursor;
        states_.push_back(std::move(candidate));
        active_ = states_.back().get();
        return {this, active_};
    }

    published publish(transaction &&tx) {
        State *state = open(tx);
        state->life = detail::Life::published;
        latest_.store(state, std::memory_order_release);
        active_ = nullptr;
        tx.state_ = nullptr;
        return {this, state};
    }

    void abandon(transaction &&tx) {
        State *state = open(tx);
        abandon_if_active(state);
        tx.state_ = nullptr;
    }

    byte_count largest_object() const noexcept {
        return limits_.largest_object;
    }

    void fail_creation(CreationOrdinal ordinal)
        requires(Policy == Checking::checked)
    {
        failure_ = base::NumberAccess::raw(ordinal);
        attempts_ = 0;
    }

    void clear_failure() noexcept
        requires(Policy == Checking::checked)
    {
        failure_ = 0;
    }

    void set_no_room(Availability availability) noexcept
        requires(Policy == Checking::checked)
    {
        availability_ = availability;
    }

    void set_copy_placement(CopyPlacement placement) noexcept
        requires(Policy == Checking::checked)
    {
        placement_ = placement;
    }

    Counters counts(ObjectType type) const noexcept
        requires(Policy == Checking::checked)
    {
        const auto found = diagnostics_->counts.find(type);
        return found == diagnostics_->counts.end() ? Counters{} : found->second.snapshot();
    }

    CanonicalImage image() const
        requires(Policy == Checking::checked)
    {
        CanonicalImage result;
        for (const auto &block : blocks_) {
            if (block->valid && block->owner->life != detail::Life::abandoned) {
                const auto size = static_cast<std::size_t>(base::NumberAccess::raw(block->size));
                result.push_back(
                    {block->type, block->position, {block->bytes, block->bytes + size}});
            }
        }
        return result;
    }

    CallTrace trace() const
        requires(Policy == Checking::checked)
    {
        // Administration is quiescent: no simultaneous reader/writer calls.
        const auto used = diagnostics_->used.load(std::memory_order_relaxed);
        CallTrace result{
            {}, used > trace_capacity ? TraceCompleteness::truncated : TraceCompleteness::complete};
        for (std::size_t index = 0; index < std::min(used, trace_capacity); ++index) {
            const auto &entry = diagnostics_->trace[index];
            if (entry.ready.load(std::memory_order_acquire)) {
                result.records.push_back(entry.record);
            }
        }
        return result;
    }

  private:
    template <class, class, bool> friend class Reference;
    template <class, class, bool> friend class StoredReference;
    template <class, class> friend class WriteLease;
    template <class> friend class ByteWriteLease;
    template <class, class> friend class FieldSlot;
    template <class, class> friend class PreparedWrite;
    template <class SS, class Value, class View>
    friend ReadValue<SS, Value> read_held(const View &, const Held<SS, Value> &);

    AllocationLimits limits_;
    std::unique_ptr<DiagnosticState> diagnostics_;
    std::vector<std::unique_ptr<State>> states_;
    std::vector<std::unique_ptr<Block>> blocks_;
    detail::Directory<Block> fixed_;
    detail::Directory<Block> pages_;
    std::atomic<State *> latest_{nullptr};
    State *active_ = nullptr;
    std::uint64_t failure_ = 0;
    std::uint64_t attempts_ = 0;
    Availability availability_ = Availability::available;
    CopyPlacement placement_ = CopyPlacement::ordinary;

    static void check_open(State *state) {
        if (state == nullptr || state->life != detail::Life::open) {
            throw InvalidTransaction(TransactionFault::not_open);
        }
    }

    State *open(const transaction &tx) const {
        if (tx.owner_ != this) {
            throw InvalidTransaction(TransactionFault::wrong_store);
        }
        check_open(tx.state_);
        return tx.state_;
    }

    State *view_state(const transaction &tx) const {
        return open(tx);
    }

    State *view_state(const published &view) const {
        if (view.owner_ != this) {
            throw InvalidTransaction(TransactionFault::wrong_store);
        }
        return view.state_;
    }

    void abandon_if_active(State *state) noexcept {
        if (state != nullptr && state->life == detail::Life::open) {
            state->life = detail::Life::abandoned;
            active_ = nullptr;
        }
    }

    void record(Operation operation, const Block *block, const State *state) noexcept {
        if constexpr (Policy == Checking::checked) {
            const auto index = diagnostics_->used.fetch_add(1, std::memory_order_relaxed);
            if (index < trace_capacity) {
                auto &entry = diagnostics_->trace[index];
                entry.record = {operation, block == nullptr ? ObjectType::none() : block->type,
                                state->number};
                entry.ready.store(true, std::memory_order_release);
            }
        }
    }

    static void increment(std::atomic<std::uint64_t> *counter) noexcept {
        if constexpr (Policy == Checking::checked) {
            counter->fetch_add(1, std::memory_order_relaxed);
        }
    }

    template <class T, bool Copied> void check_reference(Reference<T, Self, Copied> ref) const {
        if constexpr (Policy == Checking::checked) {
            if (!ref.is_null() && ref.owner_ != this) {
                throw InvalidReference(ReferenceFault::wrong_transaction);
            }
            if (ref.origin_ != nullptr && ref.origin_->life == detail::Life::abandoned) {
                throw InvalidReference(ReferenceFault::no_object);
            }
        }
    }

    template <class T> static void check_type(const Block &block) {
        if constexpr (Policy == Checking::checked) {
            if (block.type != detail::type_of<T>()) {
                throw InvalidReference(ReferenceFault::other_type);
            }
            if (base::NumberAccess::raw(block.size) != sizeof(T)) {
                throw InvalidReference(ReferenceFault::other_size);
            }
            if (base::NumberAccess::raw(block.alignment) < alignof(T)) {
                throw InvalidReference(ReferenceFault::other_alignment);
            }
        }
    }

    template <class T, bool Copied>
    Block *resolve(Reference<T, Self, Copied> ref, State *state) const {
        check_reference(ref);
        if (ref.is_null()) {
            if constexpr (Copied) {
                throw InvalidReference(ReferenceFault::null_reference);
            } else {
                return nullptr;
            }
        }
        Block *block = nullptr;
        if constexpr (Copied) {
            if (ref.identity_ < state->objects.size()) {
                block = state->objects[static_cast<std::size_t>(ref.identity_)];
            }
        } else {
            if (ref.identity_ <= state->fixed_limit) {
                block = fixed_.find(ref.identity_);
            }
        }
        if (block == nullptr || !block->valid) {
            throw InvalidReference(ReferenceFault::no_object);
        }
        return block;
    }

    template <class T, bool Copied, class View>
    decltype(auto) read(Reference<T, Self, Copied> ref, const View &view) {
        State *state = view_state(view);
        Block *block = resolve(ref, state);
        if constexpr (!Copied) {
            if (block == nullptr) {
                return static_cast<const T *>(nullptr);
            }
        }
        check_type<T>(*block);
        if constexpr (Policy == Checking::checked) {
            increment(&block->counters->reads);
        }
        record(Operation::read, block, state);
        if constexpr (Copied) {
            return static_cast<const T &>(*reinterpret_cast<const T *>(block->bytes));
        } else {
            return reinterpret_cast<const T *>(block->bytes);
        }
    }

    template <class T, bool Copied>
    WriteLease<T, Self> write(Reference<T, Self, Copied> ref, transaction &tx) {
        State *state = open(tx);
        if (ref.is_null()) {
            throw InvalidReference(ReferenceFault::null_reference);
        }
        Block *block = resolve(ref, state);
        check_type<T>(*block);
        if constexpr (Policy == Checking::checked) {
            increment(&block->counters->write_requests);
        }
        if constexpr (Copied) {
            if (block->owner != state) {
                Block *candidate = allocate_block(
                    state, block->size, block->alignment, block->type, detail::Kind::copied,
                    [&](std::byte *bytes) {
                        ObjectLayout<T, Self>::clone(LayoutAccess::memory<T>(bytes),
                                                     *reinterpret_cast<const T *>(block->bytes));
                    });
                candidate->identity = block->identity;
                candidate->initializing = false;
                candidate->valid = true;
                state->objects[static_cast<std::size_t>(ref.identity_)] = candidate;
                block = candidate;
                if constexpr (Policy == Checking::checked) {
                    increment(&block->counters->creations);
                    increment(&block->counters->first_copies);
                }
                record(Operation::copy, block, state);
            } else {
                if constexpr (Policy == Checking::checked) {
                    increment(&block->counters->repeated_writes);
                }
                record(Operation::repeated_write, block, state);
            }
        } else {
            if constexpr (Policy == Checking::checked) {
                if (block->owner != state) {
                    throw InvalidReference(ReferenceFault::holder_not_own);
                }
            }
        }
        record(Operation::write, block, state);
        return LeaseAccess::object<T, Self>({this, state, block},
                                            reinterpret_cast<T *>(block->bytes));
    }

    template <class T, bool Copied, class Initialise>
    Created<Reference<T, Self, Copied>, T, Self> create(transaction &tx, Initialise &&initialise) {
        static_assert(base::StoreObject<T>);
        if constexpr (Copied) {
            static_assert(requires { T::store_type; }, "Copied objects require a store_type tag");
        }
        State *state = open(tx);
        Block *block = allocate_block(
            state, byte_count::of<T>(), alignment::of<T>(), detail::type_of<T>(),
            Copied ? detail::Kind::copied : detail::Kind::fixed, [&](std::byte *bytes) {
                if constexpr (Copied) {
                    state->objects.reserve(state->objects.size() + 1);
                }
                ObjectLayout<T, Self>::construct(LayoutAccess::memory<T>(bytes));
            });
        if constexpr (Copied) {
            // Reserve a private ID before callbacks, allowing nested creation.
            block->identity = static_cast<std::uint64_t>(state->objects.size());
            state->objects.push_back(nullptr);
        }
        try {
            std::invoke(initialise, *reinterpret_cast<T *>(block->bytes));
        } catch (...) {
            block->initializing = false;
            record(Operation::refused, block, state);
            throw;
        }
        block->initializing = false;
        block->valid = true;
        if constexpr (Policy == Checking::checked) {
            increment(&block->counters->creations);
        }
        if constexpr (Copied) {
            state->objects[static_cast<std::size_t>(block->identity)] = block;
        }
        record(Operation::create, block, state);
        return {{this, block->identity, state},
                LeaseAccess::object<T, Self>({this, state, block},
                                             reinterpret_cast<T *>(block->bytes))};
    }

    template <class T> Created<fixed_ref<T>, T, Self> copy_fixed(transaction &tx, const T &source) {
        static_assert(base::StoreObject<T>);
        State *state = open(tx);
        Block *block =
            allocate_block(state, byte_count::of<T>(), alignment::of<T>(), detail::type_of<T>(),
                           detail::Kind::fixed, [&](std::byte *bytes) {
                               ObjectLayout<T, Self>::clone(LayoutAccess::memory<T>(bytes), source);
                           });
        block->initializing = false;
        block->valid = true;
        if constexpr (Policy == Checking::checked) {
            increment(&block->counters->creations);
        }
        record(Operation::copy, block, state);
        return {{this, block->identity, state},
                LeaseAccess::object<T, Self>({this, state, block},
                                             reinterpret_cast<T *>(block->bytes))};
    }

    template <class T> Removal remove(ref<T> ref, transaction &tx) {
        State *state = open(tx);
        check_reference(ref);
        if (ref.is_null()) {
            throw InvalidReference(ReferenceFault::null_reference);
        }
        if (ref.identity_ >= state->objects.size() ||
            state->objects[static_cast<std::size_t>(ref.identity_)] == nullptr) {
            if constexpr (Policy == Checking::checked) {
                const auto found = diagnostics_->counts.find(detail::type_of<T>());
                if (found != diagnostics_->counts.end()) {
                    increment(&found->second.removal_requests);
                }
            }
            record(Operation::absent, nullptr, state);
            return Removal::absent;
        }
        Block *block = state->objects[static_cast<std::size_t>(ref.identity_)];
        check_type<T>(*block);
        if constexpr (Policy == Checking::checked) {
            increment(&block->counters->removal_requests);
            increment(&block->counters->removals);
        }
        state->objects[static_cast<std::size_t>(ref.identity_)] = nullptr;
        record(Operation::remove, block, state);
        return Removal::removed;
    }

    template <class Prepare>
    Block *allocate_block(State *state, byte_count size, alignment requested, ObjectType type,
                          detail::Kind kind, Prepare prepare) {
        const detail::AllocationPreparation preparation(*state);
        const auto count = base::NumberAccess::raw(size);
        const auto align = std::max<std::uint64_t>(base::NumberAccess::raw(requested),
                                                   base::NumberAccess::raw(alignment::word()));
        if (count == 0) {
            throw AllocationRefused(AllocationFault::zero_size);
        }
        if (size > limits_.largest_object) {
            throw AllocationRefused(AllocationFault::too_large);
        }
        if (align > page_bytes) {
            throw AllocationRefused(AllocationFault::alignment_too_large);
        }
        detail::AtomicCounters *counters = nullptr;
        if constexpr (Policy == Checking::checked) {
            try {
                counters = &diagnostics_->counts[type];
            } catch (const std::bad_alloc &) {
                throw AllocationRefused(AllocationFault::no_room);
            }
            increment(&counters->creation_attempts);
            ++attempts_;
            if ((failure_ != 0 && attempts_ == failure_) ||
                availability_ == Availability::no_room) {
                record(Operation::refused, nullptr, state);
                throw AllocationRefused(AllocationFault::no_room);
            }
        }
        const auto capacity = base::NumberAccess::raw(limits_.capacity);
        if (state->cursor > capacity ||
            align - 1 > std::numeric_limits<std::uint64_t>::max() - state->cursor) {
            throw AllocationRefused(AllocationFault::no_room);
        }
        const auto position = (state->cursor + align - 1) & ~(align - 1);
        if (position > capacity || count > capacity - position ||
            count > std::numeric_limits<std::size_t>::max()) {
            throw AllocationRefused(AllocationFault::no_room);
        }
        if (kind == detail::Kind::fixed &&
            state->fixed_limit == std::numeric_limits<std::uint64_t>::max()) {
            throw base::InvalidArgument(base::ArgumentFault::result_does_not_fit);
        }
        std::unique_ptr<Block> candidate;
        try {
            blocks_.reserve(blocks_.size() + 1);
            candidate = std::make_unique<Block>();
            candidate->size = size;
            candidate->alignment = alignment::bytes(align);
            candidate->position = byte_offset::at(position);
            candidate->owner = state;
            candidate->type = type;
            candidate->kind = kind;
            candidate->counters = counters;
            const auto release_memory = [size](std::byte *bytes) noexcept {
                Memory::deallocate(bytes, size, alignment::bytes(page_bytes));
            };
            std::unique_ptr<std::byte, decltype(release_memory)> memory(
                Memory::allocate(size, alignment::bytes(page_bytes)), release_memory);
            candidate->bytes = memory.get();
            std::memset(candidate->bytes, 0, static_cast<std::size_t>(count));
            prepare(candidate->bytes);
            check_open(state);
            const auto first_page = static_cast<std::uint64_t>(
                reinterpret_cast<std::uintptr_t>(candidate->bytes) >> page_shift);
            const auto page_count = (count - 1) / page_bytes + 1;
            for (std::uint64_t page = 0; page < page_count; ++page) {
                pages_.prepare(first_page + page);
            }
            if (kind == detail::Kind::fixed) {
                candidate->identity = state->fixed_limit + 1;
                fixed_.prepare(candidate->identity);
            }
            // Everything below is nonthrowing. Failed allocation never advances
            // logical placement, IDs or installs a partially allocated block.
            Block *block = candidate.get();
            for (std::uint64_t page = 0; page < page_count; ++page) {
                pages_.install(first_page + page, block);
            }
            blocks_.push_back(std::move(candidate));
            memory.release();
            state->cursor = position + count;
            if (kind == detail::Kind::fixed) {
                fixed_.install(block->identity, block);
                state->fixed_limit = block->identity;
            }
            return block;
        } catch (const std::bad_alloc &) {
            record(Operation::refused, candidate.get(), state);
            throw AllocationRefused(AllocationFault::no_room);
        } catch (...) {
            record(Operation::refused, candidate.get(), state);
            throw;
        }
    }

    template <class View>
    void validate_holder(const View &view, const void *field, byte_count extent,
                         bool writing) const {
        State *state = view_state(view);
        if constexpr (Policy == Checking::checked) {
            Block *block = holder(field);
            const auto address = reinterpret_cast<std::uintptr_t>(field);
            const auto start =
                block == nullptr ? 0 : reinterpret_cast<std::uintptr_t>(block->bytes);
            if (block == nullptr || address < start ||
                address - start > base::NumberAccess::raw(block->size) ||
                base::NumberAccess::raw(extent) >
                    base::NumberAccess::raw(block->size) - (address - start)) {
                throw InvalidReference(ReferenceFault::holder_not_own);
            }
            if (writing) {
                validate_lease(state, block);
            } else {
                if (block->initializing && block->owner == state) {
                    return;
                }
                if (!visible(state, block)) {
                    throw InvalidReference(ReferenceFault::no_object);
                }
            }
        }
    }

    Block *holder(const void *field) const noexcept {
        return pages_.find(
            static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(field) >> page_shift));
    }

    static bool visible(const State *state, const Block *block) noexcept {
        if (!block->valid) {
            return false;
        }
        if (block->kind == detail::Kind::fixed) {
            return block->identity <= state->fixed_limit &&
                   block->owner->life != detail::Life::abandoned;
        }
        return block->identity < state->objects.size() &&
               state->objects[static_cast<std::size_t>(block->identity)] == block;
    }

    void validate_lease(State *state, Block *block) const {
        if constexpr (Policy == Checking::checked) {
            if (state == nullptr || state->life != detail::Life::open) {
                throw InvalidReference(ReferenceFault::used_after_transaction);
            }
            if (active_ != state || block->owner != state ||
                (!block->initializing && !visible(state, block))) {
                throw InvalidReference(ReferenceFault::holder_not_own);
            }
        }
    }

    template <class T, bool Copied>
    void validate_target(const transaction &tx, Reference<T, Self, Copied> ref) const {
        State *state = open(tx);
        validate_assignment(state, ref);
    }

    template <class Value> void validate_assignment(State *, const Value &) const {
        static_assert(base::PlainValue<Value>);
    }

    template <class T, bool Copied>
    void validate_assignment(State *state, Reference<T, Self, Copied> ref) const {
        check_reference(ref);
        if (!ref.is_null()) {
            const Block *block = resolve(ref, state);
            // A byte reference is an allocation handle, including variable
            // extents and erased typed references. Validate identity/domain;
            // typed access still performs its own exact type/extent checks.
            if constexpr (!std::same_as<T, std::byte>) {
                check_type<T>(*block);
            }
        }
    }

    void assigned(const void *field) noexcept {
        if constexpr (Policy == Checking::checked) {
            Block *block = holder(field);
            increment(&block->counters->assignments);
            record(Operation::assign, block, block->owner);
        }
    }

    AllocatedBytes<Self> allocate(transaction &tx, byte_count size, alignment align) {
        State *state = open(tx);
        Block *block = allocate_block(state, size, align, ObjectType::none(), detail::Kind::fixed,
                                      [](std::byte *) {});
        block->initializing = false;
        block->valid = true;
        if constexpr (Policy == Checking::checked) {
            increment(&block->counters->creations);
        }
        record(Operation::create, block, state);
        return {{this, block->identity, state},
                LeaseAccess::bytes<Self>(
                    {this, state, block},
                    {block->bytes, static_cast<std::size_t>(base::NumberAccess::raw(size))}),
                size};
    }

    template <class View>
    std::span<const std::byte> read_bytes(fixed_ref<std::byte> ref, const View &view) {
        State *state = view_state(view);
        Block *block = resolve(ref, state);
        if (block == nullptr) {
            return {};
        }
        if constexpr (Policy == Checking::checked) {
            increment(&block->counters->reads);
        }
        record(Operation::read, block, state);
        return {block->bytes, static_cast<std::size_t>(base::NumberAccess::raw(block->size))};
    }

    ByteWriteLease<Self> write_bytes(fixed_ref<std::byte> ref, transaction &tx) {
        State *state = open(tx);
        if (ref.is_null()) {
            throw InvalidReference(ReferenceFault::null_reference);
        }
        Block *block = resolve(ref, state);
        validate_lease(state, block);
        if constexpr (Policy == Checking::checked) {
            increment(&block->counters->write_requests);
        }
        record(Operation::write, block, state);
        return LeaseAccess::bytes<Self>(
            {this, state, block},
            {block->bytes, static_cast<std::size_t>(base::NumberAccess::raw(block->size))});
    }
};

using PlainStore = BasicStore<Checking::unchecked>;
using TestStore = BasicStore<Checking::checked>;
} // namespace gyldan::store
