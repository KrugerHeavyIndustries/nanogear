cmake_minimum_required(VERSION 3.14)
project(nanogear CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CMAKE_SOURCE_DIR}/cmake/modules")
include(NanogearVersion)
include(GNUInstallDirs)

message(STATUS "This is Nanogear ${NANOGEAR_MAJOR}.${NANOGEAR_MINOR}.${NANOGEAR_PATCH}")

option(WITH_EXAMPLES "WITH_EXAMPLES" OFF)
option(WITH_TESTS "WITH_TESTS" ON)

find_package(Libmagic REQUIRED)

#
# {fmt}: positional formatting for logging. Use an installed copy if there is
# one, otherwise fetch it.
#
find_package(fmt 10 QUIET)
if (NOT fmt_FOUND)
    message(STATUS "fmt not found, fetching it")
    include(FetchContent)
    FetchContent_Declare(
        fmt
        GIT_REPOSITORY https://github.com/fmtlib/fmt.git
        GIT_TAG 12.2.0
    )
    set(FMT_INSTALL ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(fmt)
    # Linked into the shared Nanogear library.
    set_target_properties(fmt PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif (NOT fmt_FOUND)

if (${WITH_TESTS})
    include(FetchContent)
    FetchContent_Declare(
        doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG v2.4.11
        OVERRIDE_FIND_PACKAGE
    )
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
    set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE) # test-only, never installed
    FetchContent_MakeAvailable(doctest)
    enable_testing()
endif (${WITH_TESTS})

#
# Build documentation if doxygen and graphviz are found
#
find_package(Doxygen)
if (DOXYGEN_FOUND AND DOXYGEN_DOT_FOUND)
    message(STATUS "Use the 'apidocs' target to build documentation")
    add_subdirectory(docs)
else (DOXYGEN_FOUND AND DOXYGEN_DOT_FOUND)
    message(STATUS "You will need both doxygen and graphviz 'dot' to build documentation")
endif (DOXYGEN_FOUND AND DOXYGEN_DOT_FOUND)


#
# Pedantic mode
# Enable all warnings and treat them as errors
#
if (${PEDANTIC})
    if (${CMAKE_COMPILER_IS_GNUCC} OR ${CMAKE_COMPILER_IS_GNUCXX})
        message(STATUS "-- Pedantic mode enabled for GCC compiler")
        add_definitions(-W -Wall -pedantic -Werror)
    else (${CMAKE_COMPILER_IS_GNUCC} OR ${CMAKE_COMPILER_IS_GNUCXX})
        message(STATUS "-- Unable to find a supported compiler")
    endif (${CMAKE_COMPILER_IS_GNUCC} OR ${CMAKE_COMPILER_IS_GNUCXX})
else (${PEDANTIC})
    message(STATUS "Pedantic mode is NOT enabled")
    message(STATUS "  If you are a developer you are strongly encouraged to activate")
    message(STATUS "  the pedantic mode")
endif (${PEDANTIC})


#
# Continue build
#
add_subdirectory(src)

#
# CMake package, so an installed Nanogear can be used with
#   find_package(Nanogear REQUIRED COMPONENTS HTTP)
#   target_link_libraries(myapp Nanogear::HTTP)
#
include(CMakePackageConfigHelpers)
set(NANOGEAR_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/Nanogear)
install(EXPORT NanogearTargets
    NAMESPACE Nanogear::
    DESTINATION ${NANOGEAR_CMAKE_DIR}
)
configure_package_config_file(cmake/NanogearConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/NanogearConfig.cmake
    INSTALL_DESTINATION ${NANOGEAR_CMAKE_DIR}
)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/NanogearConfigVersion.cmake
    VERSION ${NANOGEAR_MAJOR}.${NANOGEAR_MINOR}.${NANOGEAR_PATCH}
    COMPATIBILITY SameMinorVersion
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/NanogearConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/NanogearConfigVersion.cmake
    DESTINATION ${NANOGEAR_CMAKE_DIR}
)

if (${WITH_EXAMPLES})
    add_subdirectory(examples)
endif (${WITH_EXAMPLES})
