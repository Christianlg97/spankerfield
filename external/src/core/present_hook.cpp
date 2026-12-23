// present_hook.cpp — Captura del fotograma limpio en el Present del juego.
#include "present_hook.h"
#include "game_structs.h"
#include "core_log.h"
#include "../shared/offsets_map.h"

#include <MinHook.h>
#include <atomic>
#include <mutex>
#include "bf4_offsets_generated.h"

namespace sf::core::present
{
    namespace
    {
        // -------------------------------------------------------------------
        // Espejo de vtable de IDXGISwapChain (índice de Present en compilación)
        // IUnknown: QI(0) AddRef(1) Release(2)
        // IDXGISwapChain: SetDesc(3) GetDesc(4) Present(5) GetBuffer(6) ...
        // -------------------------------------------------------------------
        struct SwapChainVTableMirror
        {
            HRESULT(STDMETHODCALLTYPE* QueryInterface)(void*, REFIID, void**); // 0
            LONG   (STDMETHODCALLTYPE* AddRef)(void*);                          // 1
            ULONG  (STDMETHODCALLTYPE* Release)(void*);                         // 2
            HRESULT(STDMETHODCALLTYPE* SetDesc)(void*, const DXGI_SWAP_CHAIN_DESC*);   // 3
            HRESULT(STDMETHODCALLTYPE* GetDesc)(void*, DXGI_SWAP_CHAIN_DESC*);         // 4
            HRESULT(STDMETHODCALLTYPE* Present)(void*, UINT, UINT);                    // 5
            HRESULT(STDMETHODCALLTYPE* GetBuffer)(void*, UINT, REFIID, void**);        // 6
            HRESULT(STDMETHODCALLTYPE* SetFullscreenState)(void*, BOOL, IDXGIOutput*);// 7
            HRESULT(STDMETHODCALLTYPE* GetFullscreenState)(void*, BOOL*, IDXGIOutput**); // 8
        };
        static_assert(offsetof(SwapChainVTableMirror, Present) == 5 * sizeof(void*),
                      "Present debe ser el índice 5 de IDXGISwapChain");
        static_assert(offsetof(SwapChainVTableMirror, GetBuffer) == 6 * sizeof(void*),
                      "GetBuffer debe ser el índice 6 de IDXGISwapChain");
        inline constexpr size_t IDX_PRESENT =
            offsetof(SwapChainVTableMirror, Present) / sizeof(void*);
        inline constexpr size_t IDX_GET_BUFFER =
            offsetof(SwapChainVTableMirror, GetBuffer) / sizeof(void*);

        typedef HRESULT(STDMETHODCALLTYPE* tPresent)(IDXGISwapChain*, UINT, UINT);
        tPresent g_original_present = nullptr;
        void* g_hooked_present_fn = nullptr;
        std::atomic<bool> g_installed{false};
        SharedState* g_shared = nullptr;

        // Textura limpia (en el dispositivo del juego).
        struct CleanFrame
        {
            ID3D11Device* device = nullptr;          // AddRef
            ID3D11DeviceContext* context = nullptr;  // del dispositivo
            ID3D11Texture2D* texture = nullptr;      // compartida NT
            std::mutex mtx;
            bool valid = false;
            ULONGLONG tick = 0;
        };
        CleanFrame g_clean;

        typedef HRESULT(STDMETHODCALLTYPE* tGetBuffer)(IDXGISwapChain*, UINT, REFIID, void**);

        bool function_in_graphics_module(void* fn)
        {
            // La función debe caer dentro de d3d11.dll o dxgi.dll.
            for (const wchar_t* mod : { L"d3d11.dll", L"dxgi.dll" })
            {
                HMODULE h = GetModuleHandleW(mod);
                if (!h) continue;
                const auto base = reinterpret_cast<uintptr_t>(h);
                const auto image = reinterpret_cast<PIMAGE_DOS_HEADER>(base);
                if (image->e_magic != IMAGE_DOS_SIGNATURE) continue;
                const auto nt = reinterpret_cast<PIMAGE_NT_HEADERS>(base + image->e_lfanew);
                if (nt->Signature != IMAGE_NT_SIGNATURE) continue;
                const auto addr = reinterpret_cast<uintptr_t>(fn);
                if (addr >= base && addr < base + nt->OptionalHeader.SizeOfImage)
                    return true;
            }
            return false;
        }

