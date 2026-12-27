cmake_minimum_required(VERSION 3.21)
project(omanim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Svg Multimedia Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB omanim_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omanim_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(omanim_core STATIC ${omanim_sources})
target_include_directories(omanim_core PUBLIC src)
target_link_libraries(omanim_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Svg Qt6::Multimedia Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(omanim_core PUBLIC -Wall -Wextra)

add_executable(omanim src/main.cpp src/resources.qrc)
target_link_libraries(omanim PRIVATE omanim_core)

# The window test loads the real Main.qml, so the tests carry the resources.
enable_testing()
foreach(test omanim_tests scene_tests backend_tests)
  add_executable(${test} tests/${test}.cpp src/resources.qrc)
  target_link_libraries(${test} PRIVATE omanim_core Qt6::Test)
  add_test(NAME ${test} COMMAND ${test})
  set_tests_properties(${test} PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endforeach()
# The backend tests also exercise pipes and signals on the headless binary.
add_dependencies(backend_tests omanim)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS omanim RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/omanim.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/omanim.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omanim)
