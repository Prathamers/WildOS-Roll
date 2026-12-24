# The interface: the WildOS.Games QML module and the C++ behind it. Included from
# engine/src/CMakeLists.txt, where omakade_app is created, because Qt builds a QML module
# correctly only from the directory that made its target.

add_library(games_interface STATIC
  "${CMAKE_CURRENT_LIST_DIR}/src/artcolour.cpp" "${CMAKE_CURRENT_LIST_DIR}/src/artcolour.h"
  "${CMAKE_CURRENT_LIST_DIR}/src/enginewords.h"
  "${CMAKE_CURRENT_LIST_DIR}/src/gameshelves.cpp" "${CMAKE_CURRENT_LIST_DIR}/src/gameshelves.h"
  "${CMAKE_CURRENT_LIST_DIR}/src/logoart.cpp" "${CMAKE_CURRENT_LIST_DIR}/src/logoart.h"
  "${CMAKE_CURRENT_LIST_DIR}/src/steamwatch.cpp" "${CMAKE_CURRENT_LIST_DIR}/src/steamwatch.h"
  "${CMAKE_CURRENT_LIST_DIR}/src/storetext.cpp" "${CMAKE_CURRENT_LIST_DIR}/src/storetext.h"
)
target_include_directories(games_interface PUBLIC "${CMAKE_CURRENT_LIST_DIR}/src")
target_link_libraries(games_interface PUBLIC omakade_core)
target_compile_options(games_interface PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(omakade_app PUBLIC games_interface)

file(GLOB games_qml CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/qml/*.qml")
set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/qml/Say.qml" PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
foreach(file IN LISTS games_qml)
  get_filename_component(name "${file}" NAME)
  set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()

qt_add_qml_module(omakade_app
  URI WildOS.Games
  VERSION 1.0
  OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/WildOS/Games"
  QML_FILES ${games_qml}
)

# Sunshine lists Games with a picture drawn from the app's own icon.
qt_add_resources(omakade_app "games_icon"
  PREFIX "/icons"
  BASE "${PROJECT_SOURCE_DIR}/data"
  FILES "${PROJECT_SOURCE_DIR}/data/wildos-games.svg"
)
