cmake_minimum_required(VERSION 3.18)
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)

# PolluxOS desktop: ONE cmake tree so dui's dependency machinery runs once.
# Splitting the components into separate projects made each one build its own
# copy of Skia (dui's DUI_DEPS_CONFIGURED guard is a CMake GLOBAL property, which
# only spans a single tree).
project(polluxdesk CXX)

# Skia ships C sources (expat, libpng, ...); without C they get compiled by the
# C++ driver and fail on implicit void* conversions.
enable_language(C)

get_filename_component(DUI_SRC_ROOT_DIR "${CMAKE_CURRENT_LIST_DIR}/../dui/" ABSOLUTE)

# Reuse the Skia already built by the dui build tree instead of rebuilding it
# here. dui's own cmake skips regeneration when libskia.a is already present.
set(_pd_dui_build "${CMAKE_CURRENT_LIST_DIR}/../../build/dui")
set(DUI_BUILD_SKIA_FROM_SOURCE OFF CACHE BOOL "" FORCE)
set(DUI_SKIA_LIB_PATH "${_pd_dui_build}/lib/release" CACHE PATH "" FORCE)
set(DUI_SKIA_LIB_PATH_RELEASE "${_pd_dui_build}/lib/release" CACHE PATH "" FORCE)

include("${DUI_SRC_ROOT_DIR}/cmake/dui_common.cmake")

# Point straight at the dui build tree's libraries instead of copying or
# symlinking them into this one: nothing here regenerates Skia anyway, and a
# link into our own tree would have to be redone whenever a path changes.
if(NOT EXISTS "${DUI_SKIA_LIB_PATH_RELEASE}/libskia.a")
    message(FATAL_ERROR
        "Skia was not found at ${DUI_SKIA_LIB_PATH_RELEASE}.\n"
        "Build dui first (it is the tree that builds Skia), or point "
        "DUI_BUILD_DIR at a dui build tree that has lib/release/libskia.a.")
endif()

# `dui` itself is already built in the dui tree; this tree builds only the
# desktop executables that link against it.
link_directories("${_pd_dui_build}/lib" "${_pd_dui_build}/lib/release")
if(NOT DEFINED EPOLL_SHIM_LIBRARY AND EXISTS "/usr/local/lib/libepoll-shim.so")
    set(EPOLL_SHIM_LIBRARY "/usr/local/lib/libepoll-shim.so")
endif()

foreach(component launcher shell apps files settings activity wifi spotlight disks space docs spotfix whiteboard compositor)
    add_subdirectory(${component})
endforeach()

# Documentation is installed with the desktop so Help works without a source
# checkout. The docs browser resolves ../share/doc/polluxos from its binary.
get_filename_component(_pd_repo_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(EXISTS "${_pd_repo_root}/README.md")
    install(FILES
        "${_pd_repo_root}/README.md"
        "${_pd_repo_root}/CHANGELOG.md"
        "${_pd_repo_root}/CONTRIBUTING.md"
        "${_pd_repo_root}/SECURITY.md"
        "${_pd_repo_root}/AGENTS.md"
        DESTINATION share/doc/polluxos)
    install(DIRECTORY "${_pd_repo_root}/docs"
        DESTINATION share/doc/polluxos
        PATTERN "archive" EXCLUDE)
endif()
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../dui/README.md")
    install(FILES "${CMAKE_CURRENT_LIST_DIR}/../dui/README.md"
        DESTINATION share/doc/polluxos/dui)
endif()
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../dui/docs")
    # JSON audit ledgers stay in the source tree; the installed Help browser
    # only renders the Markdown manual.
    install(DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/../dui/docs"
        DESTINATION share/doc/polluxos/dui
        PATTERN "*.json" EXCLUDE)
endif()
