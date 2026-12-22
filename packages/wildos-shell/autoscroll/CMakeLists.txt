# Pressing the mouse wheel down scrolls as the mouse moves, as on Windows.
find_package(ECM 6.0 REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH} ${ECM_FIND_MODULE_DIR})
find_package(Qt6 6.8 REQUIRED COMPONENTS DBus Gui Quick Widgets)
find_package(KWin 6.3 REQUIRED)

add_library(wildos_autoscroll MODULE main.cpp autoscroll.cpp autoscroll.h middleclicks.cpp middleclicks.h)
set_target_properties(wildos_autoscroll PROPERTIES AUTOMOC ON PREFIX "")
target_link_libraries(wildos_autoscroll PRIVATE KWin::kwin Qt6::Core Qt6::Gui Qt6::DBus)

install(TARGETS wildos_autoscroll LIBRARY DESTINATION ${QT6_INSTALL_PLUGINS}/kwin/plugins)
