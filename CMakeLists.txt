cmake_minimum_required(VERSION 3.20)
project(AutoDimmer LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(autodimmer WIN32
        src/main.cc
        src/curve.cc
        src/system.cc
        src/worker.cc
        src/window.cc
        src/overlay.cc
        res/app.rc)

target_compile_definitions(autodimmer PRIVATE UNICODE _UNICODE)

target_link_libraries(autodimmer PRIVATE
        d3d11 dxgi wbemuuid ole32 oleaut32
        user32 shell32 gdi32 advapi32 dwmapi gdiplus)

target_link_options(autodimmer PRIVATE -municode)