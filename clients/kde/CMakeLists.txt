# Freefall for KDE Plasma: a Kirigami window and tray icon over the brain
# (src/freefall) and the Linux client (clients/linux). README.md has the setup.
cmake_minimum_required(VERSION 3.22)
project(freefall-kde VERSION 0.3.1 LANGUAGES CXX)

set(QT_MIN_VERSION 6.6.0)
set(KF_MIN_VERSION 6.8.0)

find_package(ECM ${KF_MIN_VERSION} REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(ECMQmlModule)

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core DBus Gui Multimedia Network Qml Quick QuickControls2 Widgets)
find_package(KF6 ${KF_MIN_VERSION} REQUIRED COMPONENTS
    Config CoreAddons DBusAddons GlobalAccel I18n IconThemes StatusNotifierItem Wallet WindowSystem)
find_package(LayerShellQt REQUIRED) # the listening sign on Wayland
# Loaded from QML at run time.
find_package(KF6Kirigami ${KF_MIN_VERSION} REQUIRED)

# Where the brain and the Linux client are, recorded at build time as `make
# app` does on macOS. FREEFALL_BRAIN and FREEFALL_CLIENT override them.
get_filename_component(REPO "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(FREEFALL_BRAIN "${REPO}/.venv/bin/freefall" CACHE FILEPATH "The brain's freefall command")
set(FREEFALL_CLIENT "${REPO}/clients/target/release/freefall-linux" CACHE FILEPATH "The Linux client")

set(CMAKE_CXX_STANDARD 20)
add_definitions(-DTRANSLATION_DOMAIN="freefall-kde")

# Everything but the window: tested without a desktop.
add_library(freefallkde STATIC
    src/applog.cpp
    src/clientrun.cpp
    src/drawing.cpp
    src/drawings.cpp
    src/engine.cpp
    src/messages.cpp
    src/modellist.cpp
    src/recorder.cpp
    src/speechgate.cpp
    src/speechmodel.cpp
    src/steps.cpp
)
target_include_directories(freefallkde PUBLIC src)
target_link_libraries(freefallkde PUBLIC Qt6::Core Qt6::Gui Qt6::Multimedia Qt6::Network KF6::I18n)

add_executable(freefall-kde src/main.cpp src/app.cpp src/drawingitem.cpp src/keystore.cpp src/stayopen.cpp)
ecm_add_qml_module(freefall-kde URI ai.freefall.kde GENERATE_PLUGIN_SOURCE)
ecm_target_qml_sources(freefall-kde SOURCES
    src/qml/AnswerOverlay.qml
    src/qml/DoItRow.qml
    src/qml/DrawingsOverlay.qml
    src/qml/Main.qml
    src/qml/ConfirmCard.qml
    src/qml/ConsentCard.qml
    src/qml/ListeningSign.qml
    src/qml/MessageDelegate.qml
    src/qml/SettingsPage.qml
)
target_compile_definitions(freefall-kde PRIVATE
    FREEFALL_BRAIN="${FREEFALL_BRAIN}"
    FREEFALL_CLIENT="${FREEFALL_CLIENT}"
    FREEFALL_VERSION="${PROJECT_VERSION}"
)
target_link_libraries(freefall-kde PRIVATE
    freefallkde
    Qt6::DBus Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Widgets
    KF6::ConfigCore KF6::CoreAddons KF6::DBusAddons KF6::GlobalAccel KF6::I18nQml KF6::IconThemes
    KF6::StatusNotifierItem KF6::Wallet KF6::WindowSystem
    LayerShellQt::Interface
)

install(TARGETS freefall-kde ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(PROGRAMS ai.freefall.app.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES ../linux/packaging/freefall.svg
    DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps RENAME ai.freefall.app.svg)

if(BUILD_TESTING)
    find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Test)
    include(ECMAddTests)
    ecm_add_test(tests/kdetest.cpp TEST_NAME kdetest LINK_LIBRARIES freefallkde Qt6::Test)
    set_tests_properties(kdetest PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endif()
