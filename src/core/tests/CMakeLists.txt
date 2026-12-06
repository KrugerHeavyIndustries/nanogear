if (${WITH_TESTS})
    add_executable(nanogear_tests
        test_representation.cpp
        test_clientinfo.cpp
        test_logger.cpp
        test_directoryresource.cpp
    )

    target_link_libraries(nanogear_tests PRIVATE Nanogear::Core doctest::doctest_with_main)

    add_test(NAME nanogear_tests COMMAND nanogear_tests -ltc)
endif (${WITH_TESTS})
