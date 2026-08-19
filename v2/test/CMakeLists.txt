add_executable(orderbook_tests test_orderbook.cpp)
target_link_libraries(orderbook_tests
    PRIVATE orderbook_v2 GTest::gtest_main pthread)
target_include_directories(orderbook_tests PRIVATE ../core)

include(GoogleTest)
gtest_discover_tests(orderbook_tests)
