// dllmain.cpp — Punto de entrada del núcleo.
//
// Dos vías de carga:
//  1) Manual mapping (producción, modo inject): el EXE mapea el PE dentro de
//     bf4.exe y llama a SF_MapEntry (exportada), que hace _CRT_INIT + start().
//     DllMain NO se ejecuta en esta vía.
//  2) LoadLibrary (solo pruebas/diagnóstico): DllMain estándar.
#include "core.h"

BOOL APIENTRY DllMain(HMODULE hmod, DWORD reason, PVOID reserved)
{
    switch (reason)
    {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hmod);
        sf::core::start();
        break;

    case DLL_PROCESS_DETACH:
        if (reserved == nullptr) // FreeLibrary/ExitProcess ordenado
            sf::core::request_stop();
        break;

    default:
        break;
    }
    return TRUE;
}