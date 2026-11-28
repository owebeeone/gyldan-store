#pragma once

#include <concepts>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <exception>
#include <new>
#include <span>
#include <type_traits>
#include <utility>
#include <gyldan/base/fixed.h>
#include <gyldan/base/plain_value.h>
#include <gyldan/base/wire.h>
#include <gyldan/store/layout.h>
#include <gyldan/store/types.h>

namespace gyldan::store {
namespace detail {
struct Block;
struct State;
} // namespace detail
template <class T, class S, bool Copied> class Reference;
template <class T, class S, bool Copied> class StoredReference;
template <class T, class S> class WriteLease;
template <class S> class ByteWriteLease;
template <class S, class Field> class FieldSlot;
template <class S, class Field> class PreparedWrite;
struct LeaseAccess;

template <class Ref, class T, class S> struct Created {
    Ref ref;
    WriteLease<T, S> object;
};

template <class S> struct AllocatedBytes {
    typename S::template fixed_ref<std::byte> ref;
    ByteWriteLease<S> object;
    typename S::byte_count size;
};
template <Checking, class> class BasicStore;

template <class T, class S, bool Copied> class Reference {
    template <Checking, class> friend class BasicStore;
    template <class, class, bool> friend class Reference;
    template <class, class, bool> friend class StoredReference;
    S *owner_ = nullptr;
    std::uint64_t identity_ = 0;
    detail::State *origin_ = nullptr;

    Reference(S *owner, std::uint64_t identity, detail::State *origin = nullptr) noexcept
        : owner_(owner), identity_(identity), origin_(origin) {}

  public:
    using store_type = S;
    using object = T;
    constexpr Reference() noexcept = default;

    static constexpr Reference null() noexcept {
        return {};
    }

    constexpr bool is_null() const noexcept {
        return identity_ == 0;
    }

    friend constexpr bool operator==(const Reference &left, const Reference &right) noexcept {
        return left.identity_ == right.identity_ &&
               (left.identity_ == 0 || left.owner_ == right.owner_);
    }

    template <class U> Reference<U, S, Copied> as() const noexcept {
        return {owner_, identity_, origin_};
    }

    template <class View> decltype(auto) read(const View &view) const {
        static_assert(base::StoreObject<T>);
        return view.owner().template read<T, Copied>(*this, view);
    }

    WriteLease<T, S> write(typename S::transaction &tx) const {
        static_assert(base::StoreObject<T>);
        return tx.owner().template write<T, Copied>(*this, tx);
    }

    template <class Initialise>
        requires std::invocable<Initialise &, T &>
    static Created<Reference, T, S> create(typename S::transaction &tx, Initialise &&initialise) {
        static_assert(base::StoreObject<T>);
        return tx.owner().template create<T, Copied>(tx, std::forward<Initialise>(initialise));
    }

    static Created<Reference, T, S> create(typename S::transaction &tx)
        requires(!Copied)
    {
        return create(tx, [](T &) {});
    }

    static Created<Reference, T, S> copy(typename S::transaction &tx, const T &source)
        requires(!Copied)
    {
        return tx.owner().template copy_fixed<T>(tx, source);
    }

    Removal remove(typename S::transaction &tx) const
        requires Copied
    {
        return tx.owner().remove(*this, tx);
    }

    static AllocatedBytes<S> allocate(typename S::transaction &tx, typename S::byte_count bytes,
                                      typename S::alignment alignment)
        requires(!Copied && std::same_as<T, std::byte>)
    {
        return tx.owner().allocate(tx, bytes, alignment);
    }

    template <class View>
    std::span<const std::byte> read_bytes(const View &view) const
        requires(!Copied && std::same_as<T, std::byte>)
    {
        return view.owner().read_bytes(*this, view);
    }

    ByteWriteLease<S> write_bytes(typename S::transaction &tx) const
        requires(!Copied && std::same_as<T, std::byte>)
    {
        return tx.owner().write_bytes(*this, tx);
    }
};

template <class T, class S, bool Copied> class StoredReference {
    friend struct LayoutAccess;
    template <class, class> friend class FieldSlot;
    template <class, class> friend class PreparedWrite;
    base::Fixed<base::WireU64> word_{};
    using runtime = Reference<T, S, Copied>;

    void clone_word(const StoredReference &source) noexcept {
        word_ = source.word_;
    }

    void install(const runtime &value) noexcept {
        word_ = value.identity_;
    }

  public:
    using value_type = runtime;
    StoredReference() noexcept = default;
    StoredReference(const StoredReference &) = delete;
    StoredReference &operator=(const StoredReference &) = delete;

    template <class View> runtime load(const View &view) const {
        view.owner().validate_holder(view, this, base::ByteCount::of<StoredReference>(), false);
        return runtime(&view.owner(), word_.value());
    }

    void store(typename S::transaction &tx, runtime value) {
        tx.owner().validate_holder(tx, this, base::ByteCount::of<StoredReference>(), true);
        tx.owner().validate_target(tx, value);
        install(value);
        tx.owner().assigned(this);
    }

    void clear(typename S::transaction &tx) {
        store(tx, runtime::null());
    }

    template <class View> decltype(auto) read(const View &view) const {
        return load(view).read(view);
    }

    WriteLease<T, S> write(typename S::transaction &tx) const {
        return load(tx).write(tx);
    }
};

template <class T, class S> class WriteLease {
    friend struct LeaseAccess;
    typename S::lease_context context_;
    T *object_;

    WriteLease(typename S::lease_context context, T *object) noexcept
        : context_(std::move(context)), object_(object) {}

  public:
    template <class F>
        requires std::same_as<std::invoke_result_t<F &, T &>, void>
    void with_object(F &&callback) const {
        context_.validate();
        std::invoke(callback, *object_);
    }

    template <class Field, class Owner = T>
    FieldSlot<S, Field> slot(Field Owner::*member) const
        requires(std::is_class_v<Owner> && std::same_as<Owner, T>)
    {
        context_.validate();
        return {context_, std::addressof(object_->*member)};
    }
};

template <class S> class ByteWriteLease {
    friend struct LeaseAccess;
    typename S::lease_context context_;
    std::span<std::byte> bytes_;

    ByteWriteLease(typename S::lease_context context, std::span<std::byte> bytes) noexcept
        : context_(std::move(context)), bytes_(bytes) {}

  public:
    // A typed field in a variable-size allocation. The format owner establishes
    // the field's lifetime before obtaining a slot.
    template <base::StoreObject Field> FieldSlot<S, Field> slot(base::ByteOffset at) const {
        context_.validate();
        const auto offset = base::NumberAccess::raw(at);
        if (offset > bytes_.size() || sizeof(Field) > bytes_.size() - offset) {
            throw InvalidReference(ReferenceFault::other_size);
        }
        auto *field = bytes_.data() + static_cast<std::size_t>(offset);
        if (reinterpret_cast<std::uintptr_t>(field) % alignof(Field) != 0) {
            throw InvalidReference(ReferenceFault::other_alignment);
        }
        return {context_, std::launder(reinterpret_cast<Field *>(field))};
    }

    template <class F>
        requires std::same_as<std::invoke_result_t<F &, std::span<std::byte>>, void>
    void with_bytes(F &&callback) const {
        context_.validate();
        std::invoke(callback, bytes_);
    }
};

// Providers specialize this central codec for their own stored-reference
// families. Plain values retain their exact type, even if they have value_type.
template <class Field> struct FieldValue {
    using type = Field;
};

template <class T, class S, bool Copied> struct FieldValue<StoredReference<T, S, Copied>> {
    using type = Reference<T, S, Copied>;
};

namespace detail {
template <class Field> using FieldValueType = typename FieldValue<Field>::type;
}

template <class S, class Field> class PreparedWrite {
    friend class FieldSlot<S, Field>;
    typename S::lease_context context_;
    Field *field_;
    using Value = detail::FieldValueType<Field>;
    static constexpr bool plain = std::same_as<Field, Value>;
    using Capture = std::conditional_t<plain, std::array<std::byte, sizeof(Field)>, Value>;
    Capture value_;

    static Capture capture(const Value &value) {
        if constexpr (plain) {
            Capture bytes;
            std::memcpy(bytes.data(), std::addressof(value), sizeof(Field));
            return bytes;
        } else {
            return value;
        }
    }

    PreparedWrite(typename S::lease_context context, Field *field,
                  const detail::FieldValueType<Field> &value)
        : context_(std::move(context)), field_(field), value_(capture(value)) {}

  public:
    PreparedWrite(const PreparedWrite &) = delete;
    PreparedWrite &operator=(const PreparedWrite &) = delete;

    PreparedWrite(PreparedWrite &&source) noexcept
        : context_(std::move(source.context_)), field_(std::exchange(source.field_, nullptr)),
          value_(source.value_) {}

    PreparedWrite &operator=(PreparedWrite &&) = delete;

    void install() && noexcept {
        // An empty/consumed token or changed holder violates the prepared-write
        // precondition. No fallible validation belongs to installation.
        if (field_ == nullptr) {
            std::terminate();
        }
        if constexpr (!plain) {
            field_->install(value_);
        } else {
            static_assert(base::PlainValue<Field>);
            std::memcpy(field_, value_.data(), sizeof(Field));
        }
        context_.assigned(field_);
        field_ = nullptr;
    }
};

template <class S, class Field> class FieldSlot {
    template <class, class> friend class WriteLease;
    template <class> friend class ByteWriteLease;
    template <class, class> friend class FieldSlot;
    typename S::lease_context context_;
    Field *field_;

    FieldSlot(typename S::lease_context context, Field *field) noexcept
        : context_(std::move(context)), field_(field) {}

  public:
    using value_type = detail::FieldValueType<Field>;

    void store(const value_type &value) const
        requires(!std::is_array_v<Field>)
    {
        std::move(prepare(value)).install();
    }

    PreparedWrite<S, Field> prepare(const value_type &value) const
        requires(!std::is_array_v<Field>)
    {
        context_.validate();
        context_.validate_assignment(value);
        return {context_, field_, value};
    }

    auto element(ElementIndex index) const
        requires std::is_array_v<Field>
    {
        context_.validate();
        const auto offset = base::NumberAccess::raw(index);
        if (offset >= std::extent_v<Field>) {
            throw InvalidReference(ReferenceFault::other_size);
        }
        return FieldSlot<S, std::remove_extent_t<Field>>(
            context_, &(*field_)[static_cast<std::size_t>(offset)]);
    }

    template <class Member, class Owner = Field>
    auto member(Member Owner::*pointer) const
        requires(std::is_class_v<Owner> && std::same_as<Owner, Field>)
    {
        context_.validate();
        return FieldSlot<S, Member>(context_, std::addressof(field_->*pointer));
    }
};

// Named provider boundary; structure code receives leases, never constructs
// them from mutable addresses. Context is supplied by S, not a heap-store type.
struct LeaseAccess {
    template <class T, class S>
    static WriteLease<T, S> object(typename S::lease_context context, T *object) noexcept {
        return {std::move(context), object};
    }

