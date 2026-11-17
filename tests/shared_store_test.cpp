#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <thread>
#include <gtest/gtest.h>
#include <gyldan/store/testing/shared_store.h>
#include <gyldan/testing/reason.h>
#include "allocation_probe.h"

namespace gs = gyldan::store;
namespace gb = gyldan::base;
namespace gt = gyldan::testing;
using Shared = gs::testing::SharedStore;

struct alignas(128) TrackedHeapObject {
    static inline unsigned constructions = 0;
    static inline unsigned destructions = 0;
    static inline bool refuse = false;
    gb::Fixed<gb::WireU64> value{};
    std::array<std::byte, 128 - sizeof(value)> padding{};

    explicit TrackedHeapObject(gb::ByteCount initial) {
        if (refuse) {
            throw std::runtime_error("constructor");
        }
        value = gb::NumberAccess::raw(initial);
        ++constructions;
    }

    ~TrackedHeapObject() {
        ++destructions;
    }
};

struct VirtualHeapObject {
    virtual ~VirtualHeapObject() = default;
};

struct HeapBase {
    std::byte value{};
};

struct VirtualBaseObject : virtual HeapBase {};

static_assert(gs::testing::NoVtableOrVirtualBase<TrackedHeapObject>);
static_assert(!gb::StoreObject<TrackedHeapObject>);
static_assert(!gs::testing::NoVtableOrVirtualBase<VirtualHeapObject>);
static_assert(!gs::testing::NoVtableOrVirtualBase<VirtualBaseObject>);

TEST(SharedObjects, ConstructsAndDestroysAtLastOwner) {
    TrackedHeapObject::constructions = 0;
    TrackedHeapObject::destructions = 0;
    std::shared_ptr<TrackedHeapObject> retained;
    std::weak_ptr<TrackedHeapObject> observed;
    {
        auto object = gs::testing::SharedObject<TrackedHeapObject>::make(gb::ByteCount::bytes(45));
        EXPECT_EQ(object.get()->value.value(), 45U);
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(object.get()) % alignof(TrackedHeapObject), 0U);
        retained = object.share();
        observed = retained;
        auto copied = object;
        EXPECT_EQ(copied.get(), retained.get());
        EXPECT_EQ(TrackedHeapObject::constructions, 1U);
    }
    EXPECT_FALSE(observed.expired());
    EXPECT_EQ(TrackedHeapObject::destructions, 0U);
    retained.reset();
    EXPECT_TRUE(observed.expired());
    EXPECT_EQ(TrackedHeapObject::destructions, 1U);
}

TEST(SharedObjects, ThrowingConstructorNeverDestroysUnconstructedObject) {
    TrackedHeapObject::constructions = 0;
    TrackedHeapObject::destructions = 0;
    TrackedHeapObject::refuse = true;
    EXPECT_THROW(gs::testing::SharedObject<TrackedHeapObject>::make(gb::ByteCount::zero()),
                 std::runtime_error);
    TrackedHeapObject::refuse = false;
    EXPECT_EQ(TrackedHeapObject::constructions, 0U);
    EXPECT_EQ(TrackedHeapObject::destructions, 0U);
}

struct SharedNode {
    static constexpr auto store_type = gs::ObjectType::named("shared");
    Shared::stored_fixed_ref<SharedNode> child;
    Shared::stored_fixed_ref<SharedNode> children[2];
    gb::Fixed<gb::WireU64> value{};
};

namespace gyldan::store {
template <>
struct ObjectLayout<::SharedNode, testing::SharedStore>
    : MemberLayout<::SharedNode, testing::SharedStore, &::SharedNode::child,
                   &::SharedNode::children, &::SharedNode::value> {};
} // namespace gyldan::store

static_assert(gb::StoreObject<SharedNode>);
static_assert(sizeof(Shared::stored_fixed_ref<SharedNode>) == 8);
static_assert(!std::is_copy_constructible_v<Shared::stored_fixed_ref<SharedNode>>);
static_assert(!gb::StoreObject<Shared::fixed_ref<SharedNode>>);
static_assert(gs::HeldValue<Shared::fixed_ref<SharedNode>, Shared>);
static_assert(std::same_as<gs::Held<Shared, Shared::fixed_ref<SharedNode>>,
                           Shared::stored_fixed_ref<SharedNode>>);

