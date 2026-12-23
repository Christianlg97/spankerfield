// gdi_hooks.h — Bypass de captura GDI (FairFight y paths clásicos).
//
// Mecanismo del original, reproducido:
//  * Hook de gdi32!BitBlt: toda captura GDI pasa por aquí; durante la llamada
//    el overlay se suprime (flag en estado compartido) y se cede el hilo.
//  * Hook de gdi32!StretchBlt: idem.
//  * Hook de user32!PrintWindow: ruta moderna vía usuario (algunos
//    capturadores la usan); misma disciplina.
//  * El flag de anti-aliasing del módulo de screenshots se LEE (nunca se
//    escribe a ciegas): OFFSET_FLAG / OFFSET_SSMODULE sin verificación.
#pragma once

#include "../shared/protocol.h"
#include <windows.h>

namespace sf::core::gdi
{
    struct Stats
    {
        volatile LONG bitblt_calls = 0;
        volatile LONG stretchblt_calls = 0;
        volatile LONG printwindow_calls = 0;
        volatile LONG suppressed_frames = 0;
    };

    bool install(SharedState* shared, Stats* stats);
    void uninstall();
    bool is_installed();

    // ¿Hay captura GDI en curso? (el renderer del núcleo lo consulta)
    bool capturing();

    // Flag de anti-aliasing del juego (lectura protegida; -1 = desconocido).
    // OFFSET_FLAG del TXT es la dirección; el original leía
    // *(int*)(*SSMODULE + 0x14). Sin escritura nunca.
    int read_aa_flag();
} // namespace sf::core::gdi