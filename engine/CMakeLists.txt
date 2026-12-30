cmake_minimum_required(VERSION 3.20)
project(quantariat LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Export compile commands for tooling (Ninja / Makefiles)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE QUANTARIAT_GIT_SHA
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT QUANTARIAT_GIT_SHA)
    set(QUANTARIAT_GIT_SHA "dev")
endif()
string(TIMESTAMP QUANTARIAT_BUILD_STAMP "%Y%m%d-%H%M%S")
string(TIMESTAMP QUANTARIAT_BUILD_TIME "%Y-%m-%d %H:%M:%S UTC" UTC)
set(QUANTARIAT_BUILD_ID "${QUANTARIAT_GIT_SHA}-${QUANTARIAT_BUILD_STAMP}")

find_package(SQLite3 REQUIRED)

set(QUANTARIAT_CORE_SOURCES
    src/core/Config.cpp
    src/core/Json.cpp
    src/core/Logger.cpp
    src/core/MarketHours.cpp
    src/core/SecretsStore.cpp
    src/storage/SqliteDatabase.cpp
    src/storage/Repositories.cpp
    src/data/YahooSource.cpp
    src/data/NewsSources.cpp
    src/data/OptionsSource.cpp
    src/data/UniverseManager.cpp
    src/algos/RRuntimeCheck.cpp
    src/algos/AlgoRegistry.cpp
    src/algos/AlgoRunner.cpp
    src/signal/SignalCombiner.cpp
    src/signal/RiskGuardrails.cpp
    src/broker/PaperBroker.cpp
    src/broker/PaperTradeExecutor.cpp
    src/daemon/Scheduler.cpp
    src/daemon/ProcessRunner.cpp
    src/daemon/LocalApiServer.cpp
    src/llm/CliLlmClient.cpp
    src/llm/LmStudioClient.cpp
    src/llm/PromptBuilder.cpp
    src/llm/LlmGate.cpp
    src/publish/SnapshotBuilder.cpp
    src/publish/GitSitePublisher.cpp
    src/broker/BrokerReconciler.cpp
    src/backtest/ValidationReport.cpp
    src/backtest/BacktestMetrics.cpp
    src/backtest/BacktestDriver.cpp
    src/backtest/BacktestEngine.cpp
    src/backtest/BacktestReportWriter.cpp
)

add_library(quantariat_core STATIC ${QUANTARIAT_CORE_SOURCES})

target_include_directories(quantariat_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_definitions(quantariat_core PUBLIC
    QUANTARIAT_BUILD_ID="${QUANTARIAT_BUILD_ID}"
    QUANTARIAT_BUILD_TIME="${QUANTARIAT_BUILD_TIME}"
)

if(TARGET SQLite3::SQLite3)
    target_link_libraries(quantariat_core PUBLIC SQLite3::SQLite3)
else()
    target_link_libraries(quantariat_core PUBLIC SQLite::SQLite3)
endif()

if(APPLE)
    target_link_libraries(quantariat_core PUBLIC
        "-framework CoreFoundation"
        "-framework Security"
    )
endif()

if(MSVC)
    target_compile_options(quantariat_core PRIVATE /W4 /WX-)
else()
    target_compile_options(quantariat_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(quantariat src/main.cpp)
target_link_libraries(quantariat PRIVATE quantariat_core)

if(MSVC)
    target_compile_options(quantariat PRIVATE /W4 /WX-)
else()
    target_compile_options(quantariat PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Nice Xcode organization when configured with -G Xcode
if(CMAKE_GENERATOR STREQUAL "Xcode")
    source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR}/src PREFIX "Source Files"
                 FILES ${QUANTARIAT_CORE_SOURCES} src/main.cpp)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(quantariat_tests_phase1 tests/test_phase1.cpp)
    target_link_libraries(quantariat_tests_phase1 PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_phase1 PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME phase1_unit_tests COMMAND quantariat_tests_phase1)

    add_executable(quantariat_tests_phase2 tests/test_phase2.cpp)
    target_link_libraries(quantariat_tests_phase2 PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_phase2 PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_definitions(quantariat_tests_phase2 PRIVATE
        QUANTARIAT_ALGOS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../algos")
    add_test(NAME phase2_unit_tests COMMAND quantariat_tests_phase2)

    add_executable(quantariat_tests_phase3 tests/test_phase3.cpp)
    target_link_libraries(quantariat_tests_phase3 PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_phase3 PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_definitions(quantariat_tests_phase3 PRIVATE
        QUANTARIAT_ALGOS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../algos")
    add_test(NAME phase3_unit_tests COMMAND quantariat_tests_phase3)

    add_executable(quantariat_tests_phase45 tests/test_phase45.cpp)
    target_link_libraries(quantariat_tests_phase45 PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_phase45 PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME phase45_unit_tests COMMAND quantariat_tests_phase45)

    add_executable(quantariat_tests_phase5 tests/test_phase5.cpp)
    target_link_libraries(quantariat_tests_phase5 PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_phase5 PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME phase5_unit_tests COMMAND quantariat_tests_phase5)

    add_executable(quantariat_tests_phase6 tests/test_phase6.cpp)
    target_link_libraries(quantariat_tests_phase6 PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_phase6 PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME phase6_unit_tests COMMAND quantariat_tests_phase6)

    add_executable(quantariat_tests_phase7 tests/test_phase7.cpp)
    target_link_libraries(quantariat_tests_phase7 PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_phase7 PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME phase7_unit_tests COMMAND quantariat_tests_phase7)

    add_executable(quantariat_tests_market_hours tests/test_market_hours.cpp)
    target_link_libraries(quantariat_tests_market_hours PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_market_hours PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME market_hours_unit_tests COMMAND quantariat_tests_market_hours)

    add_executable(quantariat_tests_news tests/test_news.cpp)
    target_link_libraries(quantariat_tests_news PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_news PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME news_unit_tests COMMAND quantariat_tests_news)

    add_executable(quantariat_tests_options tests/test_options.cpp)
    target_link_libraries(quantariat_tests_options PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_options PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME options_unit_tests COMMAND quantariat_tests_options)

    add_executable(quantariat_tests_backtest tests/test_backtest.cpp)
    target_link_libraries(quantariat_tests_backtest PRIVATE quantariat_core)
    target_compile_options(quantariat_tests_backtest PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_definitions(quantariat_tests_backtest PRIVATE
        QUANTARIAT_ALGOS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../algos")
    add_test(NAME backtest_unit_tests COMMAND quantariat_tests_backtest)
endif()

install(TARGETS quantariat RUNTIME DESTINATION bin)
