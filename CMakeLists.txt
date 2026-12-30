cmake_minimum_required(VERSION 3.20)
project(habitat_alerts C)

# Modtopia's SDK is one header, carried in sdk/ (MIT), so this builds offline.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/sdk/include/modtopia/modtopia.h)
  message(FATAL_ERROR "sdk/include/modtopia/modtopia.h is missing")
endif()

if(WIN32)
  set(MOD_PLATFORM windows-x64)
elseif(APPLE)
  set(MOD_PLATFORM macos-arm64)
elseif(ANDROID)
  set(MOD_PLATFORM android-arm64)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
  set(MOD_PLATFORM linux-arm64)
else()
  set(MOD_PLATFORM linux-x64)
endif()

set(STAGE ${CMAKE_BINARY_DIR}/stage)
add_library(mod MODULE src/mod.c)
target_include_directories(mod PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/sdk/include ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(mod PROPERTIES PREFIX "" C_STANDARD 11 C_VISIBILITY_PRESET hidden
                      LIBRARY_OUTPUT_DIRECTORY ${STAGE}/bin/${MOD_PLATFORM} RUNTIME_OUTPUT_DIRECTORY ${STAGE}/bin/${MOD_PLATFORM})
foreach(cfg Debug Release RelWithDebInfo MinSizeRel)
  string(TOUPPER ${cfg} CFG)
  set_target_properties(mod PROPERTIES LIBRARY_OUTPUT_DIRECTORY_${CFG} ${STAGE}/bin/${MOD_PLATFORM} RUNTIME_OUTPUT_DIRECTORY_${CFG} ${STAGE}/bin/${MOD_PLATFORM})
endforeach()
if(MSVC OR CMAKE_C_SIMULATE_ID STREQUAL "MSVC")
  set_target_properties(mod PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
if(APPLE)
  add_custom_command(TARGET mod POST_BUILD COMMAND codesign -s - -f $<TARGET_FILE:mod>)
endif()
add_custom_command(TARGET mod POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/mod.toml ${STAGE}/mod.toml
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/README.md ${CMAKE_CURRENT_SOURCE_DIR}/LICENSE ${STAGE}
  COMMAND ${CMAKE_COMMAND} -E make_directory ${STAGE}/licenses
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/sdk/include/modtopia/LICENSE ${STAGE}/licenses/Modtopia-LICENSE)

find_package(Python3 3.11 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_custom_target(package_mod COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/pack.py ${STAGE} --out ${CMAKE_BINARY_DIR} DEPENDS mod)
endif()
