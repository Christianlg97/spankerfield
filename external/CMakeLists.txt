cmake_minimum_required(VERSION 3.24)
project(spankerfield_external LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Artefactos siempre en external/out/Release (requisito de entrega).
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/out/Release)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/out/Release)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/out/Release)

# Warnings propios estrictos; /W4 con algunos tratados como error para el núcleo.
add_compile_options(/W4 /utf-8 /EHsc /Zc:__cplusplus /permissive-)
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)

find_package(nlohmann_json CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(minhook CONFIG REQUIRED)

# ---------------------------------------------------------------------------
# Núcleo: SpankerfieldCore.dll (mapeado manualmente dentro de bf4.exe)
# CRT estático (/MT) para minimizar imports del payload.
# ---------------------------------------------------------------------------
add_library(SpankerfieldCore SHARED
  src/core/dllmain.cpp
  src/core/core.cpp
  src/core/core_log.cpp
  src/core/gdi_hooks.cpp
  src/core/dxgi_layer.cpp
  src/core/present_hook.cpp
  src/core/features.cpp
  src/shared/external_reader.cpp
  src/shared/shared_state.cpp
)
target_include_directories(SpankerfieldCore PRIVATE include src)
target_compile_options(SpankerfieldCore PRIVATE $<$<CONFIG:Release>:/MT>)
target_link_libraries(SpankerfieldCore PRIVATE
  nlohmann_json::nlohmann_json
  spdlog::spdlog
  minhook::minhook
  d3d11 dxgi dwmapi gdi32 user32 shell32 ole32
)
target_compile_definitions(SpankerfieldCore PRIVATE SF_CORE_BUILD=1)
set_target_properties(SpankerfieldCore PROPERTIES
  OUTPUT_NAME "SpankerfieldCore"
  PREFIX ""
)

# ---------------------------------------------------------------------------
# EXE: Spankerfield.exe (loader, UI ImGui/DX11, conmutador de modo)
# ---------------------------------------------------------------------------
add_executable(Spankerfield WIN32
  src/exe/main.cpp
  src/exe/app.cpp
  src/exe/renderer.cpp
  src/exe/ui.cpp
  src/exe/settings.cpp
  src/exe/hotkey.cpp
  src/exe/tray.cpp
  src/exe/mapper.cpp
  src/exe/process_monitor.cpp
  src/shared/external_reader.cpp
  src/shared/shared_state.cpp
)
target_include_directories(Spankerfield PRIVATE include src)
target_link_libraries(Spankerfield PRIVATE
  nlohmann_json::nlohmann_json
  spdlog::spdlog
  imgui::imgui
  d3d11 dxgi dwmapi gdi32 user32 shell32 comctl32 ole32
)
target_compile_definitions(Spankerfield PRIVATE SF_EXE_BUILD=1)

# ---------------------------------------------------------------------------
# Herramienta de prueba de captura (DXGI Desktop Duplication + hash)
# ---------------------------------------------------------------------------
add_executable(CaptureProbe
  tools/CaptureProbe.cpp
)
target_include_directories(CaptureProbe PRIVATE include src)
target_link_libraries(CaptureProbe PRIVATE dxgi d3d11 gdi32 user32)