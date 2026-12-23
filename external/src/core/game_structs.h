// game_structs.h — Estructuras del juego reconstruidas del source original.
//
// AVISO DE ORIGEN: los layouts internos (desplazamientos de campo dentro de
// DxRenderer, Screen, GameRenderer, RenderView, ...) provienen del sdk.h del
// proyecto original, correspondiente a una versión anterior de bf4.exe. El
// TXT nuevo solo actualiza los punteros estáticos; estos layouts internos NO
// han sido verificados contra la versión actual y se tratan como HIPÓTESIS:
// toda desreferencia pasa por comprobación de rango/valores plausibles y, si
// falla, la función se deshabilita (nunca lectura a ciegas).
#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cstdint>

namespace sf::game
{
    struct Matrix
    {
        float m[4][4];
    };

    // DxRenderer (original sdk.h): puntero estático en OFFSET_DXRENDERER.
    struct DxRenderer
    {
        BYTE     pad00[0x38];              // 0x000
        void*    m_pScreen;                // 0x038  Screen*
        BYTE     pad40[0xC0];              // 0x040
        ID3D11Device* m_pDevice;           // 0x100
        ID3D11DeviceContext* m_pContext;   // 0x108
    };
    static_assert(sizeof(DxRenderer) >= 0x110, "DxRenderer layout mínimo");

    // Screen (original sdk.h).
    struct Screen
    {
        BYTE pad00[0x58];                  // 0x000
        uint32_t m_Width;                  // 0x058
        uint32_t m_Height;                 // 0x05C
        uint32_t m_WindowWidth;            // 0x060
        uint32_t m_WindowHeight;           // 0x064
        BYTE pad68[0x88];                  // 0x068
        IDXGISwapChain* m_pSwapChain;      // 0x0F0
    };
    static_assert(sizeof(Screen) >= 0xF8, "Screen layout mínimo");

    // GameRenderer (original sdk.h).
    struct GameRenderer
    {
        BYTE pad00[0x60];
        void* m_pRenderView;               // 0x060  RenderView*
    };

    // RenderView (original sdk.h): solo lo que consumimos.
    struct RenderView
    {
        BYTE   pad00[0x040];
        Matrix m_Transform;                // 0x040
        BYTE   pad80[0x1E0];               // 0x080 .. 0x260
        Matrix m_View;                     // 0x260
        BYTE   pad2A0[0x80];               // 0x2A0 .. 0x320
        Matrix m_Projection;               // 0x320
        BYTE   pad360[0xC0];               // 0x360 .. 0x420
        Matrix m_ViewProjection;           // 0x420  == OFFSET_VIEWPROJ (coincide con TXT)
    };
    static_assert(offsetof(RenderView, m_ViewProjection) == 0x420,
                  "RenderView::m_ViewProjection debe estar en 0x420 (OFFSET_VIEWPROJ)");

    // -----------------------------------------------------------------------
    // Cadena de jugador: HIPÓTESIS derivada de los nombres del TXT.
    //   clientGameContext = *(OFFSET_CLIENTGAMECONTEXT)
    //   localPlayer       = clientGameContext + OFFSET_LOCALPLAYER (0x540)
    //   playersArray      = clientGameContext + OFFSET_PLAYERS_ARRAY (0x548)
    //   soldier           = player + OFFSET_SOLDIER (0x14D0)
    //   position          = soldier + OFFSET_POSITION (0x30)
    //   teamId            = soldier + OFFSET_TEAMID (0x13CC)
    // Ninguna cadena está verificada contra el juego en ejecución; el lector
    // valida rango y valora plausibilidad antes de aceptar valores.
    // -----------------------------------------------------------------------

    struct Vec3
    {
        float x, y, z;
    };

    // Valora si un puntero parece puntero de proceso x64 plausible.
    inline bool plausible_pointer(uint64_t p)
    {
        return p >= 0x10000 && p < 0x7FFFFFFFFFFF;
    }
} // namespace sf::game