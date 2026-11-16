#include <gyldan/store/store.h>
struct Record {
    static constexpr auto store_type = gyldan::store::ObjectType::named("consumer");
    gyldan::base::Fixed<gyldan::base::WireU64> value{};
};
bool other_translation_unit();
int main() {
    gyldan::store::PlainStore store;
    auto tx = store.begin();
    auto ref = gyldan::store::PlainStore::ref<Record>::create(tx, [](Record& record) {
        record.value = std::uint64_t{23};
    }).ref;
    auto view = store.publish(std::move(tx));
    return ref.read(view).value.value() == 23 && other_translation_unit() ? 0 : 1;
}
