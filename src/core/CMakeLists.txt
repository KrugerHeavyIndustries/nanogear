set(nanogear_core_SRCS
    nanogear/datetime.cpp
    nanogear/datetimeformat.cpp
    nanogear/datetimeformatter.cpp
    nanogear/numberformatter.cpp
    nanogear/path.cpp
    nanogear/file.cpp
    nanogear/timestamp.cpp
    nanogear/stringtokenizer.cpp
    nanogear/timespan.cpp
    nanogear/directoryiterator.cpp
    nanogear/directoryresource.cpp
    nanogear/method.cpp
    nanogear/textcodec.cpp
    nanogear/protocol.cpp
    nanogear/representation.cpp
    nanogear/resource.cpp
    nanogear/router.cpp
    nanogear/status.cpp
    nanogear/mimetype.cpp
    nanogear/application.cpp
    nanogear/logger.cpp
)

add_library(nanogear_core SHARED ${nanogear_core_SRCS})
add_library(Nanogear::Core ALIAS nanogear_core)

set_target_properties(nanogear_core PROPERTIES
    OUTPUT_NAME Nanogear
    EXPORT_NAME Core
    VERSION ${NANOGEAR_MAJOR}.${NANOGEAR_MINOR}.${NANOGEAR_PATCH}
    SOVERSION ${NANOGEAR_MAJOR}
)

# Headers are included as <nanogear/...>, in the tree and once installed.
target_include_directories(nanogear_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(nanogear_core PRIVATE ${Libmagic_INCLUDE_DIR})

find_package(Threads REQUIRED)
target_link_libraries(nanogear_core PRIVATE ${Libmagic_LIBRARY})
target_link_libraries(nanogear_core PUBLIC Threads::Threads fmt::fmt)

install(TARGETS nanogear_core EXPORT NanogearTargets
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY nanogear
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN *.h
)

add_subdirectory(tests)
