# Keep the C++ flags and dependency settings local to the regex engine.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
set(BUILD_SHARED_LIBS OFF)
set(ABSL_BUILD_TESTING OFF)
set(ABSL_ENABLE_INSTALL OFF)
set(ABSL_MSVC_STATIC_RUNTIME ON)
set(RE2_INSTALL OFF)
set(RE2_BUILD_TESTING OFF)
if(MSVC)
    string(APPEND CMAKE_CXX_FLAGS_RELEASE " /O1 /Ob2")
    if(TINTA_LTO)
        string(APPEND CMAKE_CXX_FLAGS_RELEASE " /GL")
    endif()
endif()

# Short binary paths for MSBuild. Exclude unused Abseil libraries from ALL.
FetchContent_Declare(abseil
    URL https://codeload.github.com/abseil/abseil-cpp/tar.gz/refs/tags/20260817.0
    URL_HASH SHA256=f7e05179df39c45434cad433f5783840bb3788ef322976f9138bc6b72b3a107d
    SOURCE_SUBDIR built-by-tinta)
FetchContent_Declare(re2
    URL https://codeload.github.com/google/re2/tar.gz/refs/tags/2026-12-08
    URL_HASH SHA256=d1f900f69d85bf46f5c3245b447d19f1830cc0d965bc8a5554545489d5244e0e
    SOURCE_SUBDIR built-by-tinta)
FetchContent_MakeAvailable(abseil re2)
add_subdirectory("${abseil_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/a" EXCLUDE_FROM_ALL)
add_subdirectory("${re2_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/r" EXCLUDE_FROM_ALL)

add_library(tinta_regex STATIC ../../src/regex_search.cpp)
target_include_directories(tinta_regex PRIVATE ../../include)
target_link_libraries(tinta_regex PRIVATE re2::re2)

# The single-file distribution carries both dependency licenses.
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/licenses.rc" CONTENT
    "RE2_LICENSE RCDATA \"${re2_SOURCE_DIR}/LICENSE\"\nABSEIL_LICENSE RCDATA \"${abseil_SOURCE_DIR}/LICENSE\"\n")
