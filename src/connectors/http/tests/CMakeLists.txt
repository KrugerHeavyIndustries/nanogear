if (${WITH_TESTS})
    add_executable(nanogear_http_tests
        test_parser.cpp
        test_reactor.cpp
        test_server.cpp
        test_resourceadapter.cpp
    )

    target_link_libraries(nanogear_http_tests PRIVATE NanogearHTTPConnector doctest::doctest_with_main)

    add_test(NAME nanogear_http_tests COMMAND nanogear_http_tests)
endif (${WITH_TESTS})
