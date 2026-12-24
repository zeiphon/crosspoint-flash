# Same declaration as test/plugin_event_budget, so the first one wins either way:
# ArduinoJson 7.4.2 as pinned in platformio.ini, headers only.
FetchContent_Declare(arduinojson GIT_REPOSITORY https://github.com/bblanchon/ArduinoJson.git GIT_TAG v7.4.2
                     SOURCE_SUBDIR no-build)
FetchContent_MakeAvailable(arduinojson)
add_library(flashcards_arduinojson INTERFACE)
target_include_directories(flashcards_arduinojson SYSTEM INTERFACE ${arduinojson_SOURCE_DIR}/src)

add_executable(FlashcardsTest
  FlashcardStoreTest.cpp
  FlashcardSyncTest.cpp
  ${REPO_ROOT}/src/flashcards/FlashcardBridge.cpp
  ${REPO_ROOT}/src/flashcards/FlashcardStore.cpp
  ${REPO_ROOT}/src/flashcards/FlashcardSync.cpp
)
target_include_directories(FlashcardsTest PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/stubs
  ${REPO_ROOT}/lib/Memory
  ${REPO_ROOT}/src
)
target_link_libraries(FlashcardsTest PRIVATE crosspoint_test_common flashcards_arduinojson GTest::gtest_main)
gtest_discover_tests(FlashcardsTest)
