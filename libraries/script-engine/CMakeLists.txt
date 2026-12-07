# Copyright 2013-2019, High Fidelity, Inc.
# Copyright 2021-2023 Overte e.V.
# SPDX-License-Identifier: Apache-2.0

set(TARGET_NAME script-engine)
# FIXME Move undo scripting interface to application and remove Widgets
setup_hifi_library(Network WebSockets)

target_zlib()
target_v8()
if (NOT ANDROID)
  target_quazip()
endif ()

link_hifi_libraries(networking)
include_hifi_library_headers(octree)
include_hifi_library_headers(networking)
include_hifi_library_headers(shared)

# Native Lua for .lua scripts.
find_package(lua REQUIRED CONFIG)
target_link_libraries(${TARGET_NAME} lua::lua)

# Native CPython for .py files that the user runs from the Script Editor. Without it they run on Skulpt.
if (WIN32)
  find_package(Python3 3.8 COMPONENTS Interpreter Development.Embed)
  if (Python3_FOUND AND Python3_LIBRARY_RELEASE)
    get_filename_component(OVERTE_PYTHON_LIBRARY_DIRECTORY "${Python3_LIBRARY_RELEASE}" DIRECTORY)
    set(OVERTE_PYTHON_DLL "python${Python3_VERSION_MAJOR}${Python3_VERSION_MINOR}.dll")
    set(NOT_DEBUG "$<NOT:$<CONFIG:Debug>>")
    target_include_directories(${TARGET_NAME} PRIVATE ${Python3_INCLUDE_DIRS})
    target_compile_definitions(${TARGET_NAME} PRIVATE
      "$<${NOT_DEBUG}:OVERTE_NATIVE_PYTHON>"
      "OVERTE_PYTHON_VERSION=L\"${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}\""
      "OVERTE_PYTHON_DLL=L\"${OVERTE_PYTHON_DLL}\"")
    # Delay-loaded, so that programs start without Python installed.
    target_link_libraries(${TARGET_NAME} "$<${NOT_DEBUG}:${Python3_LIBRARY_RELEASE}>" delayimp)
    target_link_directories(${TARGET_NAME} INTERFACE "${OVERTE_PYTHON_LIBRARY_DIRECTORY}")
    target_link_options(${TARGET_NAME} INTERFACE "$<${NOT_DEBUG}:/DELAYLOAD:${OVERTE_PYTHON_DLL}>")
    message(STATUS "Native Python scripting: Python ${Python3_VERSION_MAJOR}.${Python3_VERSION_MINOR}")
  endif ()
elseif (UNIX AND NOT APPLE AND NOT ANDROID)
  # Linked normally, so the built programs depend on this libpython.
  find_package(Python3 3.8 COMPONENTS Development.Embed)
  if (Python3_FOUND)
    target_compile_definitions(${TARGET_NAME} PRIVATE OVERTE_NATIVE_PYTHON)
    target_link_libraries(${TARGET_NAME} Python3::Python)
    message(STATUS "Native Python scripting: Python ${Python3_VERSION}")
  endif ()
endif ()