    template <class S>
    static ByteWriteLease<S> bytes(typename S::lease_context context,
                                   std::span<std::byte> bytes) noexcept {
        return {std::move(context), bytes};
    }
};

template <class Value> struct RuntimeReferenceFamily : std::false_type {};

template <class T, class S, bool Copied>
struct RuntimeReferenceFamily<Reference<T, S, Copied>> : std::true_type {};

template <class Value, class S> struct ValueBinding {};

template <class Value, class S>
    requires(base::PlainValue<Value> && !RuntimeReferenceFamily<Value>::value)
struct ValueBinding<Value, S> {
    using held = Value;
    using read = const Value &;

    template <class View> static read read_value(const View &, const held &value) noexcept {
        return value;
    }
};

template <class T, class Owner, class S>
    requires requires { typename S::template fixed_ref<T>; } &&
             std::same_as<Reference<T, Owner, false>, typename S::template fixed_ref<T>>
struct ValueBinding<Reference<T, Owner, false>, S> {
    using held = typename S::template stored_fixed_ref<T>;
    using read = Reference<T, Owner, false>;

    template <class View> static read read_value(const View &view, const held &value) {
        return value.load(view);
    }
};

template <class T, class Owner, class S>
    requires requires { typename S::template ref<T>; } &&
             std::same_as<Reference<T, Owner, true>, typename S::template ref<T>>
struct ValueBinding<Reference<T, Owner, true>, S> {
    using held = typename S::template stored_ref<T>;
    using read = Reference<T, Owner, true>;

