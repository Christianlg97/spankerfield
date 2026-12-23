# Toolchain de encadenamiento para vcpkg: Ninja + MSVC (cl.exe en PATH).
# Se usa con el triplet x64-windows-sf. vcvarsall.bat x64 debe haberse
# ejecutado antes (Build.ps1 lo hace automáticamente).
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
set(CMAKE_C_COMPILER cl)
set(CMAKE_CXX_COMPILER cl)
set(CMAKE_RC_COMPILER rc)