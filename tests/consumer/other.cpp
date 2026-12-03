#include <gyldan/store/default_check.h>
#include <gyldan/store/store.h>

static_assert(gyldan::store::default_check ==
              (EXPECT_CHECKED ? gyldan::store::Checking::checked
                              : gyldan::store::Checking::unchecked));

bool other_translation_unit() {
    return gyldan::store::ObjectType::none().is_none();
}
