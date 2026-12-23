cmake_minimum_required(VERSION 3.25)
project(wildos-settings VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(GNUInstallDirs)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets DBus Network Qml Quick QuickControls2 PrintSupport)
find_package(KF6KCMUtils REQUIRED)
find_package(KF6Config REQUIRED)
find_package(KF6Archive REQUIRED)
find_package(Qt6Svg 6.8 REQUIRED)
find_package(KF6CoreAddons REQUIRED)
find_package(KF6Service REQUIRED)
find_package(KF6I18n REQUIRED)
find_package(KF6ColorScheme REQUIRED)
find_package(KF6Sonnet REQUIRED)
find_package(KF6Screen REQUIRED)
find_package(KF6NetworkManagerQt REQUIRED)
find_package(KF6GlobalAccel REQUIRED)
find_package(KF6GuiAddons REQUIRED)
find_package(KF6WindowSystem REQUIRED)
find_package(packagekitqt6 REQUIRED)
find_package(Cups REQUIRED)
find_package(SDL2 2.0.16 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0)
pkg_check_modules(PWQUALITY REQUIRED IMPORTED_TARGET pwquality)
pkg_check_modules(UDEV REQUIRED IMPORTED_TARGET libudev)
find_package(PolkitQt6-1 REQUIRED)

qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(wildos-settings src/main.cpp)
target_compile_definitions(wildos-settings PRIVATE WILDOS_SETTINGS_VERSION="${PROJECT_VERSION}")

