# Triplet personalizado de Spankerfield: x64, CRT estático, bibliotecas estáticas.
# Usa el generador Ninja con el toolchain MSVC de encadenamiento, evitando la
# detección de instancia de Visual Studio de vcpkg (que falla en esta máquina
# pese a tener BuildTools 2022 válidos). Requiere cl.exe en PATH: ejecutar
# Build.ps1, que invoca vcvarsall.bat x64 antes de cmake.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE static)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Windows)
set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/../cmake/msvc-ninja-toolchain.cmake")