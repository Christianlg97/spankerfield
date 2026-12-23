// renderer.h — Ventana ImGui/DX11 del EXE (overlay externo).
//
// Ventana Win32 propia, sin bordes, con:
//  * WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE
//  * alpha por capas (DXGI_ALPHA_MODE_PREMULTIPLIED + brush)
//  * exclusión de captura vía WDA_EXCLUDEFROMCAPTURE (constante del TXT),
//    con respaldo WDA_MONITOR si la build no lo soporta.
//  * escalado por DPI del monitor activo (WM_DPICHANGED) y multimonitor
//    (reposicionamiento sin quedar fuera de área).
//  * render bajo demanda con el menú oculto (espera bloqueante, sin busy-wait).
#pragma once

#include <d3d11.h>
#include <dxgi.h>
#include <windows.h>
#include <wrl/client.h>
#include <imgui.h>

using Microsoft::WRL::ComPtr;

namespace sf::exe
{
    class Renderer
    {
    public:
        bool init(HWND hwnd, float dpi_scale);
        void shutdown();

        // Pinta un fotograma (llamado por el bucle cuando hay que dibujar).
        void render();

        // Notifica cambio de DPI / monitor / tamaño (recursos recreados si
        // hace falta, con recuperación automática sin reiniciar).
        void on_dpi_changed(float new_scale);
        void on_size_changed(UINT w, UINT h);

        // ¿El swapchain está vivo? (falso durante recreación)
        bool alive() const { return m_device != nullptr && m_swapchain != nullptr; }

        // Aplica la exclusión de captura a la ventana (llamar tras crear).
        void apply_capture_affinity(HWND hwnd);

        IDXGISwapChain* swapchain() const { return m_swapchain; }
        ID3D11Device* device() const { return m_device; }

    private:
        bool create_devices(HWND hwnd, float dpi_scale);
        void destroy_devices();
        bool create_fonts();

        HWND m_hwnd = nullptr;
        ComPtr<ID3D11Device> m_device;
        ComPtr<ID3D11DeviceContext> m_context;
        ComPtr<IDXGISwapChain> m_swapchain;
        ComPtr<ID3D11RenderTargetView> m_rtv;
        float m_dpi_scale = 1.0f;
        bool m_fonts_ready = false;
    };
} // namespace sf::exe