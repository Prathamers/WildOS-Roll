# Resource bundles compiled into the binaries. Included from src/CMakeLists.txt, where the
# targets are created, rather than added as a subdirectory.

qt_add_resources(omakade_core "omakade_native_ports"
  PREFIX "/ports"
  BASE "${CMAKE_CURRENT_LIST_DIR}"
  FILES
    "${CMAKE_CURRENT_LIST_DIR}/native-ports.json"
)

# A function so the console art test bundles exactly the same files.
function(omakade_add_console_art target)
  file(GLOB console_art CONFIGURE_DEPENDS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/consoles/cards/*.webp")
  qt_add_resources(${target} "omakade_consoles"
    PREFIX "/consoles"
    BASE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/consoles/cards"
    FILES ${console_art}
  )
endfunction()
omakade_add_console_art(omakade_app)
