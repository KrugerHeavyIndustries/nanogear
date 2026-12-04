set(nanogear_http_SRCS
    acceptor.cpp
    demultiplexer.cpp
    httpconnection.cpp
    httpmessage.cpp
    httpparser.cpp
    httpserver.cpp
    reactor.cpp
    resourceadapter.cpp
    socket.cpp
    threadpool.cpp
)

add_library(NanogearHTTPConnector SHARED ${nanogear_http_SRCS})

set_target_properties(NanogearHTTPConnector PROPERTIES
    VERSION ${NANOGEAR_MAJOR}.${NANOGEAR_MINOR}.${NANOGEAR_PATCH}
    SOVERSION ${NANOGEAR_MAJOR}
)

target_include_directories(NanogearHTTPConnector PUBLIC
    ${CMAKE_SOURCE_DIR}/src/core
    ${CMAKE_SOURCE_DIR}/src/connectors
)

find_package(Threads REQUIRED)
target_link_libraries(NanogearHTTPConnector PUBLIC Nanogear Threads::Threads)

# Install the library
install(TARGETS NanogearHTTPConnector
    LIBRARY DESTINATION lib
)

# Install header files
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/
    DESTINATION include/Nanogear/Connectors/HTTP
    FILES_MATCHING PATTERN *.h
    PATTERN tests EXCLUDE
)

add_subdirectory(tests)
