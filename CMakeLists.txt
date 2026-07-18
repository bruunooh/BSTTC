cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)
set(BSTTC_TWITCH_CLIENT_ID "9l3pt8eksobtkodm0rcwvvu6g6xug7" CACHE STRING "Twitch application Client ID used for one-button OAuth")

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
find_package(obs-frontend-api REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Widgets)

target_sources(${CMAKE_PROJECT_NAME} PRIVATE src/plugin-main.cpp)

set(WEBVIEW2_SDK_DIR "" CACHE PATH "Path to extracted Microsoft.Web.WebView2 NuGet package")

if(WIN32)
  if(NOT WEBVIEW2_SDK_DIR AND DEFINED ENV{WEBVIEW2_SDK_DIR})
    set(WEBVIEW2_SDK_DIR "$ENV{WEBVIEW2_SDK_DIR}")
  endif()

  if(NOT WEBVIEW2_SDK_DIR)
    message(FATAL_ERROR "WEBVIEW2_SDK_DIR must point to the extracted Microsoft.Web.WebView2 package")
  endif()

  set(WEBVIEW2_INCLUDE_DIR "${WEBVIEW2_SDK_DIR}/build/native/include")
  set(WEBVIEW2_LIBRARY "${WEBVIEW2_SDK_DIR}/build/native/x64/WebView2Loader.dll.lib")

  if(NOT EXISTS "${WEBVIEW2_INCLUDE_DIR}/WebView2.h")
    message(FATAL_ERROR "WebView2.h not found at ${WEBVIEW2_INCLUDE_DIR}")
  endif()

  if(NOT EXISTS "${WEBVIEW2_LIBRARY}")
    message(FATAL_ERROR "WebView2 loader import library not found at ${WEBVIEW2_LIBRARY}")
  endif()

  target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE "${WEBVIEW2_INCLUDE_DIR}")
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE "${WEBVIEW2_LIBRARY}" ole32)
  target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

target_link_libraries(
  ${CMAKE_PROJECT_NAME}
  PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Core Qt6::Gui Qt6::Network Qt6::Widgets
)

target_compile_features(${CMAKE_PROJECT_NAME} PRIVATE cxx_std_17)

set_target_properties(
  ${CMAKE_PROJECT_NAME}
  PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
)

target_compile_definitions(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    PROJECT_VERSION="${PROJECT_VERSION}"
    BSTTC_TWITCH_CLIENT_ID="${BSTTC_TWITCH_CLIENT_ID}"
)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
