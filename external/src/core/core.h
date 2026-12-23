// core.h — Ciclo de vida de SpankerfieldCore.dll.
#pragma once

#include "../shared/protocol.h"
#include "../shared/shared_state.h"
#include "../shared/external_reader.h"
#include <windows.h>

namespace sf::core
{
    // Punto de entrada del núcleo. Se llama:
    //  * desde DllMain (carga normal, solo para pruebas), o
    //  * desde el manual mapper del EXE vía exportación SF_MapEntry.
    // No bloquea: lanza el hilo de trabajo y retorna.
    void start();

    // Petición de parada ordenada (idempotente). El hilo de trabajo drena,
    // desinstala hooks y restaura antes de terminar.
    void request_stop();

    // Bloquea hasta que el hilo de trabajo haya terminado (drenaje completo).
    void wait_until_stopped(unsigned timeout_ms = 5000);

    bool is_running();

    // Exportaciones para el manual mapper (definidas en dllmain.cpp).
    extern "C"
    {
        __declspec(dllexport) void SF_MapEntry(void* module_base);
        __declspec(dllexport) void SF_MapShutdown();
        __declspec(dllexport) void SF_RegisterExceptions(void* module_base);
        __declspec(dllexport) uint32_t SF_AbiVersion();
    }
    inline constexpr uint32_t ABI_VERSION = 1;
} // namespace sf::core