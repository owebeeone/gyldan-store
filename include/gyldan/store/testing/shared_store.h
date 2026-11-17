#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <utility>
#include <vector>
#include <gyldan/store/concepts.h>
#include <gyldan/store/detail/directory.h>
#include <gyldan/store/reference.h>
#include <gyldan/store/testing/shared_object.h>

namespace gyldan::store::testing {
class SharedStore;
template <class T> class SharedFixedRef;
template <class T> class SharedStoredFixedRef;

namespace shared_detail {
enum class Life { open, published, abandoned };

struct Epoch {
    std::atomic<Life> life{Life::open};
    TransactionNumber number = TransactionNumber::initial();
};

// Ownership and native addresses exist only in heap metadata. No vtable or
// virtual destructor is needed: shared_ptr retains the original typed deleter.
struct Allocation {
    std::shared_ptr<void> object;
    base::ByteCount size = base::ByteCount::zero();
    base::Alignment alignment = base::Alignment::word();
    ObjectType type = ObjectType::none();
    Epoch *epoch = nullptr;
    std::uint64_t identity = 0;
    bool initializing = true;
    bool valid = false;
};

struct State {
    Epoch epoch;
    std::vector<std::shared_ptr<Allocation>> allocations{nullptr};
    std::uint64_t cursor = 0;
};

template <class T> constexpr ObjectType type_of() noexcept {
    if constexpr (requires { T::store_type; }) {
        return T::store_type;
    } else {
        return ObjectType::none();
    }
}

struct Bytes {
    std::byte *data;
    std::size_t count;

    explicit Bytes(base::ByteCount size)
        : data(static_cast<std::byte *>(
              ::operator new(static_cast<std::size_t>(base::NumberAccess::raw(size)),
                             std::align_val_t{storage_alignment}))),
          count(static_cast<std::size_t>(base::NumberAccess::raw(size))) {
        std::uninitialized_value_construct_n(data, count);
    }

    ~Bytes() {
        std::destroy_n(data, count);
        ::operator delete(data, std::align_val_t{storage_alignment});
    }

    Bytes(const Bytes &) = delete;
    Bytes &operator=(const Bytes &) = delete;
};
} // namespace shared_detail

template <class T> class SharedFixedRef {
    friend class SharedStore;
    template <class> friend class SharedFixedRef;
    template <class> friend class SharedStoredFixedRef;
    SharedStore *owner_ = nullptr;
    std::uint64_t identity_ = 0;
    std::shared_ptr<shared_detail::Allocation> pin_;

    SharedFixedRef(SharedStore *owner, std::uint64_t identity,
                   std::shared_ptr<shared_detail::Allocation> pin = {}) noexcept
        : owner_(owner), identity_(identity), pin_(std::move(pin)) {}

  public:
    SharedFixedRef() noexcept = default;

    static SharedFixedRef null() noexcept {
        return {};
    }

    bool is_null() const noexcept {
        return identity_ == 0;
    }

    friend bool operator==(const SharedFixedRef &left, const SharedFixedRef &right) noexcept {
        return left.identity_ == right.identity_ &&
               (left.identity_ == 0 || left.owner_ == right.owner_);
    }

    template <class U> SharedFixedRef<U> as() const noexcept {
        return {owner_, identity_, pin_};
    }
    template <class View> const T *read(const View &view) const;
    template <class Tx> WriteLease<T, SharedStore> write(Tx &tx) const;
    template <class Tx, class Initialise> static auto create(Tx &tx, Initialise &&initialise);
    template <class Tx> static auto create(Tx &tx);
    template <class Tx> static auto copy(Tx &tx, const T &source);
    template <class Tx>
    static auto allocate(Tx &tx, base::ByteCount bytes, base::Alignment alignment)
        requires std::same_as<T, std::byte>;
    template <class View>
    std::span<const std::byte> read_bytes(const View &view) const
        requires std::same_as<T, std::byte>;
    template <class Tx>
    ByteWriteLease<SharedStore> write_bytes(Tx &tx) const
        requires std::same_as<T, std::byte>;
};

template <class T> class SharedStoredFixedRef {
    friend struct store::LayoutAccess;
    template <class, class> friend class store::FieldSlot;
    template <class, class> friend class store::PreparedWrite;
    base::Fixed<base::WireU64> word_{};

    void clone_word(const SharedStoredFixedRef &source) noexcept {
        word_ = source.word_;
    }

    void install(const SharedFixedRef<T> &value) noexcept {
        word_ = value.identity_;
    }

  public:
    SharedStoredFixedRef() noexcept = default;
    SharedStoredFixedRef(const SharedStoredFixedRef &) = delete;
    SharedStoredFixedRef &operator=(const SharedStoredFixedRef &) = delete;
    template <class View> SharedFixedRef<T> load(const View &view) const;
    template <class Tx> void store(Tx &tx, SharedFixedRef<T> value);

    template <class Tx> void clear(Tx &tx) {
        store(tx, SharedFixedRef<T>::null());
    }

    template <class View> const T *read(const View &view) const {
        return load(view).read(view);
    }

    template <class Tx> WriteLease<T, SharedStore> write(Tx &tx) const {
        return load(tx).write(tx);
    }
};

// An independent AllocationStore test provider. It deliberately has no copied
// reference family and imports no generations, segment or plain-store types.
class SharedStore {
    using State = shared_detail::State;
    using Allocation = shared_detail::Allocation;
    using Pin = std::shared_ptr<Allocation>;