file(GLOB_RECURSE QML_SOURCES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} qml/*.qml)
set_source_files_properties(qml/components/Metrics.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/components/Pages.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/components/Navigator.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/components/Format.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/components/Protection.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/components/HistoryWords.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/components/WhatsNew.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/components/SoundNames.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/troubleshoot/Problems.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(qml/protect/ProtectSetup.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(wildos-settings
    URI WildOS.Settings
    QML_FILES ${QML_SOURCES}
    SOURCES
        src/kcmhost.cpp src/kcmhost.h
        src/system.cpp src/system.h
        src/wallpaperpair.cpp src/wallpaperpair.h
        src/themes.cpp src/themes.h
        src/updates.cpp src/updates.h
        src/pccheck.cpp src/pccheck.h
        src/pcstate.cpp src/pcstate.h
        src/flatpakupdates.cpp src/flatpakupdates.h
        src/appsmodel.cpp src/appsmodel.h
        src/windowsapps.cpp src/windowsapps.h
        src/windowsmode.cpp src/windowsmode.h
        src/windowsusb.cpp src/windowsusb.h
        src/processor.cpp src/processor.h
        src/compat32.cpp src/compat32.h
        src/windowsgames.cpp src/windowsgames.h
        src/graphics.cpp src/graphics.h
        src/anticheat.cpp src/anticheat.h
        src/wifidriver.cpp src/wifidriver.h
        src/driverkey.cpp src/driverkey.h
        src/xboxadapter.cpp src/xboxadapter.h
        src/facetimecamera.cpp src/facetimecamera.h
        src/typingmethods.h
        src/inputdevices.cpp src/inputdevices.h
        src/defaultapps.cpp src/defaultapps.h
        src/clock.cpp src/clock.h
        src/nightschedule.cpp src/nightschedule.h
        src/suntimes.cpp src/suntimes.h
        src/securetime.cpp src/securetime.h
        src/startupapps.cpp src/startupapps.h
        src/keyboard.cpp src/keyboard.h
        src/printers.cpp src/printers.h
        src/pdfprinter.cpp src/pdfprinter.h
        src/users.cpp src/users.h
        src/fingerprint.cpp src/fingerprint.h
        src/pin.cpp src/pin.h
        src/securitykeys.cpp src/securitykeys.h
        src/passwordcheck.cpp src/passwordcheck.h
        src/language.cpp src/language.h
        src/appaccess.cpp src/appaccess.h
        src/poweroptions.cpp src/poweroptions.h
        src/appnotifications.cpp src/appnotifications.h
        src/desktops.cpp src/desktops.h
        src/arranging.cpp src/arranging.h
        src/edgewidgets.cpp src/edgewidgets.h
        src/clipboardhistory.cpp src/clipboardhistory.h
        src/gestures.cpp src/gestures.h
        src/shortcuts.cpp src/shortcuts.h
        src/autoplay.cpp src/autoplay.h
        src/gamecontrollers.cpp src/gamecontrollers.h
        src/thunderbolt.cpp src/thunderbolt.h
        src/spelling.cpp src/spelling.h
        src/fonts.cpp src/fonts.h
        src/protectpc.cpp src/protectpc.h
        src/protectprint.cpp src/protectprint.h
        src/printdialog.cpp src/printdialog.h
        src/display.cpp src/display.h
        src/monitorcontrol.cpp src/monitorcontrol.h
        src/filesearch.cpp src/filesearch.h
        src/activityhistory.cpp src/activityhistory.h
        src/olderapps.cpp src/olderapps.h
        src/network.cpp src/network.h src/netshared.h
        src/soundtheme.cpp src/soundtheme.h
        src/accessibility.cpp src/accessibility.h
        src/osklangs.cpp src/osklangs.h
        src/recovery.cpp src/recovery.h
        src/backuprewind.cpp src/backuprewind.h
        src/startupdisk.cpp src/startupdisk.h
        src/phonelink.cpp src/phonelink.h
        src/mirror.cpp src/mirror.h
        src/freespace.cpp src/freespace.h
        src/storagescan.cpp src/storagescan.h
        src/osbuild.cpp src/osbuild.h
        src/storageusage.cpp src/storageusage.h
        src/savememory.cpp src/savememory.h
        src/firewall.cpp src/firewall.h
        src/advanced.cpp src/advanced.h
        src/history.cpp src/history.h
        src/devices.cpp src/devices.h
        src/accesscore.cpp src/accesscore.h
        src/speechvoices.cpp src/speechvoices.h
)

target_include_directories(wildos-settings PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# Fingerprint setup's print, Fluent UI System Icons' fingerprint_48_regular
# exactly as Microsoft publishes it (MIT, data/fluent/LICENSE).
qt_add_resources(wildos-settings "fluent"
    PREFIX "/fluent"
    BASE data/fluent
    FILES data/fluent/fingerprint_48_regular.svg
)

target_link_libraries(wildos-settings PRIVATE
    Qt6::Widgets Qt6::DBus Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::PrintSupport
    KF6::KCMUtils KF6::KCMUtilsQuick KF6::ConfigCore KF6::CoreAddons KF6::Service KF6::I18n KF6::ColorScheme KF6::SonnetCore
    KF6::WindowSystem
    KF6::GlobalAccel KF6::GuiAddons
    KF6::Screen
    KF6::NetworkManagerQt
    PK::packagekitqt6
    Cups::Cups
    SDL2::SDL2
    PkgConfig::GLIB
    PkgConfig::PWQUALITY
    PkgConfig::UDEV
    PolkitQt6-1::Agent PolkitQt6-1::Core
    util
)

# The Storage page's scanner against a tree made by the test, and About's
# build number against a made-up dpkg status file, and the installed
# pointer themes Accessibility offers, where a PDF printer's files go, the
# pair of wallpapers for light and dark mode, and what Fix a problem makes
# of broken states:
# cmake -DWILDOS_SETTINGS_TESTS=ON, then ctest.
option(WILDOS_SETTINGS_TESTS "Build the unit tests" OFF)
if(WILDOS_SETTINGS_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
    qt_add_executable(storagescan-test tests/storagescan_test.cpp src/storagescan.cpp)
    target_include_directories(storagescan-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(storagescan-test PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME storagescan COMMAND storagescan-test)

    qt_add_executable(osbuild-test tests/osbuild_test.cpp src/osbuild.cpp)
    target_include_directories(osbuild-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(osbuild-test PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME osbuild COMMAND osbuild-test)

    qt_add_executable(addresswatch-test tests/addresswatch_test.cpp src/networkd/addresswatch.cpp)
    target_include_directories(addresswatch-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/networkd)
    target_link_libraries(addresswatch-test PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME addresswatch COMMAND addresswatch-test)

    qt_add_executable(pcstate-test tests/pcstate_test.cpp src/pcstate.cpp)
    target_include_directories(pcstate-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(pcstate-test PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME pcstate COMMAND pcstate-test)

    qt_add_executable(suntimes-test tests/suntimes_test.cpp src/suntimes.cpp)
    target_include_directories(suntimes-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(suntimes-test PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME suntimes COMMAND suntimes-test)

    qt_add_executable(pointerthemes-test tests/pointerthemes_test.cpp src/accesscore.cpp src/osklangs.cpp)
    target_include_directories(pointerthemes-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(pointerthemes-test PRIVATE Qt6::Core Qt6::Gui Qt6::DBus Qt6::Test KF6::ConfigCore)
    add_test(NAME pointerthemes COMMAND pointerthemes-test)

    qt_add_executable(pdfprinter-test tests/pdfprinter_test.cpp src/pdfprinter.cpp)
    target_include_directories(pdfprinter-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(pdfprinter-test PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME pdfprinter COMMAND pdfprinter-test)

    qt_add_executable(wallpaperpair-test tests/wallpaperpair_test.cpp src/wallpaperpair.cpp)
    target_include_directories(wallpaperpair-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(wallpaperpair-test PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Test KF6::ConfigCore)
    add_test(NAME wallpaperpair COMMAND wallpaperpair-test)
endif()

install(TARGETS wildos-settings RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/org.wildos.settings.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
# The helpers are looked up by these exact paths (polkit pins the update
# helper to it), so they do not follow the distribution's libexec layout.
install(PROGRAMS data/settings-update-policy data/settings-users data/settings-locale data/settings-protection data/settings-firewall data/settings-firewall-off data/settings-history data/settings-devices data/settings-network data/settings-cpu-threads data/settings-thunderbolt data/settings-32bit data/settings-game-overlay data/steam-overlay data/settings-gamescope data/settings-graphics-driver data/driver-key data/settings-anticheat data/settings-game-ready data/settings-steam data/anticheat-check data/settings-wifi-driver data/settings-xbox-adapter data/settings-facetime-camera data/settings-input-method data/graphics-driver-trial data/graphics-driver-fallback data/nvidia-kernel-check data/settings-brave-spelling data/settings-fingerprint data/settings-fingerprint-key data/settings-security-keys data/settings-free-space data/settings-advanced data/advanced-protection-apply data/settings-time-source data/settings-update-schedule data/updates-background data/settings-update-keep data/settings-update-repair data/sign-in-notices data/video-background DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
# "Set as Wallpaper" on a video in Files.
install(FILES data/org.wildos.video-background.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/kio/servicemenus)
install(FILES data/fingerprint-key-readers DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos-settings)
install(FILES data/org.wildos.settings.policy DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions)
# Not in polkit's own folder: settings-32bit links it in while Steam and
# 32-bit apps are on.
install(FILES data/50-wildos-gamemode.rules DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos/gamemode)
# Privacy and security > Advanced protection: the hooks settings-advanced
# runs for the choices Settings carries out itself, and the services behind
# them. Other packages add hooks of their own to the same folder.
install(PROGRAMS data/advanced-protection.d/usb_locked data/advanced-protection.d/radios_idle_off data/advanced-protection.d/dns
    data/advanced-protection.d/dns_provider data/advanced-protection.d/dns_strict data/advanced-protection.d/vpn_only
    DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/wildos/advanced-protection.d)
install(PROGRAMS data/wildos-radios-idle DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
install(FILES data/wildos-usb-lock.service data/wildos-radios-idle.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
install(FILES data/wildos-advanced-session.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/user)
# Updates in the background (updates-background): installing Wild OS
# updates by themselves when chosen, checking when the screen is locked, learning active hours, restarting
# while nobody is signed in, and a pause that apt's daily check and the
# automatic security updates both obey.
install(FILES data/wildos-auto-update.service data/wildos-auto-update.timer data/wildos-active-hours.service data/wildos-active-hours.timer
    data/wildos-update-restart.service data/wildos-update-restart.timer data/wildos-away-update.service
    DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
install(FILES data/updates-paused.conf DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system/apt-daily.service.d RENAME wildos-pause.conf)
install(FILES data/updates-paused.conf DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system/apt-daily-upgrade.service.d RENAME wildos-pause.conf)
install(FILES data/50-wildos-away-update.rules DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/rules.d)
# Opened from About > Credits. Not under /usr/share/doc, which the ISO
# leaves out.
install(FILES data/fluent/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos-settings/licences RENAME fluent-ui-system-icons.txt)

# The automatic theme runs in every session and must not pull in the
# Settings app's QML and KCM dependencies.
qt_add_executable(wildos-auto-theme src/autotheme/main.cpp src/autotheme/sun.h src/wallpaperpair.cpp src/wallpaperpair.h)
target_include_directories(wildos-auto-theme PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(wildos-auto-theme PRIVATE Qt6::Core Qt6::Gui Qt6::DBus KF6::ConfigCore)
install(TARGETS wildos-auto-theme RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/org.wildos.auto-theme.desktop DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/xdg/autostart)
# The accessibility shortcuts: a service in every session and the switches
# the lock and sign-in screens run. It shares AccessCore with Settings so a
# shortcut and its switch do the same thing.
qt_add_executable(wildos-access src/access/main.cpp src/access/osklanguages.cpp src/access/osklanguages.h src/access/typingfollower.cpp src/access/typingfollower.h src/typingmethods.h src/osklangs.cpp src/osklangs.h src/accesscore.cpp src/accesscore.h)
target_include_directories(wildos-access PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(wildos-access PRIVATE Qt6::Core Qt6::Gui Qt6::DBus KF6::ConfigCore KF6::GlobalAccel)
install(TARGETS wildos-access RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/org.wildos.access.desktop DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/xdg/autostart)
# How Fcitx 5 behaves once a Wild OS typing method brings it in: copied into
# the person's own Fcitx settings then (typingfollower.cpp), never put in
# /etc/xdg, where it took the switching keys and tray icon from anyone who
# set up Fcitx themselves. Keeping KDE's layout list to itself (#79) and the
# look of its list of words help everyone, so those are system-wide.
install(FILES data/fcitx5/config DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos/fcitx5)
install(FILES data/fcitx5/conf/wayland.conf data/fcitx5/conf/classicui.conf DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/xdg/fcitx5/conf)
install(DIRECTORY data/fcitx5/themes/wildos-light data/fcitx5/themes/wildos-dark
    DESTINATION ${CMAKE_INSTALL_DATADIR}/fcitx5/themes)
# Lotus's own unit stays as upstream wrote it; Wild OS's limits go beside it.
install(FILES data/fcitx5-lotus-server-hardening.conf DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system/fcitx5-lotus-server@.service.d
    RENAME 50-wildos-hardening.conf)
# The on-screen keyboard's language key (over Maliit's own, see debian/preinst)
# and the handler for the settings link its language menu opens.
install(FILES data/maliit/LanguageKey.qml DESTINATION ${CMAKE_INSTALL_LIBDIR}/maliit/keyboard2/qml/keys)
install(FILES data/org.wildos.settings-link.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
# Hands Typing's spelling languages to Brave, from Settings and once a session.
qt_add_executable(wildos-brave-spelling src/bravespelling/main.cpp)
target_link_libraries(wildos-brave-spelling PRIVATE Qt6::Core KF6::SonnetCore)
install(TARGETS wildos-brave-spelling RUNTIME DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
install(FILES data/org.wildos.brave-spelling.desktop DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/xdg/autostart)
# Turns a Windows pointer, pointer pack or picture into the "Your own"
# pointer theme, and copies it to the sign-in screen for greeter-access. A
# process of its own, so an untrusted file can never take Settings down.
qt_add_executable(pointer-import src/pointerimport/main.cpp src/pointerimport/wincursor.cpp src/pointerimport/xcursor.cpp src/pointerimport/cursor.h)
target_link_libraries(pointer-import PRIVATE Qt6::Gui Qt6::Svg KF6::Archive)
install(TARGETS pointer-import RUNTIME DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
# Mono audio: a PipeWire filter run as its own user service.
install(FILES data/wildos-mono-audio.conf DESTINATION ${CMAKE_INSTALL_DATADIR}/pipewire)
install(FILES data/wildos-mono-audio.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/user)
# Loads the firewall for a Strict or Maximum protection level at start-up.
install(FILES data/wildos-protection.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
install(FILES data/wildos-firewall-modules.conf DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/modules-load.d RENAME wildos-firewall.conf)
# System > History's records: brought up to date every hour and whenever
# the page opens (settings-history).
install(FILES data/wildos-history.socket data/wildos-history@.service data/wildos-history.service data/wildos-history.timer
    DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
# Free up space's Tidy up automatically, switched on per person from
# Settings with systemctl --user.
install(FILES data/wildos-free-space.service data/wildos-free-space.timer
    DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/user)
# Save memory, switched on per person from Settings > Power > Memory.
install(FILES data/wildos-save-memory.service data/wildos-save-memory.timer
    DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/user)
install(PROGRAMS data/wildos-save-memory DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
# New accounts get Save memory chosen by how much memory the PC has; the
# skel marker keeps accounts from before this update as they were.
install(PROGRAMS data/wildos-save-memory-first-run DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
install(FILES data/wildos-save-memory-first-run.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/user)
install(FILES data/save-memory-auto DESTINATION /etc/skel/.config/wildos)
# The first start-up after NVIDIA's driver is installed: back to the open
# driver when no desktop appears (graphics-driver-trial).
install(FILES data/wildos-graphics-driver-trial.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
# NVIDIA's driver installed but unable to load (Secure Boot key not approved):
# the open driver for this start-up, and the key asked for again.
install(FILES data/wildos-driver-key.service data/wildos-graphics-driver-fallback.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
# What root did while nobody was signed in (the trial putting the open
# driver back, the 32-bit repair below), told at the next sign-in.
install(FILES data/org.wildos.sign-in-notices.desktop DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/xdg/autostart)
# Steam and 32-bit apps switched on but the start-up menu never rebuilt:
# rebuilt at the next start-up (settings-32bit repair).
install(FILES data/wildos-32bit-repair.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
# NVIDIA's driver rebuilt for a new kernel if dkms left it out: after the
# kernel installs, and at start-up before the sign-in screen.
install(FILES data/wildos-nvidia-kernel-check.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
install(PROGRAMS data/zz-wildos-nvidia DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/kernel/postinst.d)
# System > Devices: the kernel's firmware complaints and the drives' own
# health checks, which only root can read (settings-devices).
install(FILES data/wildos-devices.socket data/wildos-devices@.service
    DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
install(FILES data/fprintd-wildos-history.conf DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system/fprintd.service.d
    RENAME wildos-history.conf)
# Printer drivers from the internet the first time a printer needs one
# (printer-driver): before and after CUPS's own set-up of a plugged-in
# printer, and from Printers and scanners for one added by hand.
install(PROGRAMS data/printer-driver DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
install(FILES data/printer-drivers.tsv data/printer-catalogue.tsv DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos)
install(FILES data/configure-printer-wildos.conf DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system/configure-printer@.service.d
    RENAME wildos-printer-driver.conf)
install(FILES data/71-wildos-printers.rules DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/udev/rules.d)
# Firmware and vendor drivers from the internet for the hardware a PC has
# (driver-check), a minute after start-up and when a device is plugged in.
install(PROGRAMS data/driver-check data/system-language DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
install(FILES data/firmware-packages.tsv data/nvidia-supported.ids data/nvidia-branches.tsv DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos)
# NVIDIA's key for its own Debian 13 repository (fingerprint 0218 2E60 104F
# CDC2 6EAE 1B85 97A5 D4CB 8793 F200), for settings-graphics-driver nvidia-own.
install(FILES data/nvidia-debian13.gpg DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos/nvidia)
install(FILES data/wildos-driver-check.service data/wildos-driver-check.timer data/wildos-language.path data/wildos-language.service data/wildos-language-packs.service data/wildos-language-packs.timer DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
# The spelling dictionaries each language needs (system-language).
install(FILES data/10-spelling.tsv DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos/language-packs.d)
install(FILES data/72-wildos-driver-check.rules DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/udev/rules.d)

# The root half of Advanced network settings and the firewall: encrypted DNS
# for each new network, the VPN kill switch, loading the firewall again as
# networks change and keeping the list of what it blocked. A system
# service, so it carries none of the Settings app's QML or KDE dependencies.
qt_add_executable(wildos-network src/networkd/main.cpp src/networkd/blocked.cpp src/networkd/blocked.h
    src/networkd/addresswatch.cpp src/networkd/addresswatch.h src/networkd/noaddress.cpp src/networkd/noaddress.h src/netshared.h)
target_include_directories(wildos-network PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(wildos-network PRIVATE Qt6::Core Qt6::DBus Qt6::Network)
install(TARGETS wildos-network RUNTIME DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
install(FILES data/wildos-network.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
install(FILES data/org.wildos.Network.conf DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/system.d)
install(FILES data/90-wildos-network.conf DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/NetworkManager/conf.d)
install(FILES data/60-wildos-resolved.conf DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/resolved.conf.d)

# Translations: i18n/<package>_<lang>.ts, compiled to .qm and loaded by
# WildOS.UI for the language chosen in Settings.
find_package(Qt6 REQUIRED COMPONENTS LinguistTools)
file(GLOB TS_FILES ${CMAKE_CURRENT_SOURCE_DIR}/i18n/*.ts)
set(QM_FILES)
foreach(ts ${TS_FILES})
    get_filename_component(name ${ts} NAME_WE)
    set(qm ${CMAKE_CURRENT_BINARY_DIR}/i18n/${name}.qm)
    add_custom_command(OUTPUT ${qm}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/i18n
        COMMAND Qt6::lrelease -silent ${ts} -qm ${qm}
        DEPENDS ${ts} VERBATIM)
    list(APPEND QM_FILES ${qm})
endforeach()
add_custom_target(translations ALL DEPENDS ${QM_FILES})
install(FILES ${QM_FILES} DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos/translations)
