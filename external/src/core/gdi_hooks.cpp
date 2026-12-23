// gdi_hooks.cpp — Bypass de captura GDI (BitBlt / StretchBlt / PrintWindow).
//
// Reproduce la lógica del original: cuando una captura GDI está en curso se
// suprime el overlay (flag en estado compartido que consume la UI) y se
// contabiliza. El flag de anti-aliasing del módulo de screenshots del juego
// SOLO se lee, nunca se escribe (offset delicado sin verificación).
#include "gdi_hooks.h"
#include "core_log.h"
#include "../shared/offsets_map.h"

#include <MinHook.h>
#include <atomic>

namespace sf::core::gdi
{
    namespace
    {
        SharedState* g_shared = nullptr;
        Stats* g_stats = nullptr;
        std::atomic<bool> g_installed{false};
        std::atomic<long> g_capturing{0};

        typedef BOOL(WINAPI* tBitBlt)(HDC, int, int, int, int, HDC, int, int, DWORD);
        typedef BOOL(WINAPI* tStretchBlt)(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);
        typedef BOOL(WINAPI* tPrintWindow)(HWND, HDC, UINT);

        tBitBlt g_orig_bitblt = nullptr;
        tStretchBlt g_orig_stretchblt = nullptr;
        tPrintWindow g_orig_printwindow = nullptr;

        void* g_fn_bitblt = nullptr;
        void* g_fn_stretchblt = nullptr;
        void* g_fn_printwindow = nullptr;

        struct ScopedCapture
        {
            ScopedCapture()
            {
                InterlockedIncrement(&g_capturing);
                if (g_shared)
                {
                    InterlockedExchange(&g_shared->overlay_suppressed, 1);
                    InterlockedIncrement64(&g_shared->screenshots_seen);
                }
            }
            ~ScopedCapture()
            {
                InterlockedDecrement(&g_capturing);
                if (g_shared && InterlockedCompareExchange(&g_capturing, 0, 0) == 0)
                    InterlockedExchange(&g_shared->overlay_suppressed, 0);
            }
        };

        BOOL WINAPI hk_BitBlt(HDC d, int x, int y, int cx, int cy, HDC s, int x1, int y1, DWORD rop)
        {
            ScopedCapture cap;
            if (g_stats) InterlockedIncrement(&g_stats->bitblt_calls);
            return g_orig_bitblt ? g_orig_bitblt(d, x, y, cx, cy, s, x1, y1, rop) : FALSE;
        }

        BOOL WINAPI hk_StretchBlt(HDC d, int x, int y, int cx, int cy,
                                  HDC s, int x1, int y1, int sx, int sy, DWORD rop)
        {
            ScopedCapture cap;
            if (g_stats) InterlockedIncrement(&g_stats->stretchblt_calls);
            return g_orig_stretchblt ? g_orig_stretchblt(d, x, y, cx, cy, s, x1, y1, sx, sy, rop) : FALSE;
        }

        BOOL WINAPI hk_PrintWindow(HWND hwnd, HDC hdc, UINT flags)
        {
            ScopedCapture cap;
            if (g_stats) InterlockedIncrement(&g_stats->printwindow_calls);
            return g_orig_printwindow ? g_orig_printwindow(hwnd, hdc, flags) : FALSE;
        }

        bool hook_one(void** fn_out, void* stub, void** orig_out, const char* name)
        {
            if (!*fn_out)
            {
                CORE_LOG_WARN("[gdi] %s no disponible; ruta sin cubrir", name);
                return false;
            }
            if (MH_CreateHook(*fn_out, stub, orig_out) != MH_OK ||
                MH_EnableHook(*fn_out) != MH_OK)
            {
                CORE_LOG_WARN("[gdi] MinHook falló sobre %s", name);
                *fn_out = nullptr;
                return false;
            }
            CORE_LOG_INFO("[gdi] hook puesto en %s", name);
            return true;
        }
    }