  public:
    static constexpr Checking checking = Checking::checked;
    using byte_count = base::ByteCount;
    using byte_offset = base::ByteOffset;
    using alignment = base::Alignment;
    using transaction_number = TransactionNumber;
    using object_type = ObjectType;
    template <class T> using fixed_ref = SharedFixedRef<T>;
    template <class T> using stored_fixed_ref = SharedStoredFixedRef<T>;

    class published {
        friend class SharedStore;
        SharedStore *owner_;
        State *state_;

        published(SharedStore *owner, State *state) noexcept : owner_(owner), state_(state) {}

      public:
        using store_type = SharedStore;

        SharedStore &owner() const noexcept {
            return *owner_;
        }

        TransactionNumber number() const noexcept {
            return state_->epoch.number;
        }
    };

    class transaction {
        friend class SharedStore;
        SharedStore *owner_;
        State *state_;

        transaction(SharedStore *owner, State *state) noexcept : owner_(owner), state_(state) {}

      public:
        using store_type = SharedStore;
        transaction(const transaction &) = delete;
        transaction &operator=(const transaction &) = delete;

        transaction(transaction &&other) noexcept
            : owner_(other.owner_), state_(std::exchange(other.state_, nullptr)) {}

        transaction &operator=(transaction &&other) noexcept {
            if (this != &other) {
                owner_->abandon_active(state_);
                owner_ = other.owner_;
                state_ = std::exchange(other.state_, nullptr);
            }
            return *this;
        }

        ~transaction() {
            owner_->abandon_active(state_);
        }

        SharedStore &owner() const noexcept {
            return *owner_;
        }

        TransactionNumber number() const {
            return owner_->view_state(*this)->epoch.number;
        }
    };

    class lease_context {
        friend class SharedStore;
        SharedStore *owner_;
        shared_detail::Epoch *epoch_;
        Pin pin_;

        lease_context(SharedStore *owner, shared_detail::Epoch *epoch, Pin pin) noexcept
            : owner_(owner), epoch_(epoch), pin_(std::move(pin)) {}

      public:
        void validate() const {
            owner_->validate_lease(epoch_, *pin_);
        }

        template <class Value> void validate_assignment(const Value &value) const {
            owner_->validate_value(owner_->active_, value);
        }

        void assigned(const void *) const noexcept {}
    };

