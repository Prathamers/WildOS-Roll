qt_add_executable(games_tests games_test.cpp)
target_link_libraries(games_tests PRIVATE games_interface Qt6::Test)
target_compile_definitions(games_tests PRIVATE GAMES_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME games_tests COMMAND games_tests)
set_tests_properties(games_tests PROPERTIES TIMEOUT 30
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