        HRESULT STDMETHODCALLTYPE hk_Present(IDXGISwapChain* swapchain, UINT sync, UINT flags)
        {
            const HRESULT hr = g_original_present ? g_original_present(swapchain, sync, flags)
                                                  : DXGI_ERROR_INVALID_CALL;

            // El trabajo ocurre DESPUÉS de la llamada real: no se extiende el
            // frame y el estado del juego queda consistente.
            __try
            {
                if (SUCCEEDED(hr) && g_clean.device && g_clean.texture)
                {
                    // El backbuffer del juego nunca contiene el overlay
                    // (ventana externa separada): siempre se captura limpio.
                    // El flag overlay_suppressed alimenta la UI, no esta ruta.

                    ID3D11Texture2D* back = nullptr;
                    typedef HRESULT(STDMETHODCALLTYPE* tGetBufferFn)(IDXGISwapChain*, UINT, REFIID, void**);
                    auto** vt = *reinterpret_cast<***>(swapchain);
                    auto get_buffer = reinterpret_cast<tGetBufferFn>(vt[IDX_GET_BUFFER]);
                    if (get_buffer &&
                        SUCCEEDED(get_buffer(swapchain, 0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) && back)
                    {
                        D3D11_TEXTURE2D_DESC bd{}, cd{};
                        back->GetDesc(&bd);
                        g_clean.texture->GetDesc(&cd);

                        std::lock_guard lk(g_clean.mtx);
                        if (bd.Width == cd.Width && bd.Height == cd.Height && bd.Format == cd.Format)
                        {
                            g_clean.context->CopyResource(g_clean.texture, back);
                            g_clean.valid = true;
                            g_clean.tick = GetTickCount64();
                            if (g_shared)
                                InterlockedExchange(&g_shared->clean_frame_ready, 1);
                        }
                        back->Release();
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                // Nunca propagar excepciones desde el Present del juego.
            }

            return hr;
        }
    }

    ID3D11Device* get_game_device()
    {
        // Cadena: *(OFFSET_DXRENDERER) -> DxRenderer::m_pDevice (0x100).
        // Hipótesis de layout (sdk.h original) con verificación de valor.
        const auto renderer = *reinterpret_cast<game::DxRenderer* const*>(
            reinterpret_cast<uintptr_t>(bf4_offsets::OFF_OFFSET_DXRENDERER));
        if (!renderer || !game::plausible_pointer(reinterpret_cast<uint64_t>(renderer)))
            return nullptr;
        ID3D11Device* dev = renderer->m_pDevice;
        if (!dev)
            return nullptr;
        dev->AddRef();
        return dev;
    }

    bool install(SharedState* shared)
    {
        if (g_installed.exchange(true))
            return true; // idempotente
        g_shared = shared;

        // Localizar el swapchain del juego.
        auto renderer = *reinterpret_cast<game::DxRenderer* const*>(
            reinterpret_cast<uintptr_t>(bf4_offsets::OFF_OFFSET_DXRENDERER));
        if (!renderer || !game::plausible_pointer(reinterpret_cast<uint64_t>(renderer)))
        {
            CORE_LOG_WARN("[present] OFFSET_DXRENDERER no válido; hook de Present no instalado");
            g_installed.exchange(false);
            return false;
        }
        auto screen = static_cast<game::Screen*>(renderer->m_pScreen);
        if (!screen || !game::plausible_pointer(reinterpret_cast<uint64_t>(screen)))
        {
            CORE_LOG_WARN("[present] Screen no válido; hook de Present no instalado");
            g_installed.exchange(false);
            return false;
        }
        IDXGISwapChain* swap = screen->m_pSwapChain;
        if (!swap)
        {
            CORE_LOG_WARN("[present] swapchain nulo; hook de Present no instalado");
            g_installed.exchange(false);
            return false;
        }

        auto** vt = *reinterpret_cast<***>(swap);
        void* present_fn = vt[IDX_PRESENT];
        if (!present_fn || !function_in_graphics_module(present_fn))
        {
            CORE_LOG_WARN("[present] la función en el índice de Present no cae en d3d11/dxgi; no se engancha");
            g_installed.exchange(false);
            return false;
        }

        // Dispositivo y contexto del juego para la textura limpia.
        if (!renderer->m_pDevice || !renderer->m_pContext)
        {
            CORE_LOG_WARN("[present] device/context del juego nulos");
            g_installed.exchange(false);
            return false;
        }
        renderer->m_pDevice->AddRef();
        g_clean.device = renderer->m_pDevice;
        g_clean.context = renderer->m_pContext;

        // Textura limpia compartida con handle NT (mismo desc que el backbuffer).
        ID3D11Texture2D* back = nullptr;
        if (FAILED(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back)
        {
            CORE_LOG_WARN("[present] GetBuffer falló; sin textura limpia");
            g_clean.device->Release();
            g_clean.device = nullptr;
            g_installed.exchange(false);
            return false;
        }
        D3D11_TEXTURE2D_DESC desc{};
        back->GetDesc(&desc);
        back->Release();

        desc.MiscFlags |= D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
        desc.BindFlags &= ~D3D11_BIND_UNORDERED_ACCESS;
        HRESULT hr = g_clean.device->CreateTexture2D(&desc, nullptr, &g_clean.texture);
        if (FAILED(hr) || !g_clean.texture)
        {
            CORE_LOG_WARN("[present] CreateTexture2D compartida falló (hr=0x%08X)", static_cast<unsigned>(hr));
            g_clean.device->Release();
            g_clean.device = nullptr;
            g_installed.exchange(false);
            return false;
        }

        // Hook de Present.
        g_original_present = reinterpret_cast<tPresent>(present_fn);
        g_hooked_present_fn = present_fn;
        if (MH_Initialize() != MH_OK ||
            MH_CreateHook(present_fn, reinterpret_cast<void*>(&hk_Present),
                          reinterpret_cast<void**>(&g_original_present)) != MH_OK ||
            MH_EnableHook(present_fn) != MH_OK)
        {
            CORE_LOG_WARN("[present] MinHook falló sobre Present");
            g_hooked_present_fn = nullptr;
            g_clean.texture->Release();
            g_clean.texture = nullptr;
            g_clean.device->Release();
            g_clean.device = nullptr;
            g_installed.exchange(false);
            return false;
        }

        CORE_LOG_INFO("[present] hook de Present instalado (índice %zu, fn=%p)", IDX_PRESENT, present_fn);
        return true;
    }

    void uninstall()
    {
        if (!g_installed.exchange(false))
            return;
        if (g_hooked_present_fn)
        {
            MH_DisableHook(g_hooked_present_fn);
            MH_RemoveHook(g_hooked_present_fn);
            g_hooked_present_fn = nullptr;
        }
        {
            std::lock_guard lk(g_clean.mtx);
            if (g_clean.texture) { g_clean.texture->Release(); g_clean.texture = nullptr; }
            if (g_clean.device) { g_clean.device->Release(); g_clean.device = nullptr; }
            g_clean.context = nullptr;
            g_clean.valid = false;
        }
        if (g_shared)
            InterlockedExchange(&g_shared->clean_frame_ready, 0);
        CORE_LOG_INFO("[present] hook desinstalado y recursos liberados");
    }

    bool is_installed() { return g_installed.load(); }

    ID3D11Texture2D* acquire_clean_frame()
    {
        if (!g_clean.texture)
            return nullptr;
        std::lock_guard lk(g_clean.mtx);
        if (!g_clean.valid)
            return nullptr;
        g_clean.texture->AddRef();
        return g_clean.texture;
    }

    void release_clean_frame(ID3D11Texture2D* tex)
    {
        if (tex) tex->Release();
    }

    HANDLE duplicate_clean_frame_nt_handle()
    {
        if (!g_clean.texture || !g_clean.device)
            return nullptr;
        std::lock_guard lk(g_clean.mtx);
        if (!g_clean.valid)
            return nullptr;
        HANDLE handle = nullptr;
        const HRESULT hr = g_clean.device->CreateSharedHandle(
            g_clean.texture, nullptr, TEXTURESHAREVIEW, nullptr, &handle);
        if (FAILED(hr) || !handle)
            return nullptr;
        return handle;
    }

    void notify_frame_consumed()
    {
        // Métrica reservada: el pacing lo mide la capa DXGI con QPC.
    }
} // namespace sf::core::present