    explicit SharedStore(AllocationLimits limits = AllocationLimits::host()) : limits_(limits) {
        auto initial = std::make_unique<State>();
        initial->epoch.life = shared_detail::Life::published;
        latest_.store(initial.get(), std::memory_order_relaxed);
        states_.push_back(std::move(initial));
    }

    SharedStore(const SharedStore &) = delete;
    SharedStore &operator=(const SharedStore &) = delete;

    published latest() const noexcept {
        return {const_cast<SharedStore *>(this), latest_.load(std::memory_order_acquire)};
    }

    transaction begin() {
        if (active_ != nullptr) {
            throw InvalidTransaction(TransactionFault::writer_active);
        }
        const State *previous = latest_.load(std::memory_order_acquire);
        auto candidate = std::make_unique<State>();
        candidate->epoch.number = previous->epoch.number.next();
        candidate->allocations = previous->allocations;
        candidate->cursor = previous->cursor;
        states_.push_back(std::move(candidate));
        active_ = states_.back().get();
        return {this, active_};
    }

    published publish(transaction &&tx) {
        State *state = view_state(tx);
        state->epoch.life = shared_detail::Life::published;
        latest_.store(state, std::memory_order_release);
        active_ = nullptr;
        tx.state_ = nullptr;
        return {this, state};
    }

    void abandon(transaction &&tx) {
        State *state = view_state(tx);
        abandon_active(state);
        tx.state_ = nullptr;
    }

    byte_count largest_object() const noexcept {
        return limits_.largest_object;
    }

  private:
    template <class> friend class SharedFixedRef;
    template <class> friend class SharedStoredFixedRef;
    AllocationLimits limits_;
    std::vector<Pin> retained_;
    std::vector<std::unique_ptr<State>> states_;
    detail::Directory<Allocation> pages_;
    std::atomic<State *> latest_{nullptr};
    State *active_ = nullptr;

    void abandon_active(State *state) noexcept {
        if (state != nullptr && state->epoch.life == shared_detail::Life::open) {
            state->epoch.life = shared_detail::Life::abandoned;
            active_ = nullptr;
        }
    }

    State *view_state(const transaction &tx) const {
        if (tx.owner_ != this) {
            throw InvalidTransaction(TransactionFault::wrong_store);
        }
        if (tx.state_ == nullptr || tx.state_->epoch.life != shared_detail::Life::open) {
            throw InvalidTransaction(TransactionFault::not_open);
        }
        return tx.state_;
    }

    State *view_state(const published &view) const {
        if (view.owner_ != this) {
            throw InvalidTransaction(TransactionFault::wrong_store);
        }
        return view.state_;
    }

    static bool visible(const State *state, const Allocation &allocation) noexcept {
        return allocation.valid && allocation.identity < state->allocations.size() &&
               state->allocations[static_cast<std::size_t>(allocation.identity)].get() ==
                   &allocation;
    }

    void validate_lease(shared_detail::Epoch *epoch, const Allocation &allocation) const {
        if (epoch->life != shared_detail::Life::open) {
            throw InvalidReference(ReferenceFault::used_after_transaction);
        }
        if (active_ == nullptr || &active_->epoch != epoch || allocation.epoch != epoch ||
            (!allocation.initializing && !visible(active_, allocation))) {
            throw InvalidReference(ReferenceFault::holder_not_own);
        }
    }

    template <class T> Pin resolve(SharedFixedRef<T> ref, State *state) const {
        if (ref.is_null()) {
            return {};
        }
        if (ref.owner_ != this) {
            throw InvalidReference(ReferenceFault::wrong_transaction);
        }
        if (ref.identity_ >= state->allocations.size()) {
            throw InvalidReference(ReferenceFault::no_object);
        }
        Pin selected = state->allocations[static_cast<std::size_t>(ref.identity_)];
        if (!selected || !selected->valid || (ref.pin_ && ref.pin_ != selected)) {
            throw InvalidReference(ReferenceFault::no_object);
        }
        return selected;
    }

