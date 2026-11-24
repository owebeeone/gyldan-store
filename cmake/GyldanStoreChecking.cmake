# Test-only selection of store::default_check, the checking policy that storage templates
# (generations, object-table and the members built on them) use when a caller names none.
# Production builds always see include/gyldan/store/default_check.h, which selects checked.
include_guard(GLOBAL)

option(GYLDAN_TEST_UNCHECKED
    "Build test targets against unchecked default storage policies (tests only)" OFF)

# Selects the unchecked default for every target created after this call in the calling
# directory and its subdirectories, when GYLDAN_TEST_UNCHECKED is on. Call it at the top of a
# tests directory. Policies a test names explicitly are unaffected.
function(gyldan_test_default_check)
    if(GYLDAN_TEST_UNCHECKED)
        include_directories(BEFORE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/unchecked")
    endif()
endfunction()

# Selects the unchecked default for one target regardless of GYLDAN_TEST_UNCHECKED.
function(gyldan_unchecked_default target)
    target_include_directories(${target} BEFORE PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/unchecked")
endfunction()