    bool install(SharedState* shared, Stats* stats)
    {
        if (g_installed.exchange(true))
            return true; // idempotente
        g_shared = shared;
        g_stats = stats;

        if (MH_Initialize() != MH_OK)
        {
            CORE_LOG_ERROR("[gdi] MH_Initialize falló");
            g_installed.exchange(false);
            return false;
        }

        HMODULE gdi32 = GetModuleHandleW(L"gdi32.dll");
        HMODULE user32 = GetModuleHandleW(L"user32.dll");

        g_fn_bitblt = gdi32 ? reinterpret_cast<void*>(
            reinterpret_cast<tBitBlt>(GetProcAddress(gdi32, "BitBlt"))) : nullptr;
        g_fn_stretchblt = gdi32 ? reinterpret_cast<void*>(
            reinterpret_cast<tStretchBlt>(GetProcAddress(gdi32, "StretchBlt"))) : nullptr;
        g_fn_printwindow = user32 ? reinterpret_cast<void*>(
            reinterpret_cast<tPrintWindow>(GetProcAddress(user32, "PrintWindow"))) : nullptr;

        bool any = false;
        any |= hook_one(&g_fn_bitblt, reinterpret_cast<void*>(&hk_BitBlt),
                        reinterpret_cast<void**>(&g_orig_bitblt), "gdi32!BitBlt");
        any |= hook_one(&g_fn_stretchblt, reinterpret_cast<void*>(&hk_StretchBlt),
                        reinterpret_cast<void**>(&g_orig_stretchblt), "gdi32!StretchBlt");
        any |= hook_one(&g_fn_printwindow, reinterpret_cast<void*>(&hk_PrintWindow),
                        reinterpret_cast<void**>(&g_orig_printwindow), "user32!PrintWindow");

        if (!any)
        {
            CORE_LOG_WARN("[gdi] ningún hook GDI instalado");
            g_installed.exchange(false);
        }
        else if (g_shared)
        {
            InterlockedExchange(&g_shared->route_gdi, static_cast<LONG>(RouteStatus::Active));
        }
        return any;
    }

    void uninstall()
    {
        if (!g_installed.exchange(false))
            return;

        if (g_fn_bitblt) { MH_DisableHook(g_fn_bitblt); MH_RemoveHook(g_fn_bitblt); g_fn_bitblt = nullptr; }
        if (g_fn_stretchblt) { MH_DisableHook(g_fn_stretchblt); MH_RemoveHook(g_fn_stretchblt); g_fn_stretchblt = nullptr; }
        if (g_fn_printwindow) { MH_DisableHook(g_fn_printwindow); MH_RemoveHook(g_fn_printwindow); g_fn_printwindow = nullptr; }

        g_orig_bitblt = nullptr;
        g_orig_stretchblt = nullptr;
        g_orig_printwindow = nullptr;

        if (g_shared)
        {
            InterlockedExchange(&g_shared->route_gdi, static_cast<LONG>(RouteStatus::NotInstalled));
            InterlockedExchange(&g_shared->overlay_suppressed, 0);
        }
        CORE_LOG_INFO("[gdi] hooks desinstalados");
    }

    bool is_installed() { return g_installed.load(); }

    bool capturing() { return InterlockedCompareExchange(&g_capturing, 0, 0) != 0; }

    int read_aa_flag()
    {
        // Lectura protegida del flag de anti-aliasing (SSMODULE + 0x14),
        // igual que el original. NUNCA se escribe: OFFSET_FLAG/SSMODULE no
        // están verificados contra la versión actual. Si la lectura falla,
        // -1 (desconocido) y la UI lo muestra como no disponible.
        __try
        {
            const auto ssmodule = *reinterpret_cast<uintptr_t*>(
                reinterpret_cast<uintptr_t>(bf4_offsets::OFF_OFFSET_SSMODULE));
            if (ssmodule == 0)
                return -1;
            return *reinterpret_cast<int*>(ssmodule + 0x14);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return -1;
        }
    }
} // namespace sf::core::gdi