    template <class T> static void expect(const Allocation &allocation) {
        static_assert(base::StoreObject<T>,
                      "Persistent payload restrictions apply to SharedStore too");
        if (allocation.type != shared_detail::type_of<T>()) {
            throw InvalidReference(ReferenceFault::other_type);
        }
        if (base::NumberAccess::raw(allocation.size) != sizeof(T)) {
            throw InvalidReference(ReferenceFault::other_size);
        }
        if (base::NumberAccess::raw(allocation.alignment) < alignof(T)) {
            throw InvalidReference(ReferenceFault::other_alignment);
        }
    }

    template <class View>
    void validate_holder(const View &view, const void *field, byte_count extent,
                         bool writing) const {
        State *state = view_state(view);
        const auto address = reinterpret_cast<std::uintptr_t>(field);
        const Allocation *holder =
            pages_.find(static_cast<std::uint64_t>(address >> shared_detail::page_shift));
        if (holder == nullptr || !holder->object) {
            throw InvalidReference(ReferenceFault::holder_not_own);
        }
        const auto start = reinterpret_cast<std::uintptr_t>(holder->object.get());
        const auto size = base::NumberAccess::raw(holder->size);
        if (address < start || address - start > size ||
            base::NumberAccess::raw(extent) > size - (address - start)) {
            throw InvalidReference(ReferenceFault::holder_not_own);
        }
        if (writing) {
            validate_lease(&state->epoch, *holder);
        } else if (!(holder->initializing && holder->epoch == &state->epoch) &&
                   !visible(state, *holder)) {
            throw InvalidReference(ReferenceFault::no_object);
        }
    }

    template <class Value> void validate_value(State *, const Value &) const {
        static_assert(base::PlainValue<Value>);
    }

    template <class T> void validate_value(State *state, SharedFixedRef<T> value) const {
        if (!value.is_null()) {
            const Pin allocation = resolve(value, state);
            if constexpr (!std::same_as<T, std::byte>) {
                expect<T>(*allocation);
            }
        }
    }

    template <class T, class View> const T *read(SharedFixedRef<T> ref, const View &view) const {
        const Pin allocation = resolve(ref, view_state(view));
        if (!allocation) {
            return nullptr;
        }
        expect<T>(*allocation);
        return static_cast<const T *>(allocation->object.get());
    }

    template <class T> WriteLease<T, SharedStore> write(SharedFixedRef<T> ref, transaction &tx) {
        State *state = view_state(tx);
        if (ref.is_null()) {
            throw InvalidReference(ReferenceFault::null_reference);
        }
        Pin allocation = resolve(ref, state);
        expect<T>(*allocation);
        validate_lease(&state->epoch, *allocation);
        return LeaseAccess::object<T, SharedStore>({this, &state->epoch, allocation},
                                                   static_cast<T *>(allocation->object.get()));
    }

