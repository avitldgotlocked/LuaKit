cmake_minimum_required(VERSION 3.16)

file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/include/luakit/core.h LUAKIT_VERSION_LINE
     REGEX "^#define LUAKIT_VERSION_STRING \"[0-9.]+\"")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" LUAKIT_VERSION "${LUAKIT_VERSION_LINE}")

project(LuaKit VERSION ${LUAKIT_VERSION} LANGUAGES C)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(CMAKE_BUILD_TYPE Release)
endif()
include(GNUInstallDirs)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(LUAKIT_TOP ON)
else()
  set(LUAKIT_TOP OFF)
endif()
if(WIN32)
  set(LUAKIT_FETCH_DEFAULT ON)
else()
  set(LUAKIT_FETCH_DEFAULT OFF)
endif()
option(LUAKIT_SHARED "Build LuaKit as a shared library instead of a static one" OFF)
option(LUAKIT_INSTALL "Install headers, library, CMake package and luakit.pc" ${LUAKIT_TOP})
set(LUAKIT_LUA_TARGET "" CACHE STRING "Existing CMake target that provides Lua")
set(LUAKIT_LUA_SOURCE "" CACHE PATH "Lua source tree to compile into LuaKit")
set(LUAKIT_LUA_DIR "" CACHE PATH "Lua prefix to use instead of pkg-config")
option(LUAKIT_LUA_FETCH "Download Lua and compile it into LuaKit" ${LUAKIT_FETCH_DEFAULT})
set(LUAKIT_LUA_URL "https://www.lua.org/ftp/lua-5.5.1.tar.gz" CACHE STRING
    "Lua source archive for LUAKIT_LUA_FETCH")
set(LUAKIT_LUA_SHA256 "1c4b4068d67061f2a2231ad2b5422e77acea1487ea9890f6320af614f4373dce"
    CACHE STRING "SHA-256 of LUAKIT_LUA_URL")

set(LUAKIT_WARNINGS -Wall -Wextra -Wno-missing-field-initializers)
set(LUAKIT_PC_REQUIRES "")
set(LUAKIT_PC_LIBS "")
set(LUAKIT_PC_CFLAGS "")
set(LUAKIT_LUA_MODULE "")
set(LUAKIT_LUA_BUILT OFF)
set(LUAKIT_LUA_EXPORT OFF)
if(WIN32)
  set(LUAKIT_SYSTEM_LIBS "")
else()
  set(LUAKIT_SYSTEM_LIBS m ${CMAKE_DL_LIBS})
endif()

if(LUAKIT_LUA_TARGET)
  if(NOT TARGET ${LUAKIT_LUA_TARGET})
    message(FATAL_ERROR "LUAKIT_LUA_TARGET: no target named ${LUAKIT_LUA_TARGET}")
  endif()
  if(LUAKIT_INSTALL)
    message(FATAL_ERROR "LUAKIT_INSTALL cannot be used with LUAKIT_LUA_TARGET")
  endif()
  set(luakit_lua_link ${LUAKIT_LUA_TARGET})
  message(STATUS "LuaKit: Lua from target ${LUAKIT_LUA_TARGET}")
