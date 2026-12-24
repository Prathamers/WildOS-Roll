# Omakade's tests of the engine. The ones that drive its own windows, its Omarchy plugin and
# its packaging are not here, since Games has none of those.
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# engine_test(<name> [SHARDS <count>] [TIMEOUT <seconds>] [ENVIRONMENT <VAR=value>...]
#             [LIBRARIES <targets>...] SOURCES <files>...)
function(engine_test name)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "SHARDS;TIMEOUT" "SOURCES;LIBRARIES;ENVIRONMENT")
  qt_add_executable(${name} ${arg_SOURCES})
  target_link_libraries(${name} PRIVATE omakade_core ${arg_LIBRARIES} Qt6::Test)
  target_compile_definitions(${name} PRIVATE
    OMAKADE_SOURCE_DIR="${PROJECT_SOURCE_DIR}/engine"
    OMAKADE_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
  set(names)
  if(arg_SHARDS)
    math(EXPR last "${arg_SHARDS} - 1")
    foreach(shard RANGE 0 ${last})
      add_test(NAME ${name}_${shard} COMMAND ${name} --test-shard=${shard})
      list(APPEND names ${name}_${shard})
    endforeach()
  else()
    add_test(NAME ${name} COMMAND ${name})
    set(names ${name})
  endif()
  set_tests_properties(${names} PROPERTIES TIMEOUT ${arg_TIMEOUT}
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1;${arg_ENVIRONMENT}")
endfunction()

engine_test(omakade_core_tests SHARDS 5 TIMEOUT 120 LIBRARIES Qt6::Gui SOURCES
  CoreTests.cpp CoreTests.h CoreTestsArtwork.cpp CoreTestsEmulators.cpp
  CoreTestsLaunchers.cpp CoreTestsLibrary.cpp CoreTestsSessions.cpp)
target_precompile_headers(omakade_core_tests PRIVATE <QDir> <QFile> <QFileInfo> <QJsonArray>
  <QJsonDocument> <QJsonObject> <QSqlDatabase> <QSqlQuery> <QString> <QStringList>
  <QTemporaryDir> <QtTest>)
add_dependencies(omakade_core_tests omakade-sessiond)
engine_test(omakade_game_mode_tests SHARDS 5 TIMEOUT 60 SOURCES GameModeTests.cpp)
engine_test(omakade_backup_recovery_tests TIMEOUT 60 SOURCES BackupRecoveryTests.cpp)
engine_test(omakade_xodus_tests TIMEOUT 30 SOURCES XodusTests.cpp)
engine_test(omakade_epic_launcher_tests TIMEOUT 30 SOURCES EpicLauncherTests.cpp)
engine_test(omakade_epic_achievements_tests TIMEOUT 30 SOURCES EpicAchievementsTests.cpp)
engine_test(omakade_protondb_tests TIMEOUT 30 SOURCES ProtonDbTests.cpp)
engine_test(omakade_automatic_launch_tests TIMEOUT 30 SOURCES AutomaticLaunchTests.cpp)
engine_test(omakade_save_backups_tests TIMEOUT 30 SOURCES SaveBackupsTests.cpp)
engine_test(omakade_save_set_tests TIMEOUT 60 SOURCES SaveSetTests.cpp)
engine_test(omakade_save_sync_tests TIMEOUT 60 SOURCES SaveSyncTests.cpp)
engine_test(omakade_romm_catalog_tests TIMEOUT 30 SOURCES RommCatalogTests.cpp)
engine_test(omakade_feature_workflow_tests TIMEOUT 60 SOURCES FeatureWorkflowTests.cpp)
engine_test(omakade_game_stop_tests TIMEOUT 30 SOURCES GameStopTests.cpp)
engine_test(omakade_game_stopper_tests TIMEOUT 30 SOURCES GameStopperTests.cpp)
engine_test(omakade_game_stop_service_tests TIMEOUT 60 SOURCES GameStopServiceTests.cpp)
engine_test(omakade_game_window_tagger_tests TIMEOUT 30 SOURCES GameWindowTaggerTests.cpp)
engine_test(omakade_release_hardening_tests TIMEOUT 90 SOURCES ReleaseHardeningTests.cpp
  ENVIRONMENT TZ=America/New_York)
engine_test(omakade_pause_safety_tests TIMEOUT 30 SOURCES PauseSafetyTests.cpp)
engine_test(omakade_highlight_tests TIMEOUT 90 LIBRARIES omakade_tracking SOURCES HighlightTests.cpp)
engine_test(omakade_parser_hardening_tests TIMEOUT 60 SOURCES ParserHardeningTests.cpp)
engine_test(omakade_stats_aggregation_tests TIMEOUT 60 SOURCES StatsAggregationTests.cpp
  ENVIRONMENT TZ=America/New_York)
engine_test(omakade_steam_recording_tests TIMEOUT 60 SOURCES SteamRecordingTests.cpp
  ENVIRONMENT TZ=America/New_York)
engine_test(omakade_guide_button_tests TIMEOUT 30 LIBRARIES omakade_guide SOURCES GuideButtonTests.cpp)
engine_test(omakade_ask_tests TIMEOUT 60 LIBRARIES omakade_guide_resident SOURCES AskTests.cpp)
engine_test(omakade_resident_guide_tests SHARDS 3 TIMEOUT 30 SOURCES ResidentGuideTests.cpp)
target_compile_definitions(omakade_resident_guide_tests PRIVATE
  OMAKADE_SESSIOND="$<TARGET_FILE:omakade-sessiond>"
  OMAKADE_APP="$<TARGET_FILE:omakade>"
  OMAKADE_VERSION="${PROJECT_VERSION}"
  OMAKADE_GUIDE_BUTTON="$<TARGET_FILE:omakade-guide-button>")
add_dependencies(omakade_resident_guide_tests omakade-sessiond omakade omakade-guide-button)

add_test(NAME omakade_sessiond_footprint COMMAND ${Python3_EXECUTABLE}
  ${CMAKE_CURRENT_SOURCE_DIR}/SessiondFootprintTests.py $<TARGET_FILE:omakade-sessiond>)
add_test(NAME omakade_headless_save_sync COMMAND ${Python3_EXECUTABLE}
  ${CMAKE_CURRENT_SOURCE_DIR}/HeadlessSaveSyncTests.py $<TARGET_FILE:omakade>)
set_tests_properties(omakade_headless_save_sync PROPERTIES RUN_SERIAL TRUE TIMEOUT 90)
