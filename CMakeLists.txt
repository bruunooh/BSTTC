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
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

target_sources(${CMAKE_PROJECT_NAME} PRIVATE src/plugin-main.cpp)

if(NOT WIN32)
  message(FATAL_ERROR "BSTTC supports Windows only")
endif()

target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE winhttp crypt32)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

target_link_libraries(
  ${CMAKE_PROJECT_NAME}
  PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Core Qt6::Gui Qt6::Widgets
)

target_compile_features(${CMAKE_PROJECT_NAME} PRIVATE cxx_std_17)

# Control Flow Guard
target_compile_options(${CMAKE_PROJECT_NAME} PRIVATE /guard:cf)
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE /guard:cf)

# Keep the build path, which contains the user name, out of the DLL
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE /PDBALTPATH:bsttc.pdb)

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
