cmake_minimum_required(VERSION 3.22)
project(AppearanceStudio LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# By default the repository builds against its pinned copy of the public
# Cabbird SDK headers (third_party/cabbird-sdk) so it can be cloned and built
# anywhere. Set APPEARANCE_STUDIO_USE_INSTALLED_SDK=ON to build against an
# installed CabbirdSDK CMake package instead (see README).
option(APPEARANCE_STUDIO_USE_INSTALLED_SDK "Build against an installed CabbirdSDK package" OFF)

if(APPEARANCE_STUDIO_USE_INSTALLED_SDK)
    find_package(CabbirdSDK 1 CONFIG REQUIRED)
else()
    add_library(cabbird_sdk_vendored INTERFACE)
    add_library(Cabbird::sdk ALIAS cabbird_sdk_vendored)
    target_include_directories(cabbird_sdk_vendored INTERFACE
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cabbird-sdk/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
    target_compile_features(cabbird_sdk_vendored INTERFACE cxx_std_20)
    include(cmake/CabbirdPlugin.cmake)
endif()

set(plugin_manifest "${CMAKE_CURRENT_SOURCE_DIR}/plugins/AppearanceStudio/manifest.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${plugin_manifest}")
file(READ "${plugin_manifest}" plugin_manifest_json)
foreach(field IN ITEMS id name author version)
    string(JSON PLUGIN_${field} GET "${plugin_manifest_json}" ${field})
    string(REPLACE "\\" "\\\\" PLUGIN_${field} "${PLUGIN_${field}}")
    string(REPLACE "\"" "\\\"" PLUGIN_${field} "${PLUGIN_${field}}")
endforeach()
configure_file(cmake/plugin_metadata.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/plugin_metadata.hpp" @ONLY)

set(plugin_sources
    plugins/AppearanceStudio/plugin.cpp
    plugins/AppearanceStudio/runtime.cpp
    plugins/AppearanceStudio/world.cpp
    plugins/AppearanceStudio/world_dorm.cpp
    plugins/AppearanceStudio/world_wardrobe.cpp)

cabbird_add_plugin(AppearanceStudio
    SOURCES ${plugin_sources}
    MANIFEST "${plugin_manifest}"
    PACKAGE_NAME AppearanceStudio
    OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/packages/AppearanceStudio")

target_include_directories(AppearanceStudio PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cabbird-sdk/include")
if(MSVC)
    target_compile_options(AppearanceStudio PRIVATE /utf-8)
else()
    # Non-MSVC toolchains (clang / MinGW) need two adjustments for a host-loadable
    # plugin: the SDK's SEH guards require -fms-extensions, and the MinGW CRT's
    # empty static-TLS placeholder must be cleared from the linked image because
    # Cabbird's manual mapper rejects loader-managed static TLS.
    target_compile_options(AppearanceStudio PRIVATE -fms-extensions -Wno-c++11-narrowing)
    target_compile_definitions(AppearanceStudio PRIVATE UNICODE _UNICODE)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_custom_command(TARGET AppearanceStudio POST_BUILD
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/strip-static-tls.py" "$<TARGET_FILE:AppearanceStudio>"
            VERBATIM)
    else()
        message(WARNING "Python 3 not found: clear the PE TLS directory of the built plugin.dll with tools/strip-static-tls.py before loading it in Cabbird")
    endif()
endif()
