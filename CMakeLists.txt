cmake_minimum_required(VERSION 3.21)
project(omaread LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS
  Core Gui Widgets Network DBus Svg Test)
find_package(litehtml REQUIRED)
find_package(libzip REQUIRED)
find_package(pugixml REQUIRED)
find_package(SQLite3 REQUIRED)
find_library(WOFF2DEC_LIB woff2dec)
find_path(WOFF2_INCLUDE_DIR woff2/decode.h)

file(GLOB omaread_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omaread_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(omaread_core STATIC ${omaread_sources})
target_include_directories(omaread_core PUBLIC src)
target_link_libraries(omaread_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::DBus Qt6::Svg
  litehtml libzip::zip pugixml::pugixml SQLite3::SQLite3)
if(WOFF2DEC_LIB AND WOFF2_INCLUDE_DIR)
  target_include_directories(omaread_core PRIVATE ${WOFF2_INCLUDE_DIR})
  target_link_libraries(omaread_core PUBLIC ${WOFF2DEC_LIB})
  target_compile_definitions(omaread_core PRIVATE OMAREAD_HAS_WOFF2=1)
endif()
target_compile_options(omaread_core PUBLIC -Wall -Wextra)

add_executable(omaread src/main.cpp src/resources.qrc)
target_link_libraries(omaread PRIVATE omaread_core)

enable_testing()
add_executable(omaread_tests tests/omaread_tests.cpp src/resources.qrc)
target_link_libraries(omaread_tests PRIVATE omaread_core Qt6::Test)
add_test(NAME omaread_tests COMMAND omaread_tests)
set_tests_properties(omaread_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

include(GNUInstallDirs)
install(TARGETS omaread RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/omaread.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/omaread.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omaread)
