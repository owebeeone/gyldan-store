# Override of store::default_check, the checking policy that storage templates
# (generations, object-table and the members built on them) use when a caller names none.
# By default, gyldan::store places cmake/unchecked before include/ in non-Debug configs
# (so Release builds default to Checking::unchecked and Debug builds default to
# Checking::checked).
include_guard(GLOBAL)

option(GYLDAN_TEST_UNCHECKED
    "Build test targets against unchecked default storage policies in all configs (tests only)" OFF)
option(GYLDAN_TEST_CHECKED
    "Build test targets against checked default storage policies in all configs (tests only)" OFF)

# Overrides the default policy for every target created after this call in the calling
# directory and its subdirectories. Call it at the top of a tests directory. Policies a
# test names explicitly are unaffected.
function(gyldan_test_default_check)
    if(GYLDAN_TEST_UNCHECKED AND GYLDAN_TEST_CHECKED)
        message(FATAL_ERROR "GYLDAN_TEST_UNCHECKED and GYLDAN_TEST_CHECKED cannot both be ON")
    endif()
    if(GYLDAN_TEST_UNCHECKED)
        include_directories(BEFORE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/unchecked")
    elseif(GYLDAN_TEST_CHECKED)
        if(EXISTS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include/gyldan/store/default_check.h")
            include_directories(BEFORE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include")
        else()
            include_directories(BEFORE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../include")
        endif()
    endif()
endfunction()

# Selects the unchecked default for one target regardless of GYLDAN_TEST_UNCHECKED.
function(gyldan_unchecked_default target)
    target_include_directories(${target} BEFORE PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/unchecked")
endfunction()
