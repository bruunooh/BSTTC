cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
find_package(obs-frontend-api REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Core Widgets)

target_sources(${CMAKE_PROJECT_NAME} PRIVATE src/plugin-main.cpp)

file(
  GLOB_RECURSE
  BSTTC_OBS_BROWSER_PANEL_HEADERS
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/.deps/*/frontend/browser-panel.hpp"
  "${CMAKE_CURRENT_BINARY_DIR}/../.deps/*/frontend/browser-panel.hpp"
)

if(BSTTC_OBS_BROWSER_PANEL_HEADERS)
  list(GET BSTTC_OBS_BROWSER_PANEL_HEADERS 0 BSTTC_OBS_BROWSER_PANEL_HEADER)
  get_filename_component(BSTTC_OBS_FRONTEND_DIR "${BSTTC_OBS_BROWSER_PANEL_HEADER}" DIRECTORY)
  target_include_directories(
    ${CMAKE_PROJECT_NAME}
    PRIVATE "${BSTTC_OBS_FRONTEND_DIR}" "${BSTTC_OBS_FRONTEND_DIR}/docks"
  )
  message(STATUS "BSTTC using OBS frontend headers from ${BSTTC_OBS_FRONTEND_DIR}")
else()
  message(FATAL_ERROR "Could not find OBS frontend/browser-panel.hpp in downloaded OBS sources")
endif()

target_link_libraries(
  ${CMAKE_PROJECT_NAME}
  PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Core Qt6::Widgets
)

target_compile_features(${CMAKE_PROJECT_NAME} PRIVATE cxx_std_17)

set_target_properties(
  ${CMAKE_PROJECT_NAME}
  PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
)

target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE PROJECT_VERSION="${PROJECT_VERSION}")

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