    template <class View> static read read_value(const View &view, const held &value) {
        return value.load(view);
    }
};
template <class Value, class S>
concept HeldValue = requires {
    typename ValueBinding<Value, S>::held;
    typename ValueBinding<Value, S>::read;
};
template <class S, class Value> using Held = typename ValueBinding<Value, S>::held;
template <class S, class Value> using ReadValue = typename ValueBinding<Value, S>::read;

template <class S, class Value, class View>
ReadValue<S, Value> read_held(const View &view, const Held<S, Value> &held) {
    return ValueBinding<Value, S>::read_value(view, held);
}

template <class View, class T, class S>
const T *read_object(const View &view, Reference<T, S, false> ref) {
    return ref.read(view);
}

template <class T, class Tx> auto make_object(Tx &tx) {
    using Ref = typename Tx::store_type::template fixed_ref<T>;
    return Ref::create(tx);
}

template <class Tx, class T> auto copy_object(Tx &tx, const T &source) {
    using Ref = typename Tx::store_type::template fixed_ref<T>;
    return Ref::copy(tx, source);
}
} // namespace gyldan::store

namespace gyldan::base {
template <class T, class S, bool Copied>
struct holds_no_address<store::Reference<T, S, Copied>> : std::false_type {};

template <class T, class S> struct holds_no_address<store::WriteLease<T, S>> : std::false_type {};
} // namespace gyldan::base
