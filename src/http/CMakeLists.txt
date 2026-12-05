set(nanogear_http_SRCS
    nanogear/http/acceptor.cpp
    nanogear/http/demultiplexer.cpp
    nanogear/http/httpconnection.cpp
    nanogear/http/httpmessage.cpp
    nanogear/http/httpparser.cpp
    nanogear/http/httpserver.cpp
    nanogear/http/reactor.cpp
    nanogear/http/resourceadapter.cpp
    nanogear/http/socket.cpp
    nanogear/http/threadpool.cpp
)

add_library(nanogear_http SHARED ${nanogear_http_SRCS})
add_library(Nanogear::HTTP ALIAS nanogear_http)

set_target_properties(nanogear_http PROPERTIES
    OUTPUT_NAME NanogearHTTP
    EXPORT_NAME HTTP
    VERSION ${NANOGEAR_MAJOR}.${NANOGEAR_MINOR}.${NANOGEAR_PATCH}
    SOVERSION ${NANOGEAR_MAJOR}
)

# Headers are included as <nanogear/http/...>, in the tree and once installed.
target_include_directories(nanogear_http PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

find_package(Threads REQUIRED)
target_link_libraries(nanogear_http PUBLIC Nanogear::Core Threads::Threads)

install(TARGETS nanogear_http EXPORT NanogearTargets
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY nanogear
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN *.h
)

add_subdirectory(tests)