    template <class Make>
    Pin allocate_object(State *state, byte_count bytes, alignment align, ObjectType type,
                        Make &&make) {
        const auto size = base::NumberAccess::raw(bytes);
        const auto alignment_bytes =
            std::max(base::NumberAccess::raw(alignment::word()), base::NumberAccess::raw(align));
        if (size == 0) {
            throw AllocationRefused(AllocationFault::zero_size);
        }
        if (bytes > limits_.largest_object) {
            throw AllocationRefused(AllocationFault::too_large);
        }
        if (alignment_bytes > shared_detail::storage_alignment) {
            throw AllocationRefused(AllocationFault::alignment_too_large);
        }
        if (state->cursor > std::numeric_limits<std::uint64_t>::max() - (alignment_bytes - 1)) {
            throw AllocationRefused(AllocationFault::no_room);
        }
        const auto position = (state->cursor + alignment_bytes - 1) & ~(alignment_bytes - 1);
        const auto capacity = base::NumberAccess::raw(limits_.capacity);
        if (position > capacity || size > capacity - position ||
            size > std::numeric_limits<std::size_t>::max()) {
            throw AllocationRefused(AllocationFault::no_room);
        }
        try {
            state->allocations.reserve(state->allocations.size() + 1);
            retained_.reserve(retained_.size() + 1);
            auto allocation = std::make_shared<Allocation>();
            allocation->size = bytes;
            allocation->alignment = alignment::bytes(alignment_bytes);
            allocation->type = type;
            allocation->epoch = &state->epoch;
            allocation->identity = static_cast<std::uint64_t>(state->allocations.size());
            allocation->object = std::invoke(std::forward<Make>(make));
            const auto first_page = static_cast<std::uint64_t>(
                reinterpret_cast<std::uintptr_t>(allocation->object.get()) >>
                shared_detail::page_shift);
            const auto page_count = (size - 1) / shared_detail::storage_alignment + 1;
            for (std::uint64_t page = 0; page < page_count; ++page) {
                pages_.prepare(first_page + page);
            }
            // The remaining bookkeeping cannot throw. Construction/metadata
            // failure before here releases typed ownership and preserves IDs.
            for (std::uint64_t page = 0; page < page_count; ++page) {
                pages_.install(first_page + page, allocation.get());
            }
            state->allocations.push_back(allocation);
            retained_.push_back(allocation);
            state->cursor = position + size;
            return allocation;
        } catch (const std::bad_alloc &) {
            throw AllocationRefused(AllocationFault::no_room);
        }
    }

    template <class T, class Initialise>
    Created<fixed_ref<T>, T, SharedStore> create(transaction &tx, Initialise &&initialise) {
        static_assert(base::StoreObject<T>);
        State *state = view_state(tx);
        auto allocation = allocate_object(
            state, byte_count::of<T>(), alignment::of<T>(), shared_detail::type_of<T>(),
            [] { return SharedObject<T>::template construct_layout<SharedStore>().share(); });
        try {
            std::invoke(std::forward<Initialise>(initialise),
                        *static_cast<T *>(allocation->object.get()));
        } catch (...) {
            allocation->initializing = false;
            allocation->object.reset();
            throw;
        }
        allocation->initializing = false;
        allocation->valid = true;
        return {{this, allocation->identity, allocation},
                LeaseAccess::object<T, SharedStore>({this, &state->epoch, allocation},
                                                    static_cast<T *>(allocation->object.get()))};
    }

    template <class T>
    Created<fixed_ref<T>, T, SharedStore> copy(transaction &tx, const T &source) {
        static_assert(base::StoreObject<T>);
        State *state = view_state(tx);
        auto allocation = allocate_object(
            state, byte_count::of<T>(), alignment::of<T>(), shared_detail::type_of<T>(),
            [&] { return SharedObject<T>::template clone_layout<SharedStore>(source).share(); });
        allocation->initializing = false;
        allocation->valid = true;
        return {{this, allocation->identity, allocation},
                LeaseAccess::object<T, SharedStore>({this, &state->epoch, allocation},
                                                    static_cast<T *>(allocation->object.get()))};
    }

    AllocatedBytes<SharedStore> allocate(transaction &tx, byte_count bytes, alignment align) {
        State *state = view_state(tx);
        auto allocation = allocate_object(state, bytes, align, ObjectType::none(), [&] {
            auto owner = std::make_shared<shared_detail::Bytes>(bytes);
            return std::shared_ptr<void>(owner, owner->data);
        });
        allocation->initializing = false;
        allocation->valid = true;
        return {{this, allocation->identity, allocation},
                LeaseAccess::bytes<SharedStore>(
                    {this, &state->epoch, allocation},
                    {static_cast<std::byte *>(allocation->object.get()),
                     static_cast<std::size_t>(base::NumberAccess::raw(bytes))}),
                bytes};
    }

