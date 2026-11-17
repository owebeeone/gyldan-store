#include <gyldan/store/store.h>

bool other_translation_unit() {
    return gyldan::store::ObjectType::none().is_none();
}
