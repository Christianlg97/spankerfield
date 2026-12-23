// present_hook.h — Captura del fotograma limpio en el Present del juego.
//
// Engancha IDXGISwapChain::Present (índice derivado en compilación de una
// estructura espejo, como en la capa DXGI) para copiar el backbuffer a una
// textura limpia EN EL PUNTO CORRECTO del render (después de dibujar el
// juego). La textura limpia la consume la capa DXGI DD para sustituir el
// fotograma entregado al capturador.
//
// El swapchain del juego se localiza vía OFFSET_DXRENDERER (cadena
// DxRenderer::m_pScreen -> Screen::m_pSwapChain), layouts del source original
// tratados como hipótesis con verificación de rango antes de desreferenciar.
#pragma once

#include "../shared/protocol.h"
#include <d3d11.h>
#include <dxgi.h>
#include <windows.h>

namespace sf::core::present
{
    // Dispositivo D3D11 del juego (AddRef hecho; el llamador hace Release).
    // nullptr si la cadena OFFSET_DXRENDERER no es válida.
    ID3D11Device* get_game_device();

    bool install(SharedState* shared);
    void uninstall();
    bool is_installed();

    // Textura limpia del último fotograma dibujado (AddRef hecho; el
    // llamador debe Release). nullptr si aún no hay fotograma o el hook no
    // está puesto. Thread-safe vía mutex interno con try_lock.
    ID3D11Texture2D* acquire_clean_frame();
    void release_clean_frame(ID3D11Texture2D* tex);

    // Textura compartida (handle NT) de la textura limpia, para que el
    // dispositivo del capturador la abra sin pasar dispositivos.
    // Devuelve un handle nuevo (CloseHandle por el llamador) o nullptr.
    HANDLE duplicate_clean_frame_nt_handle();

    // Métrica de pacing consumida por la capa DXGI.
    void notify_frame_consumed();
} // namespace sf::core::present