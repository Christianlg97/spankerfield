// renderer.cpp — DX11 + ImGui sobre ventana Win32 propia.
#include "renderer.h"
#include "font.h"
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include <dwmapi.h>

#pragma comment(lib, "dwmapi.lib")

namespace sf::exe
{
    bool Renderer::create_fonts()
    {
        ImGuiIO& io = ImGui::GetIO();
        io.Fonts->Clear();
        // Open Sans Regular 20px del original (font.h), escalado por DPI.
        ImFontConfig cfg;
        cfg.SizePixels = 20.0f * m_dpi_scale;
        io.Fonts->AddFontFromMemoryTTF(
            const_cast<std::uint8_t*>(font_main),
            sizeof(font_main), cfg.SizePixels, &cfg);
        m_fonts_ready = io.Fonts->Build() == true;
        return m_fonts_ready;
    }

    bool Renderer::create_devices(HWND hwnd, float dpi_scale)
    {
        m_dpi_scale = dpi_scale;
        m_hwnd = hwnd;

        DXGI_SWAP_CHAIN_DESC scd{};
        scd.BufferCount = 2;
        scd.BufferDesc.Width = 0;
        scd.BufferDesc.Height = 0;
        scd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.OutputWindow = hwnd;
        scd.SampleDesc.Count = 1;
        scd.Windowed = TRUE;
        scd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;

        HRESULT hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
            D3D11_SDK_VERSION, &scd, &m_swapchain, &m_device, nullptr, &m_context);
        if (FAILED(hr))
        {
            // Reintento con software driver (entornos sin GPU).
            hr = D3D11CreateDeviceAndSwapChain(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                D3D11_SDK_VERSION, &scd, &m_swapchain, &m_device, nullptr, &m_context);
        }
        if (FAILED(hr))
            return false;

        // Alpha por capas: el overlay es transparente fuera de sus ventanales.
        hr = m_swapchain->SetAlphaMode(DXGI_ALPHA_MODE_PREMULTIPLIED);
        if (FAILED(hr))
            return false; // sin alpha no hay overlay fiable

        ComPtr<ID3D11Texture2D> back;
        if (FAILED(m_swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back)
            return false;
        if (FAILED(m_device->CreateRenderTargetView(back.Get(), nullptr, &m_rtv)) || !m_rtv)
            return false;

        m_context->OMSetRenderTargets(1, m_rtv.GetAddressOf(), nullptr);

        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr; // sin imgui.ini: la posición la persistimos nosotros
        io.ConfigWindowsMoveFromTitleBarOnly = true;

        ImGui_ImplWin32_Init(hwnd);
        ImGui_ImplDX11_Init(m_device.Get(), m_context.Get());

        if (!create_fonts())
            return false;

        return true;
    }

    void Renderer::destroy_devices()
    {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        m_rtv.Reset();
        m_context.Reset();
        m_swapchain.Reset();
        m_device.Reset();
    }

    bool Renderer::init(HWND hwnd, float dpi_scale)
    {
        return create_devices(hwnd, dpi_scale);
    }

    void Renderer::shutdown()
    {
        destroy_devices();
    }

    void Renderer::on_dpi_changed(float new_scale)
    {
        if (new_scale <= 0.f || new_scale == m_dpi_scale)
            return;
        // Recreación de recursos con el nuevo DPI (recuperación automática).
        const HWND hwnd = m_hwnd;
        destroy_devices();
        create_devices(hwnd, new_scale);
    }

    void Renderer::on_size_changed(UINT w, UINT h)
    {
        if (!m_swapchain || w == 0 || h == 0)
            return;
        // ResizeBuffers con recuperación automática ante DEVICE_REMOVED.
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            const HRESULT hr = m_swapchain->ResizeBuffers(0, w, h, DXGI_FORMAT_B8G8R8A8_UNORM,
                DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
            if (SUCCEEDED(hr))
            {
                ComPtr<ID3D11Texture2D> back;
                if (SUCCEEDED(m_swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) && back)
                {
                    m_rtv.Reset();
                    m_device->CreateRenderTargetView(back.Get(), nullptr, &m_rtv);
                    m_context->OMSetRenderTargets(1, m_rtv.GetAddressOf(), nullptr);
                }
                return;
            }
            if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
            {
                // Recrear dispositivo completo.
                const float scale = m_dpi_scale;
                destroy_devices();
                create_devices(hwnd, scale);
                return;
            }
            Sleep(50);
        }
    }

    void Renderer::apply_capture_affinity(HWND hwnd)
    {
        // WDA_EXCLUDEFROMCAPTURE = 0x11 (constante del TXT nuevo).
        // Excluye la ventana de BitBlt del escritorio, DXGI Desktop
        // Duplication y PrintWindow. Respaldo: WDA_MONITOR (0x01) si la
        // build no soporta la exclusión.
        if (SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE))
            return;
        SetWindowDisplayAffinity(hwnd, WDA_MONITOR);
    }

    void Renderer::render()
    {
        if (!alive())
            return;

        ImGui::Render();

        const float clear[4] = { 0.f, 0.f, 0.f, 0.f }; // transparente: overlay por capas
        m_context->ClearRenderTargetView(m_rtv.Get(), clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        const HRESULT hr = m_swapchain->Present(1, 0);
        if (FAILED(hr) && (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET))
        {
            // Recuperación automática sin reiniciar.
            const float scale = m_dpi_scale;
            RECT rc;
            GetClientRect(m_hwnd, &rc);
            destroy_devices();
            create_devices(m_hwnd, scale);
        }
    }
} // namespace sf::exe