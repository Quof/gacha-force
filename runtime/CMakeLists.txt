# Runtime nativo de Gatcha Force (docs/RUNTIME-NATIVO.md, sección 17).
# Windows: tools/win/build.ps1 (MSVC o clang-cl, Ninja). Linux: cmake -S runtime -B <dir> -G Ninja.
cmake_minimum_required(VERSION 3.25)
project(gatcha_runtime LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(GATCHA_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

# --- aurora (lib/aurora, MIT) ----------------------------------------------------------
# GX sobre WebGPU (Dawn), ventana y SDL3, y DVD sobre nod (lo usará el paso 2). Al configurar
# descarga sus dependencias: packaging/THIRD-PARTY.md, sección del runtime nativo.
set(AURORA_ENABLE_GX ON CACHE BOOL "" FORCE)
set(AURORA_ENABLE_DVD ON CACHE BOOL "" FORCE)
set(AURORA_ENABLE_CARD OFF CACHE BOOL "" FORCE)
set(AURORA_ENABLE_THP OFF CACHE BOOL "" FORCE)
set(AURORA_ENABLE_RMLUI OFF CACHE BOOL "" FORCE)
set(AURORA_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(AURORA_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
if (NOT EXISTS "${GATCHA_ROOT}/lib/aurora/CMakeLists.txt")
  message(FATAL_ERROR "Falta lib/aurora: git submodule update --init lib/aurora")
endif ()
# MinGW: the prebuilt nod package uses MSVC file names (nod.dll, nod.lib). lld links those import
# libraries fine, but nodConfig.cmake builds the names from these variables.
if (MINGW)
  set(CMAKE_SHARED_LIBRARY_PREFIX "")
  set(CMAKE_IMPORT_LIBRARY_PREFIX "")
  set(CMAKE_IMPORT_LIBRARY_SUFFIX ".lib")
  # aurora_core links MSVC's comsuppw.lib for _bstr_t, which is header-only in MinGW.
  add_library(comsuppw.lib INTERFACE)
endif ()
add_subdirectory("${GATCHA_ROOT}/lib/aurora" "${CMAKE_BINARY_DIR}/aurora" EXCLUDE_FROM_ALL)

# patches/aurora/*.patch, each one applied to a copy of the file it changes (lib/ is never modified).
# 0001: shaders are compiled on several threads, and a frame waits once for all of its own.
# 0002: on Xbox controllers, B is B and X is X (aurora went by their place on the GameCube controller).
find_package(Git REQUIRED)
set(_aurora_copy "${CMAKE_BINARY_DIR}/aurora-patched")
function(gatcha_patch_aurora patch file target)
  get_filename_component(_folder "${file}" DIRECTORY)
  set(_patch "${GATCHA_ROOT}/patches/aurora/${patch}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_patch}" "${GATCHA_ROOT}/lib/aurora/${file}")
  file(MAKE_DIRECTORY "${_aurora_copy}/${_folder}")
  # From git and not from the checkout, whose line endings depend on the machine.
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${GATCHA_ROOT}/lib/aurora" show "HEAD:${file}"
                  OUTPUT_FILE "${_aurora_copy}/${file}" COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND ${CMAKE_COMMAND} -E env "GIT_CEILING_DIRECTORIES=${CMAKE_BINARY_DIR}"
                          "${GIT_EXECUTABLE}" -c core.autocrlf=false apply --verbose --whitespace=nowarn "${_patch}"
                  WORKING_DIRECTORY "${_aurora_copy}" RESULT_VARIABLE _r ERROR_VARIABLE _e)
  if (NOT _r EQUAL 0 OR _e MATCHES "Skipped")
    message(FATAL_ERROR "${_patch} does not apply:\n${_e}")
  endif ()
  get_target_property(_sources ${target} SOURCES)
  list(REMOVE_ITEM _sources "${file}" "${GATCHA_ROOT}/lib/aurora/${file}")
  set_target_properties(${target} PROPERTIES SOURCES "${_sources}")
  target_sources(${target} PRIVATE "${_aurora_copy}/${file}")
  target_include_directories(${target} PRIVATE "${GATCHA_ROOT}/lib/aurora/${_folder}")
endfunction()
gatcha_patch_aurora(0001-parallel-pipelines.patch lib/gfx/pipeline_cache.cpp aurora_gx)
gatcha_patch_aurora(0002-xbox-letters.patch lib/input/legacy.cpp aurora_pad)

# --- GXRuntime: núcleo de CPU del módulo (third_party/GXRuntime, GPL-3.0-or-later) ------
# The library of translated code (runtime/module) has its own copy; the runtime uses the few functions
# that read and write special registers. Compiled with the same options in both.
add_library(gxruntime_headers INTERFACE)
target_include_directories(gxruntime_headers INTERFACE third_party/GXRuntime/include)

add_library(gxruntime STATIC
  third_party/GXRuntime/src/core/cpu.c
  third_party/GXRuntime/src/core/cpu_exception.c
  third_party/GXRuntime/src/core/cpu_interpreter.c
  third_party/GXRuntime/src/core/cpu_interpreter_float.c
  third_party/GXRuntime/src/core/cpu_interpreter_integer.c
  third_party/GXRuntime/src/core/cpu_interpreter_table.c)
target_include_directories(gxruntime PRIVATE third_party/GXRuntime/include third_party/GXRuntime/src)
target_link_libraries(gxruntime PUBLIC gxruntime_headers)
# Como en el módulo de GameCube (docs/RUNTIME-NATIVO.md, 16.3: parche 0001)
target_compile_definitions(gxruntime PRIVATE DOLRECOMP_NO_MEM_WRITE_JOURNAL)

# --- Disco con nod -------------------------------------------------------------------------
# nod llega con aurora (paquete precompilado); aurora::dvd lo enlaza en su interfaz.
add_library(gatcha_disc STATIC src/disc.cpp)
target_include_directories(gatcha_disc PUBLIC src)
target_link_libraries(gatcha_disc PUBLIC aurora::dvd)

# gatcha-dol: saca main.dol del disco para generar el módulo.
add_executable(gatcha-dol tools/gatcha_dol.cpp)
target_link_libraries(gatcha-dol PRIVATE gatcha_disc)

# --- Game code (only with -DGATCHA_ISO and -DGATCHA_ISO_JP: the player's disc images) ------
# For each version of the game:
# 1. DolRecomp with the patches of patches/DolRecomp/ (cmake/DolRecompPatched.cmake).
# 2. gatcha-dol takes main.dol from the disc; DolRecomp translates it to C with its entry points.
# 3. runtime/module compiles it into code-en or code-ja, the library that the runtime loads
#    (ExternalProject: the list of chunks is known after step 2).
# Everything stays in the build folder; nothing of the game goes into the repository nor in a release.
# Without the discs the build has no game code, and the program makes it by itself the first time
# (runtime/src/codebuild.hpp): this is what tools/win/release.sh packs.
set(GATCHA_ISO "" CACHE FILEPATH "Disc image of Gotcha Force USA (GG4E08)")
set(GATCHA_ISO_JP "" CACHE FILEPATH "Disc image of Gotcha Force Japan (GG4J08)")
include(cmake/DolRecompPatched.cmake)
cmake_host_system_information(RESULT GATCHA_CORES QUERY NUMBER_OF_LOGICAL_CORES)

# sdk_hooks.inc: the same list goes to DolRecomp (--entry-hooks) and to the runtime (name and step).
function(gatcha_hooks id hooks)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${hooks}")
  file(STRINGS "${hooks}" _lines REGEX "^[0-9A-F]+ ")
  set(_inc "")
  foreach (_l IN LISTS _lines)
    if (NOT _l MATCHES "^([0-9A-F]+) ([A-Za-z0-9_]+) ([0-9]+)")
      message(FATAL_ERROR "Bad line in ${hooks}: ${_l}")
    endif ()
    string(APPEND _inc "{0x${CMAKE_MATCH_1}u, \"${CMAKE_MATCH_2}\", ${CMAKE_MATCH_3}},\n")
  endforeach ()
  file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/${id}/include/sdk_hooks.inc" CONTENT "${_inc}")
endfunction()

# <id>_code: code-<language> next to the program.
function(gatcha_game_code language id iso hooks)
  if (NOT EXISTS "${iso}")
    message(FATAL_ERROR "No such disc image: ${iso}")
  endif ()
  set(_gen "${CMAKE_BINARY_DIR}/${id}")
  add_custom_command(
    OUTPUT "${_gen}/generated.stamp"
    COMMAND gatcha-dol "${iso}" "${_gen}/dol"
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${_gen}/dolrecomp-new"
    COMMAND "${GATCHA_DOLRECOMP_EXE}" -j${GATCHA_CORES} --backend=c --cpu gekko --gamecube --c-direct-calls
            --entry-hooks "${hooks}" "${_gen}/dol/main.dol" "${_gen}/dolrecomp-new"
    # Only the chunks that changed are touched, so only those are compiled again.
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${_gen}/dolrecomp-new" "${_gen}/dolrecomp-output"
    COMMAND ${CMAKE_COMMAND} -E touch "${_gen}/generated.stamp"
    DEPENDS gatcha-dol gatcha_dolrecomp "${GATCHA_DOLRECOMP_EXE}" "${hooks}" "${iso}"
    COMMENT "Translating main.dol of ${id} with DolRecomp"
    USES_TERMINAL VERBATIM)
  add_custom_target(${id}_generate DEPENDS "${_gen}/generated.stamp")

  ExternalProject_Add(${id}_code
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/module"
    BINARY_DIR "${_gen}/module-build"
    CMAKE_ARGS
      -DCMAKE_BUILD_TYPE=Release
      -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
      -DGENERATED_DIR=${_gen}/dolrecomp-output/generated
      -DDOL_INFO_DIR=${_gen}/dol
      -DGXRUNTIME_DIR=${CMAKE_CURRENT_SOURCE_DIR}/third_party/GXRuntime
      -DCODE_NAME=code-${language}
      -DCODE_DIR=${CMAKE_BINARY_DIR}
    INSTALL_COMMAND ""
    DEPENDS ${id}_generate
    BUILD_ALWAYS ON
    USES_TERMINAL_BUILD ON)
  add_dependencies(gatcha-launcher ${id}_code)
endfunction()

# --- Fuente del sistema (docs/RUNTIME-NATIVO.md, 17.16) ----------------------------------
# El juego lee la fuente ANSI de la ROM del IPL, que no está en la ISO. gatcha-fontgen (propia)
# la genera en formato GameCube a partir de Droid Sans (Apache-2.0); la rasteriza stb_truetype
# (MIT o dominio público). Las dos se descargan con versión y sha256 fijos:
# packaging/THIRD-PARTY.md. La fuente y su licencia van junto al ejecutable.
set(_dl "${CMAKE_BINARY_DIR}/_downloads")
set(_droid_commit bfd28d000f58ed495f01bf5a3c07197413ea84bf)  # google/fonts, padre de a39a2f16
set(_stb_commit 21866938dc8288aec83f31bb02e655a0d3847cd7)    # nothings/stb
file(DOWNLOAD "https://raw.githubusercontent.com/google/fonts/${_droid_commit}/apache/droidsans/DroidSans.ttf"
     "${_dl}/DroidSans.ttf"
     EXPECTED_HASH SHA256=90f0a053d61ba5042e1c2db00e49584bc8b0d0b3e07fb1609c391b541b0ab4fa)
file(DOWNLOAD "https://raw.githubusercontent.com/google/fonts/${_droid_commit}/apache/droidsans/LICENSE.txt"
     "${_dl}/DroidSans-LICENSE.txt"
     EXPECTED_HASH SHA256=cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30)
file(DOWNLOAD "https://raw.githubusercontent.com/nothings/stb/${_stb_commit}/stb_truetype.h"
     "${_dl}/stb/stb_truetype.h"
     EXPECTED_HASH SHA256=428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f)
add_executable(gatcha-fontgen tools/fontgen.cpp)
target_include_directories(gatcha-fontgen SYSTEM PRIVATE "${_dl}/stb")
add_custom_command(
  OUTPUT "${CMAKE_BINARY_DIR}/font_ansi.bin" "${CMAKE_BINARY_DIR}/font_ansi-LICENSE.txt"
  COMMAND gatcha-fontgen "${_dl}/DroidSans.ttf" "${CMAKE_BINARY_DIR}/font_ansi.bin"
  COMMAND ${CMAKE_COMMAND} -E copy "${_dl}/DroidSans-LICENSE.txt" "${CMAKE_BINARY_DIR}/font_ansi-LICENSE.txt"
  DEPENDS gatcha-fontgen "${_dl}/DroidSans.ttf"
  COMMENT "Generando la fuente del sistema (Droid Sans, formato GameCube)"
  VERBATIM)
add_custom_target(gatcha_font ALL DEPENDS "${CMAKE_BINARY_DIR}/font_ansi.bin")

# --- The runtime: one library per version of the game, and the launcher that loads one ----
include("${GATCHA_ROOT}/lib/aurora/cmake/AuroraCopyRuntimeDLLs.cmake")
set(GATCHA_SOURCES src/main.cpp src/codebuild.cpp src/langpack.cpp src/guest.cpp src/gamedata.cpp src/settings.cpp src/menu.cpp src/interpolate.cpp src/audio_out.cpp
  src/gxbridge.cpp src/sdk/format.cpp src/sdk/os.cpp src/sdk/exi.cpp src/sdk/si.cpp src/sdk/alarm.cpp src/sdk/dvd.cpp
  src/sdk/context.cpp src/sdk/gx.cpp src/sdk/vi.cpp src/sdk/audio.cpp src/ax/mixer.cpp src/sdk/pad.cpp src/sdk/card.cpp
  src/sdk/table.cpp)
if (MINGW)
  list(APPEND GATCHA_SOURCES src/mingw_dawn.cpp)
endif ()

add_executable(gatcha-launcher launcher/main.cpp)
if (WIN32)
  enable_language(RC)
  target_sources(gatcha-launcher PRIVATE launcher/launcher.rc)
  set_source_files_properties(launcher/launcher.rc PROPERTIES OBJECT_DEPENDS "${GATCHA_ROOT}/packaging/icon/icon.ico")
endif ()
target_link_libraries(gatcha-launcher PRIVATE ${AURORA_SDL3_TARGET})
set_target_properties(gatcha-launcher PROPERTIES OUTPUT_NAME "Gatcha Force")
add_dependencies(gatcha-launcher gatcha_font)
if (MINGW)
  target_link_options(gatcha-launcher PRIVATE -static -mwindows)
endif ()
aurora_copy_runtime_dlls(gatcha-launcher)
aurora_copy_runtime_dlls(gatcha-dol)

function(gatcha_game language id iso hooks japan)
  gatcha_hooks(${id} "${hooks}")
  add_library(gatcha-${language} SHARED ${GATCHA_SOURCES})
  target_link_libraries(gatcha-${language} PRIVATE aurora::core aurora::gx aurora::pad aurora::vi gxruntime
    gatcha_disc imgui)
  target_include_directories(gatcha-${language} PRIVATE module "${CMAKE_BINARY_DIR}/${id}/include")
  target_compile_definitions(gatcha-${language} PRIVATE GATCHA_JAPAN=${japan})
  if (MINGW)
    target_link_options(gatcha-${language} PRIVATE -Wl,--wrap=wgpuCreateInstance -static)
    target_link_libraries(gatcha-${language} PRIVATE comdlg32)
  endif ()
  if (MSVC)
    target_compile_options(gatcha-${language} PRIVATE /W4 /utf-8)
  else ()
    target_compile_options(gatcha-${language} PRIVATE -Wall -Wextra)
  endif ()
  aurora_copy_runtime_dlls(gatcha-${language})
  add_dependencies(gatcha-launcher gatcha-${language})
  if (iso)
    gatcha_game_code(${language} ${id} "${iso}" "${hooks}")
  endif ()
endfunction()
gatcha_game(en gg4e08 "${GATCHA_ISO}" "${CMAKE_CURRENT_SOURCE_DIR}/sdk/GG4E08-hooks.txt" 0)
gatcha_game(ja gg4j08 "${GATCHA_ISO_JP}" "${CMAKE_CURRENT_SOURCE_DIR}/sdk/GG4J08-hooks.txt" 1)