elseif(LUAKIT_LUA_SOURCE OR (LUAKIT_LUA_FETCH AND NOT LUAKIT_LUA_DIR))
  if(LUAKIT_SHARED)
    message(FATAL_ERROR "a shared LuaKit needs an external Lua (LUAKIT_LUA_DIR or pkg-config)")
  endif()
  if(NOT LUAKIT_LUA_SOURCE)
    include(FetchContent)
    if(POLICY CMP0135)
      cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(luakit_lua_source URL ${LUAKIT_LUA_URL}
                         URL_HASH SHA256=${LUAKIT_LUA_SHA256})
    FetchContent_GetProperties(luakit_lua_source)
    if(NOT luakit_lua_source_POPULATED)
      FetchContent_Populate(luakit_lua_source)
    endif()
    set(luakit_lua_root ${luakit_lua_source_SOURCE_DIR})
    message(STATUS "LuaKit: Lua compiled in, from ${LUAKIT_LUA_URL}")
  else()
    set(luakit_lua_root ${LUAKIT_LUA_SOURCE})
    message(STATUS "LuaKit: Lua compiled in, from ${LUAKIT_LUA_SOURCE}")
  endif()
  if(EXISTS ${luakit_lua_root}/src/lua.h)
    set(luakit_lua_src ${luakit_lua_root}/src)
  elseif(EXISTS ${luakit_lua_root}/lua.h)
    set(luakit_lua_src ${luakit_lua_root})
  else()
    message(FATAL_ERROR "no lua.h in ${luakit_lua_root} or its src/")
  endif()
  file(GLOB luakit_lua_files ${luakit_lua_src}/*.c)
  list(REMOVE_ITEM luakit_lua_files ${luakit_lua_src}/lua.c ${luakit_lua_src}/luac.c
       ${luakit_lua_src}/onelua.c)
  add_library(luakit_lua STATIC ${luakit_lua_files})
  set_target_properties(luakit_lua PROPERTIES
    EXPORT_NAME Lua
    OUTPUT_NAME luakit_lua
    C_STANDARD 99
    POSITION_INDEPENDENT_CODE ON)
  target_include_directories(luakit_lua PUBLIC
    $<BUILD_INTERFACE:${luakit_lua_src}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/luakit/lua>)
  if(WIN32)
    target_compile_definitions(luakit_lua PRIVATE LUAKIT_W32_REDIRECT)
    if(MSVC)
      target_compile_definitions(luakit_lua PRIVATE _CRT_SECURE_NO_WARNINGS)
      target_compile_options(luakit_lua PRIVATE
        /FI${CMAKE_CURRENT_SOURCE_DIR}/src/win32_utf8.h)
    else()
      target_compile_options(luakit_lua PRIVATE
        -include ${CMAKE_CURRENT_SOURCE_DIR}/src/win32_utf8.h)
    endif()
  else()
    target_compile_definitions(luakit_lua PRIVATE LUA_USE_POSIX LUA_USE_DLOPEN)
  endif()
  if(MINGW)
    target_compile_definitions(luakit_lua PRIVATE __USE_MINGW_ANSI_STDIO=1)
  endif()
  target_link_libraries(luakit_lua PUBLIC ${LUAKIT_SYSTEM_LIBS})
  set(luakit_lua_link luakit_lua)
  set(LUAKIT_LUA_BUILT ON)
  set(LUAKIT_LUA_EXPORT ON)
  set(LUAKIT_PC_LIBS " -lluakit_lua")
  if(NOT WIN32)
    string(APPEND LUAKIT_PC_LIBS " -lm")
  endif()
  set(LUAKIT_PC_CFLAGS " -I\${includedir}/luakit/lua")
elseif(LUAKIT_LUA_DIR)
  find_path(LUAKIT_LUA_INCLUDE lua.h PATHS ${LUAKIT_LUA_DIR}/include NO_DEFAULT_PATH)
  find_library(LUAKIT_LUA_LIBRARY NAMES lua lua5.5 lua55 lua5.4 lua54
               PATHS ${LUAKIT_LUA_DIR}/lib NO_DEFAULT_PATH)
  if(NOT LUAKIT_LUA_INCLUDE OR NOT LUAKIT_LUA_LIBRARY)
    message(FATAL_ERROR "no include/lua.h and lib/liblua under ${LUAKIT_LUA_DIR}")
  endif()
  add_library(luakit_lua INTERFACE)
  target_include_directories(luakit_lua INTERFACE ${LUAKIT_LUA_INCLUDE})
  target_link_libraries(luakit_lua INTERFACE ${LUAKIT_LUA_LIBRARY} ${LUAKIT_SYSTEM_LIBS})
  set_target_properties(luakit_lua PROPERTIES EXPORT_NAME Lua)
  set(luakit_lua_link luakit_lua)
  set(LUAKIT_LUA_EXPORT ON)
  set(LUAKIT_PC_LIBS " ${LUAKIT_LUA_LIBRARY}")
  if(NOT WIN32)
    string(APPEND LUAKIT_PC_LIBS " -lm")
  endif()
  set(LUAKIT_PC_CFLAGS " -I${LUAKIT_LUA_INCLUDE}")
  message(STATUS "LuaKit: Lua from ${LUAKIT_LUA_DIR}")
else()
  find_package(PkgConfig REQUIRED)
  pkg_search_module(LUAKIT_LUA REQUIRED IMPORTED_TARGET
                    lua>=5.4 lua5.5 lua5.4 lua-5.5 lua-5.4)
  set(luakit_lua_link PkgConfig::LUAKIT_LUA)
  set(LUAKIT_LUA_MODULE "${LUAKIT_LUA_MODULE_NAME}")
  set(LUAKIT_PC_REQUIRES "${LUAKIT_LUA_MODULE_NAME}")
  message(STATUS "LuaKit: Lua from pkg-config module ${LUAKIT_LUA_MODULE_NAME}")
endif()

set(LUAKIT_SOURCES
  src/core.c
  src/bindings.c
  src/store.c
  src/config.c
  src/events.c
  src/theme.c
  src/plugin.c
  src/version.c
  src/platform.c
)

if(LUAKIT_SHARED)
  add_library(luakit SHARED ${LUAKIT_SOURCES})
  target_compile_definitions(luakit PUBLIC LUAKIT_DLL PRIVATE LUAKIT_BUILDING)
  if(WIN32)
    string(APPEND LUAKIT_PC_CFLAGS " -DLUAKIT_DLL")
  endif()
else()
  add_library(luakit STATIC ${LUAKIT_SOURCES})
endif()
add_library(LuaKit::LuaKit ALIAS luakit)
set_target_properties(luakit PROPERTIES
  EXPORT_NAME LuaKit
  C_STANDARD 99
  C_STANDARD_REQUIRED ON
  POSITION_INDEPENDENT_CODE ON
  C_VISIBILITY_PRESET hidden
  VERSION ${PROJECT_VERSION}
  SOVERSION ${PROJECT_VERSION_MAJOR})
target_include_directories(luakit
  PUBLIC $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>
  PRIVATE src)
target_link_libraries(luakit PUBLIC ${luakit_lua_link})
target_compile_options(luakit PRIVATE ${LUAKIT_WARNINGS})
if(MINGW)
  target_compile_definitions(luakit PRIVATE __USE_MINGW_ANSI_STDIO=1)
endif()

if(LUAKIT_INSTALL)
  include(CMakePackageConfigHelpers)
  set(LUAKIT_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/LuaKit)
  set(LUAKIT_EXPORTED luakit)
  if(LUAKIT_LUA_EXPORT)
    list(APPEND LUAKIT_EXPORTED luakit_lua)
  endif()
  install(TARGETS ${LUAKIT_EXPORTED} EXPORT LuaKitTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY include/luakit DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  if(LUAKIT_LUA_BUILT)
    install(FILES ${luakit_lua_src}/lua.h ${luakit_lua_src}/luaconf.h
      ${luakit_lua_src}/lualib.h ${luakit_lua_src}/lauxlib.h ${luakit_lua_src}/lua.hpp
      DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/luakit/lua)
  endif()
  install(EXPORT LuaKitTargets NAMESPACE LuaKit:: DESTINATION ${LUAKIT_CMAKE_DIR})
  configure_package_config_file(cmake/LuaKitConfig.cmake.in
    ${PROJECT_BINARY_DIR}/LuaKitConfig.cmake INSTALL_DESTINATION ${LUAKIT_CMAKE_DIR})
  write_basic_package_version_file(${PROJECT_BINARY_DIR}/LuaKitConfigVersion.cmake
    COMPATIBILITY SameMajorVersion)
  install(FILES ${PROJECT_BINARY_DIR}/LuaKitConfig.cmake
    ${PROJECT_BINARY_DIR}/LuaKitConfigVersion.cmake DESTINATION ${LUAKIT_CMAKE_DIR})
  configure_file(luakit.pc.in ${PROJECT_BINARY_DIR}/luakit.pc @ONLY)
  install(FILES ${PROJECT_BINARY_DIR}/luakit.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()