TEST(SharedBinding, StoredReferencesPreparedArraysAndExactClone) {
    using Ref = Shared::fixed_ref<SharedNode>;
    Shared store;
    auto tx = store.begin();
    auto target = Ref::create(tx, [](auto &node) { node.value = std::uint64_t{31}; });
    auto holder = Ref::create(tx, [&](auto &node) { node.child.store(tx, target.ref); });
    holder.object.slot(&SharedNode::children).element(gs::ElementIndex::of(1)).store(target.ref);
    EXPECT_EQ(holder.ref.read(tx)->child.load(tx), target.ref);
    EXPECT_TRUE(holder.ref.read(tx)->children[0].load(tx).is_null());
    const auto view = store.publish(std::move(tx));
    auto writer = store.begin();
    auto copy = Ref::copy(writer, *holder.ref.read(view));
    EXPECT_EQ(std::memcmp(copy.ref.read(writer), holder.ref.read(view), sizeof(SharedNode)), 0);
    auto prepared = copy.object.slot(&SharedNode::child).prepare(Ref::null());
    std::move(prepared).install();
    EXPECT_TRUE(copy.ref.read(writer)->child.load(writer).is_null());
    EXPECT_EQ(holder.ref.read(view)->child.read(view)->value.value(), 31U);
    EXPECT_EQ((gs::read_held<Shared, Ref>(writer, copy.ref.read(writer)->children[1])), target.ref);
    const auto *bytes = reinterpret_cast<const std::byte *>(&holder.ref.read(view)->child);
    for (std::size_t offset = 0; offset < 7; ++offset) {
        EXPECT_EQ(bytes[offset], std::byte{});
    }
    EXPECT_EQ(bytes[7], std::byte{1});
    EXPECT_EQ(gt::reason_of(&gs::InvalidReference::fault, [&] { holder.ref.write(writer); }),
              gs::ReferenceFault::holder_not_own);
}

TEST(SharedBinding, StaleLeasesAndAbandonedIdentityReuse) {
    using Ref = Shared::fixed_ref<SharedNode>;
    Shared store;
    const auto initial = store.latest();
    auto tx = store.begin();
    auto made = Ref::create(tx);
    EXPECT_EQ(gt::reason_of(&gs::InvalidReference::fault, [&] { made.ref.read(initial); }),
              gs::ReferenceFault::no_object);
    const auto number = tx.number();
    store.abandon(std::move(tx));
    auto retry = store.begin();
    EXPECT_EQ(retry.number(), number);
    Ref::create(retry);
    EXPECT_EQ(gt::reason_of(&gs::InvalidReference::fault, [&] { made.ref.read(retry); }),
              gs::ReferenceFault::no_object);
    EXPECT_EQ(gt::reason_of(&gs::InvalidReference::fault,
                            [&] { made.object.with_object([](SharedNode &) {}); }),
              gs::ReferenceFault::used_after_transaction);
}

TEST(SharedBinding, WrongDomainHolderAndTypeAreRefused) {
    using Ref = Shared::fixed_ref<SharedNode>;
    Shared store;
    Shared foreign;
    auto tx = store.begin();
    auto foreign_tx = foreign.begin();
    auto made = Ref::create(tx);
    auto other = Ref::create(foreign_tx);
    EXPECT_EQ(gt::reason_of(&gs::InvalidReference::fault, [&] { made.ref.read(foreign_tx); }),
              gs::ReferenceFault::wrong_transaction);
    Shared::stored_fixed_ref<SharedNode> stack;
    EXPECT_EQ(gt::reason_of(&gs::InvalidReference::fault, [&] { stack.store(tx, made.ref); }),
              gs::ReferenceFault::holder_not_own);
    EXPECT_EQ(gt::reason_of(&gs::InvalidReference::fault,
                            [&] { made.object.slot(&SharedNode::child).prepare(other.ref); }),
              gs::ReferenceFault::wrong_transaction);
    EXPECT_EQ(gt::reason_of(&gs::InvalidReference::fault,
                            [&] { made.ref.as<gb::Fixed<gb::WireU64>>().read(tx); }),
              gs::ReferenceFault::other_type);
}