    template <class View>
    std::span<const std::byte> read_bytes(fixed_ref<std::byte> ref, const View &view) const {
        const Pin allocation = resolve(ref, view_state(view));
        if (!allocation) {
            return {};
        }
        return {static_cast<const std::byte *>(allocation->object.get()),
                static_cast<std::size_t>(base::NumberAccess::raw(allocation->size))};
    }

    ByteWriteLease<SharedStore> write_bytes(fixed_ref<std::byte> ref, transaction &tx) {
        State *state = view_state(tx);
        if (ref.is_null()) {
            throw InvalidReference(ReferenceFault::null_reference);
        }
        const Pin allocation = resolve(ref, state);
        validate_lease(&state->epoch, *allocation);
        return LeaseAccess::bytes<SharedStore>(
            {this, &state->epoch, allocation},
            {static_cast<std::byte *>(allocation->object.get()),
             static_cast<std::size_t>(base::NumberAccess::raw(allocation->size))});
    }
};

template <class T> template <class View> const T *SharedFixedRef<T>::read(const View &view) const {
    return view.owner().read(*this, view);
}

template <class T>
template <class Tx>
WriteLease<T, SharedStore> SharedFixedRef<T>::write(Tx &tx) const {
    return tx.owner().write(*this, tx);
}

template <class T>
template <class Tx, class Initialise>
auto SharedFixedRef<T>::create(Tx &tx, Initialise &&initialise) {
    return tx.owner().template create<T>(tx, std::forward<Initialise>(initialise));
}

template <class T> template <class Tx> auto SharedFixedRef<T>::create(Tx &tx) {
    return create(tx, [](T &) {});
}

template <class T> template <class Tx> auto SharedFixedRef<T>::copy(Tx &tx, const T &source) {
    return tx.owner().template copy<T>(tx, source);
}

template <class T>
template <class Tx>
auto SharedFixedRef<T>::allocate(Tx &tx, base::ByteCount bytes, base::Alignment alignment)
    requires std::same_as<T, std::byte>
{
    return tx.owner().allocate(tx, bytes, alignment);
}

template <class T>
template <class View>
std::span<const std::byte> SharedFixedRef<T>::read_bytes(const View &view) const
    requires std::same_as<T, std::byte>
{
    return view.owner().read_bytes(*this, view);
}

template <class T>
template <class Tx>
ByteWriteLease<SharedStore> SharedFixedRef<T>::write_bytes(Tx &tx) const
    requires std::same_as<T, std::byte>
{
    return tx.owner().write_bytes(*this, tx);
}

template <class T>
template <class View>
SharedFixedRef<T> SharedStoredFixedRef<T>::load(const View &view) const {
    view.owner().validate_holder(view, this, base::ByteCount::of<SharedStoredFixedRef>(), false);
    // Extract identity only; no target resolution/admission is hidden in load.
    return {&view.owner(), word_.value()};
}

template <class T>
template <class Tx>
void SharedStoredFixedRef<T>::store(Tx &tx, SharedFixedRef<T> value) {
    auto &owner = tx.owner();
    auto *state = owner.view_state(tx);
    owner.validate_holder(tx, this, base::ByteCount::of<SharedStoredFixedRef>(), true);
    owner.validate_value(state, value);
    install(value);
}
} // namespace gyldan::store::testing

namespace gyldan::store {
template <class T> struct RuntimeReferenceFamily<testing::SharedFixedRef<T>> : std::true_type {};

template <class T> struct FieldValue<testing::SharedStoredFixedRef<T>> {
    using type = testing::SharedFixedRef<T>;
};

template <class T> struct ValueBinding<testing::SharedFixedRef<T>, testing::SharedStore> {
    using held = testing::SharedStoredFixedRef<T>;
    using read = testing::SharedFixedRef<T>;

    template <class View> static read read_value(const View &view, const held &value) {
        return value.load(view);
    }
};
} // namespace gyldan::store

namespace gyldan::base {
template <class T> struct holds_no_address<store::testing::SharedFixedRef<T>> : std::false_type {};
} // namespace gyldan::base
