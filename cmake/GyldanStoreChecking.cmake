# Test-only overrides of the default checking policy exported by gyldan::store.
include_guard(GLOBAL)

option(GYLDAN_TEST_UNCHECKED
    "Build test targets against unchecked default storage policies (tests only)" OFF)
option(GYLDAN_TEST_CHECKED
    "Build test targets against checked default storage policies (tests only)" OFF)

# Call from a test directory to apply the override there and in its subsequent
# subdirectories. Explicit template policies are unchanged.
function(gyldan_test_default_check)
    if(GYLDAN_TEST_UNCHECKED AND GYLDAN_TEST_CHECKED)
        message(FATAL_ERROR "GYLDAN_TEST_UNCHECKED and GYLDAN_TEST_CHECKED cannot both be ON")
    elseif(GYLDAN_TEST_UNCHECKED)
        include_directories(BEFORE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/unchecked")
    elseif(GYLDAN_TEST_CHECKED)
        include_directories(BEFORE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/checked")
    endif()
endfunction()

# Selects the unchecked default for one target regardless of the test options.
function(gyldan_unchecked_default target)
    # An installed unchecked policy path may be treated as a system include,
    # so prepending that path cannot reliably override the checked test path.
    target_compile_definitions(${target} PRIVATE GYLDAN_STORE_TEST_FORCE_UNCHECKED)
endfunction()
