cmake_minimum_required(VERSION 3.14)
project(OrderBook VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(orderbook
    src/order.cpp
    src/trade.cpp
    src/event.cpp
    src/command.cpp
    src/execution.cpp
    src/order_book.cpp
    src/feed.cpp
    src/pipeline.cpp
    src/microstructure.cpp
    src/anomaly.cpp
    src/adaptive_market_maker.cpp
    src/nl_summarizer.cpp
    src/execution_advisor.cpp
    src/order_slicer.cpp
)

target_include_directories(orderbook PUBLIC include)

add_executable(demo main.cpp)
target_link_libraries(demo PRIVATE orderbook)

add_executable(mm_demo src/mm_demo.cpp)
target_link_libraries(mm_demo PRIVATE orderbook)

add_executable(summarizer_demo src/summarizer_demo.cpp)
target_link_libraries(summarizer_demo PRIVATE orderbook)

# --- Web UI ---------------------------------------------------------------
# A tiny in-tree HTTP server and the JSON API over the engine. No external
# dependencies: winsock on Windows, BSD sockets elsewhere.
find_package(Threads REQUIRED)

add_library(webserver
    src/http_server.cpp
    src/web_app.cpp
    src/web_ui_html.cpp
)
target_include_directories(webserver PUBLIC include)
target_link_libraries(webserver PUBLIC orderbook Threads::Threads)
if(WIN32)
    target_link_libraries(webserver PUBLIC ws2_32)
endif()

add_executable(webapp src/web_main.cpp)
target_link_libraries(webapp PRIVATE webserver)

enable_testing()
add_executable(test_book test/test_book.cpp)
target_link_libraries(test_book PRIVATE orderbook)
add_test(NAME orderbook_tests COMMAND test_book)

add_executable(test_pipeline test/test_pipeline.cpp)
target_link_libraries(test_pipeline PRIVATE orderbook)
add_test(NAME pipeline_tests COMMAND test_pipeline)

add_executable(test_microstructure test/test_microstructure.cpp)
target_link_libraries(test_microstructure PRIVATE orderbook)
add_test(NAME microstructure_tests COMMAND test_microstructure)

add_executable(test_anomaly test/test_anomaly.cpp)
target_link_libraries(test_anomaly PRIVATE orderbook)
add_test(NAME anomaly_tests COMMAND test_anomaly)

add_executable(test_market_maker test/test_market_maker.cpp)
target_link_libraries(test_market_maker PRIVATE orderbook)
add_test(NAME market_maker_tests COMMAND test_market_maker)

add_executable(test_web test/test_web.cpp)
target_link_libraries(test_web PRIVATE webserver)
if(WIN32)
    target_link_libraries(test_web PRIVATE ws2_32)
endif()
add_test(NAME web_tests COMMAND test_web)

add_executable(test_nl_summarizer test/test_nl_summarizer.cpp)
target_link_libraries(test_nl_summarizer PRIVATE orderbook)
add_test(NAME nl_summarizer_tests COMMAND test_nl_summarizer)

add_executable(test_execution_advisor test/test_execution_advisor.cpp)
target_link_libraries(test_execution_advisor PRIVATE orderbook)
add_test(NAME execution_advisor_tests COMMAND test_execution_advisor)

add_executable(test_order_slicer test/test_order_slicer.cpp)
target_link_libraries(test_order_slicer PRIVATE orderbook)
add_test(NAME order_slicer_tests COMMAND test_order_slicer)
