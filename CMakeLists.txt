cmake_minimum_required(VERSION 3.20)
project(foo_out_cast CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)

set(BUILD_CXXLIBS OFF CACHE BOOL "" FORCE)
set(BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(INSTALL_MANPAGES OFF CACHE BOOL "" FORCE)
set(INSTALL_PKGCONFIG_MODULES OFF CACHE BOOL "" FORCE)
set(INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(WITH_OGG OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

set(GH_HOST "github.com")
set(FLAC_PATH "xiph/flac/archive/refs/tags/1.4.3.zip")

FetchContent_Declare(
    flac
    URL "https://${GH_HOST}/${FLAC_PATH}"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(flac)

file(GLOB PFC_SOURCES "pfc/*.cpp")
add_library(pfc STATIC ${PFC_SOURCES})
target_include_directories(pfc PUBLIC .)
target_compile_definitions(pfc PRIVATE UNICODE _UNICODE NOMINMAX)

file(GLOB FB2K_SDK_SOURCES "foobar2000/SDK/*.cpp")
add_library(foobar2000_SDK STATIC ${FB2K_SDK_SOURCES})
target_include_directories(foobar2000_SDK PUBLIC . foobar2000)
target_compile_definitions(foobar2000_SDK PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(foobar2000_SDK PUBLIC pfc)

file(GLOB FB2K_CLIENT_SOURCES "foobar2000/foobar2000_component_client/*.cpp")
add_library(foobar2000_component_client STATIC ${FB2K_CLIENT_SOURCES})
target_include_directories(foobar2000_component_client PUBLIC . foobar2000)
target_compile_definitions(foobar2000_component_client PRIVATE UNICODE _UNICODE NOMINMAX)

add_library(foo_out_cast SHARED
    src/main.cpp
    src/prefs.cpp
    src/mdns_discovery.cpp
    src/http_streamer.cpp
    src/cast_client.cpp
    src/output_chromecast.cpp
)

target_include_directories(foo_out_cast PRIVATE
    src
    .
    foobar2000
    ${flac_SOURCE_DIR}/include
)

target_compile_definitions(foo_out_cast PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    FLAC__NO_DLL
)

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(FB2K_SHARED_LIB "${CMAKE_CURRENT_SOURCE_DIR}/foobar2000/shared/shared-x64.lib")
else()
    set(FB2K_SHARED_LIB "${CMAKE_CURRENT_SOURCE_DIR}/foobar2000/shared/shared-Win32.lib")
endif()

target_link_libraries(foo_out_cast PRIVATE
    foobar2000_SDK
    foobar2000_component_client
    pfc
    FLAC
    ${FB2K_SHARED_LIB}
    ws2_32
    dnsapi
    secur32
    crypt32
    shlwapi
    winmm
)
