#include <gyldan/store/default_check.h>
#include <gyldan/store/store.h>
#include <gyldan/store/testing/shared_store.h>

static_assert(gyldan::store::default_check ==
              (EXPECT_CHECKED ? gyldan::store::Checking::checked
                              : gyldan::store::Checking::unchecked));

struct Record {
    static constexpr auto store_type = gyldan::store::ObjectType::named("consumer");
    gyldan::base::Fixed<gyldan::base::WireU64> value{};
};

bool other_translation_unit();

int main() {
    gyldan::store::PlainStore store;
    auto tx = store.begin();
    auto ref = gyldan::store::PlainStore::ref<Record>::create(tx, [](Record &record) {
                   record.value = std::uint64_t{23};
               }).ref;
    auto view = store.publish(std::move(tx));
    gyldan::store::testing::SharedStore shared;
    auto shared_tx = shared.begin();
    auto fixed = gyldan::store::testing::SharedStore::fixed_ref<Record>::create(shared_tx);
    auto shared_view = shared.publish(std::move(shared_tx));
    return ref.read(view).value.value() == 23 && fixed.ref.read(shared_view)->value.value() == 0 &&
                   other_translation_unit()
               ? 0
               : 1;
}
