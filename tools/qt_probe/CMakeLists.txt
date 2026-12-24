cmake_minimum_required(VERSION 3.16)
project(VoxKeyQtPackageProbe LANGUAGES CXX)
find_package(Qt5 5.15 REQUIRED COMPONENTS Core Gui Widgets Sql)
add_executable(qt-package-probe main.cpp)
target_link_libraries(qt-package-probe PRIVATE Qt5::Core Qt5::Gui Qt5::Widgets Qt5::Sql)

if(WIN32)
 target_link_libraries(qt-package-probe PRIVATE user32)
endif()