TEST(SharedBinding, ReadAndStoredLoadAllocateNothing) {
    using Ref = Shared::fixed_ref<SharedNode>;
    Shared store;
    auto tx = store.begin();
    auto target = Ref::create(tx);
    auto holder = Ref::create(tx, [&](auto &node) { node.child.store(tx, target.ref); });
    const auto view = store.publish(std::move(tx));
    bool correct = true;
    begin_allocation_probe();
    for (unsigned iteration = 0; iteration < 10000; ++iteration) {
        if (holder.ref.read(view)->child.read(view) != target.ref.read(view)) {
            correct = false;
        }
    }
    const auto attempts = end_allocation_probe();
    EXPECT_TRUE(correct);
    EXPECT_EQ(attempts, gt::AttemptCount::of(0));
}

TEST(SharedBinding, InitializerFailureAndCapacityRefusalKeepUsableTransaction) {
    using Ref = Shared::fixed_ref<SharedNode>;
    Shared store;
    auto tx = store.begin();
    EXPECT_THROW(Ref::create(tx,
                             [](SharedNode &) {
                                 const volatile bool reject = true;
                                 if (reject) {
                                     throw std::runtime_error("initializer");
                                 }
                             }),
                 std::runtime_error);
    auto good = Ref::create(tx);
    EXPECT_TRUE(good.ref.read(tx)->child.load(tx).is_null());
    Shared bounded(gs::AllocationLimits::bounded(gb::ByteCount::bytes(1), gb::ByteCount::bytes(1)));
    auto limited = bounded.begin();
    using Bytes = Shared::fixed_ref<std::byte>;
    Bytes::allocate(limited, gb::ByteCount::bytes(1), gb::Alignment::word());
    EXPECT_EQ(gt::reason_of(&gs::AllocationRefused::fault,
                            [&] {
                                Bytes::allocate(limited, gb::ByteCount::bytes(1),
                                                gb::Alignment::word());
                            }),
              gs::AllocationFault::no_room);
}

TEST(SharedBinding, PublishedReadsRemainStableDuringAllocationAndPublication) {
    using Ref = Shared::fixed_ref<SharedNode>;
    Shared store;
    auto tx = store.begin();
    auto target = Ref::create(tx, [](auto &node) { node.value = std::uint64_t{17}; });
    auto holder = Ref::create(tx, [&](auto &node) { node.child.store(tx, target.ref); });
    const auto view = store.publish(std::move(tx));
    std::atomic<bool> correct{true};
    std::thread reader([&] {
        for (unsigned iteration = 0; iteration < 10000; ++iteration) {
            if (holder.ref.read(view)->child.read(view)->value.value() != 17) {
                correct.store(false, std::memory_order_relaxed);
            }
        }
    });
    for (unsigned iteration = 0; iteration < 40; ++iteration) {
        auto writer = store.begin();
        auto copy = Ref::copy(writer, *holder.ref.read(view));
        copy.object.slot(&SharedNode::child).store(Ref::null());
        store.publish(std::move(writer));
    }
    reader.join();
    EXPECT_TRUE(correct.load());
}

struct PreparedPlainValue {
    std::byte prefix{};
    gb::Fixed<gb::WireU64> value{};
};

struct PreparedPlainHolder {
    PreparedPlainValue field;
};

TEST(SharedBinding, PreparedPlainWritesCapturePaddingAndSurviveTokenMoves) {
    Shared store;
    auto tx = store.begin();
    auto holder = Shared::fixed_ref<PreparedPlainHolder>::create(tx);
    PreparedPlainValue value{};
    value.value = std::uint64_t{42};
    auto *bytes = reinterpret_cast<std::byte *>(&value);
    for (std::size_t offset = sizeof(value.prefix); offset < offsetof(PreparedPlainValue, value);
         ++offset) {
        bytes[offset] = std::byte{0x73};
    }
    std::array<std::byte, sizeof(value)> expected;
    std::memcpy(expected.data(), &value, sizeof(value));
    auto prepared = holder.object.slot(&PreparedPlainHolder::field).prepare(value);
    auto moved = std::move(prepared);
    std::memset(static_cast<void *>(&value), 0, sizeof(value));
    std::move(moved).install();
    EXPECT_EQ(std::memcmp(&holder.ref.read(tx)->field, expected.data(), expected.size()), 0);
}
