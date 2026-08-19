add_executable(orderbook_bench bench_main.cpp)
target_link_libraries(orderbook_bench
    PRIVATE orderbook_v2 benchmark::benchmark pthread)
target_include_directories(orderbook_bench PRIVATE ../core)
