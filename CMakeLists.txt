cmake_minimum_required(VERSION 4.2)

project(wii-web-tools LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(netkit REQUIRED)
find_package(nlohmann_json REQUIRED)

add_executable(wii-web-tools
        src/main.cpp
        src/sha256.cpp
        src/dol_builder.cpp
        src/dol.cpp
        src/banner_renderer.cpp
)

target_include_directories(wii-web-tools PRIVATE
        include
)

target_link_libraries(wii-web-tools PRIVATE
        netkit::netkit
        nlohmann_json::nlohmann_json
)

netkit_copy_dll(wii-web-tools)