#pragma once
#include <gtest/gtest.h>
#include <gyldan/store/store.h>

namespace gyldan::store::testing {
struct CopyRecord {
    static constexpr ObjectType store_type = ObjectType::named("copy");
    base::Fixed<base::WireU64> value{};
};

template <class World> class CopyingConformance : public ::testing::Test {
    static_assert(StoreWorld<World> && CopyingStore<typename World::store>);
};

TYPED_TEST_SUITE_P(CopyingConformance);

TYPED_TEST_P(CopyingConformance, SnapshotFirstWriteAndRemoval) {
    using W = TypeParam;
    using S = typename W::store;
    using Ref = typename S::template ref<CopyRecord>;
    auto store = W::make_store();
    auto first = W::begin(*store);
    const auto ref = Ref::create(first, [](auto &object) { object.value = std::uint64_t{10}; }).ref;
    auto before = W::publish(*store, std::move(first));
    const auto *old = &ref.read(before);
    auto writer = W::begin(*store);
    ref.write(writer).with_object([](auto &object) { object.value = std::uint64_t{20}; });
    const auto *own = &ref.read(writer);
    EXPECT_NE(own, old);
    ref.write(writer).with_object([](auto &object) { object.value = std::uint64_t{30}; });
    EXPECT_EQ(&ref.read(writer), own);
    EXPECT_EQ(ref.read(before).value.value(), 10U);
    auto after = W::publish(*store, std::move(writer));
    EXPECT_EQ(ref.read(after).value.value(), 30U);
    auto removing = W::begin(*store);
    EXPECT_EQ(ref.remove(removing), Removal::removed);
    EXPECT_EQ(ref.remove(removing), Removal::absent);
    auto removed = W::publish(*store, std::move(removing));
    EXPECT_THROW(ref.read(removed), InvalidReference);
    EXPECT_EQ(ref.read(before).value.value(), 10U);
    EXPECT_EQ(ref.read(after).value.value(), 30U);
}

TYPED_TEST_P(CopyingConformance, AbandonRestoresPublishedRoot) {
    using W = TypeParam;
    using S = typename W::store;
    using Ref = typename S::template ref<CopyRecord>;
    auto store = W::make_store();
    auto tx = W::begin(*store);
    const auto ref = Ref::create(tx, [](auto &object) { object.value = std::uint64_t{7}; }).ref;
    auto original = W::publish(*store, std::move(tx));
    {
        auto abandoned = W::begin(*store);
        ref.write(abandoned).with_object([](auto &object) { object.value = std::uint64_t{99}; });
        W::abandon(*store, std::move(abandoned));
    }
    auto retry = W::begin(*store);
    EXPECT_EQ(ref.read(retry).value.value(), 7U);
    EXPECT_EQ(W::latest(*store).number(), original.number());
    W::abandon(*store, std::move(retry));
}

TYPED_TEST_P(CopyingConformance, NullRefusalsAndInitializerFailure) {
    using W = TypeParam;
    using S = typename W::store;
    using Ref = typename S::template ref<CopyRecord>;
    auto store = W::make_store();
    auto tx = W::begin(*store);
    EXPECT_THROW(Ref::null().read(tx), InvalidReference);
    EXPECT_THROW(Ref::null().write(tx), InvalidReference);
    EXPECT_THROW(Ref::null().remove(tx), InvalidReference);
    EXPECT_THROW(Ref::create(tx,
                             [](CopyRecord &) {
                                 const volatile bool reject = true;
                                 if (reject) {
                                     throw std::runtime_error("initializer");
                                 }
                             }),
                 std::runtime_error);
    auto ref = Ref::create(tx, [](CopyRecord &) {}).ref;
    EXPECT_EQ(ref.read(tx).value.value(), 0U);
    W::abandon(*store, std::move(tx));
}

REGISTER_TYPED_TEST_SUITE_P(CopyingConformance, SnapshotFirstWriteAndRemoval,
                            AbandonRestoresPublishedRoot, NullRefusalsAndInitializerFailure);
} // namespace gyldan::store::testing
