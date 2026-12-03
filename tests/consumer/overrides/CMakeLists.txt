set(GYLDAN_TEST_CHECKED ON)
set(GYLDAN_TEST_UNCHECKED OFF)
gyldan_test_default_check()

add_library(store_test_checked OBJECT ../other.cpp)
target_link_libraries(store_test_checked PRIVATE gyldan::store)
target_compile_definitions(store_test_checked PRIVATE EXPECT_CHECKED=1)

add_library(store_test_unchecked OBJECT ../other.cpp)
target_link_libraries(store_test_unchecked PRIVATE gyldan::store)
target_compile_definitions(store_test_unchecked PRIVATE EXPECT_CHECKED=0)
gyldan_unchecked_default(store_test_unchecked)
