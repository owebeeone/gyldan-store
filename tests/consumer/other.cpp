#include <gyldan/store/default_check.h>
#include <gyldan/store/store.h>

static_assert(gyldan::store::default_check == gyldan::store::Checking::checked);

bool other_translation_unit() {
    return gyldan::store::ObjectType::none().is_none();
}
