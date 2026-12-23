// dxgi_layer.cpp — Implementación de la capa DXGI Desktop Duplication.
//
// Regla maestra: ningún fallo deja al juego sin renderizar, sin poder
// capturarse, ni bloquea al capturador. Ante la duda, fotograma original.
#include "dxgi_layer.h"
#include "present_hook.h"
#include "core_log.h"

#include <MinHook.h>
#include <atomic>
#include <mutex>
#include <timed_mutex>
#include <thread>
#include <vector>
#include <chrono>

namespace sf::core::dxgi_layer
{
    namespace
    {
        // -------------------------------------------------------------------
        // Estado global de la capa
        // -------------------------------------------------------------------
        std::atomic<bool> g_installed{false};
        std::atomic<bool> g_closing{false};
        std::atomic<long>  g_inflight{0};          // llamadas en vuelo al stub

        // Guarda de reentrancia por hilo SIN thread_local (evita TLS estático,
        // que complicaría el manual mapping). Slots fijos con CAS: si el hilo
        // actual ya está dentro del stub, se trata como reentrancia.
        constexpr int MAX_STUB_THREADS = 8;
        std::atomic<DWORD> g_stub_threads[MAX_STUB_THREADS] = {};
        struct StubGuard
        {
            bool owned = false;
            ~StubGuard()
            {
                if (owned)
                {
                    const DWORD tid = GetCurrentThreadId();
                    for (auto& slot : g_stub_threads)
                    {
                        DWORD expected = tid;
                        InterlockedCompareExchange(&slot, 0, expected);
                    }
                }
            }
        };
        bool claim_stub_thread()
        {
            const DWORD tid = GetCurrentThreadId();
            for (auto& slot : g_stub_threads)
            {
                DWORD expected = 0;
                if (InterlockedCompareExchange(&slot, tid, expected) == 0)
                    return true; // reclamado
                if (InterlockedCompareExchange(&slot, 0, 0) == tid)
                    return false; // ya dentro: reentrancia
            }
            return true; // sin slots libres: se permite (degrada a sin guarda)
        }

        SharedState* g_shared = nullptr;
        InstallResult g_result;

        void* g_hooked_fn = nullptr;               // dirección enganchada (para unhook)
        void** g_hooked_vtable_entry = nullptr;    // entrada de vtable parcheada (respaldo)
        void*  g_vtable_object = nullptr;          // objeto dueño de la vtable parcheada
        void*  g_vtable_original_entry = nullptr;
        bool   g_using_vtable_fallback = false;

        typedef HRESULT(STDMETHODCALLTYPE* tAcquireNextFrame)(
            void* pDup, UINT TimeoutInMilliseconds,
            DXGI_OUTDUPL_FRAME_INFO* pFrameInfo, IDXGIResource** ppDesktopResource);
        tAcquireNextFrame g_original = nullptr;

        ULONGLONG g_qpc_freq = 0;
        ULONGLONG qpc_now()
        {
            if (g_qpc_freq == 0)
            {
                LARGE_INTEGER f;
                QueryPerformanceFrequency(&f);
                g_qpc_freq = static_cast<ULONGLONG>(f.QuadPart);
            }
            LARGE_INTEGER li;
            QueryPerformanceCounter(&li);
            return static_cast<uint64_t>(li.QuadPart);
        }

        // Mutex del contexto inmediato del juego: CopyResource no es reentrante.
        std::timed_mutex g_ctx_mutex;

        // Textura limpia abierta en el dispositivo del capturador.
        struct CleanFrameCache
        {
            ID3D11Device* device = nullptr;
            ID3D11Texture2D* texture = nullptr;
            ULONGLONG opened_tick = 0;
        };
        std::mutex g_clean_mutex;
        CleanFrameCache g_clean;

        // Emparejamiento salida<->juego.
        struct GameWindowCache
        {
            HWND hwnd = nullptr;
            RECT rect = {};
            ULONGLONG tick = 0;
            bool valid = false;
        };
        std::mutex g_window_mutex;
        GameWindowCache g_window;

        // Contabilidad de degradación (escalera, códigos estables).
        struct FailureWindow
        {
            uint32_t frames = 0;
            uint32_t failures = 0;
            uint32_t consecutive = 0;
        };
        FailureWindow g_window_stats;
        std::atomic<bool> g_auto_disabled{false};
        std::atomic<long> g_pacing_avg_us{0};

        // Log de degradación con límite de frecuencia (1/segundo).
        ULONGLONG g_last_degradation_log_qpc = 0;

        // Un solo fotograma sustituido por frame de presentación.
        uint64_t g_last_swapped_present_time = 0;
        void*    g_last_swapped_texture = nullptr;

        void set_route(RouteStatus st)
        {
            if (g_shared)
                InterlockedExchange(&g_shared->route_dxgi, static_cast<LONG>(st));
        }

        void record_degradation(DegradationCode code, const char* detail)
        {
            if (g_shared)
            {
                InterlockedExchange(&g_shared->last_degradation, static_cast<LONG>(code));
                InterlockedIncrement64(&g_shared->degradation_total);
                if (detail)
                {
                    _snprintf_s(g_shared->last_degradation_detail,
                        sizeof(g_shared->last_degradation_detail),
                        _TRUNCATE, "%s", detail);
                }
                g_shared->last_degradation_qpc = qpc_now();
            }

            // Límite de frecuencia: como máximo una entrada por segundo.
            const ULONGLONG now = qpc_now();
            if (now - g_last_degradation_log_qpc < g_qpc_freq)
                return;
            g_last_degradation_log_qpc = now;

            char buf[224];
            _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "[dxgi] degradación code=%u detail=%s",
                static_cast<unsigned>(code), detail ? detail : "");
            CORE_LOG_INFO("%s", buf);
        }

        void note_failure()
        {
            ++g_window_stats.frames;
            ++g_window_stats.failures;
            ++g_window_stats.consecutive;

            // Caso 6: cinco fallos consecutivos o >10 % en una ventana de 300.
            const bool window_full = g_window_stats.frames >= 300;
            const bool too_many_consecutive = g_window_stats.consecutive >= 5;
            const bool too_many_pct = window_full &&
                (100.0 * g_window_stats.failures / g_window_stats.frames) > 10.0;

            if (too_many_consecutive || too_many_pct)
            {
                if (!g_auto_disabled.exchange(true))
                {
                    if (g_shared)
                    {
                        InterlockedExchange(&g_shared->auto_disabled, 1);
                        set_route(RouteStatus::Disabled);
                    }
                    record_degradation(DegradationCode::ThresholdAutoDisable,
                        "auto-desactivación: 5 fallos consecutivos o >10% en 300 frames");
                    CORE_LOG_WARN("[dxgi] capa auto-desactivada por umbral de fallos");
                }
            }
            if (window_full)
            {
                g_window_stats.frames = 0;
                g_window_stats.failures = 0;
            }
        }

        void note_success()
        {
            g_window_stats.consecutive = 0;
            ++g_window_stats.frames;
            if (g_window_stats.frames >= 300)
            {
                g_window_stats.frames = 0;
                g_window_stats.failures = 0;
            }
        }

        // -------------------------------------------------------------------
        // Emparejamiento de salida con la ventana del juego
        // -------------------------------------------------------------------
        bool refresh_game_window_cache()
        {
            const ULONGLONG now = qpc_now();
            std::lock_guard lk(g_window_mutex);
            if (g_window.valid && now - g_window.tick < g_qpc_freq / 2) // media actualización
                return true;
            g_window.tick = now;

            if (!g_window.hwnd || !IsWindow(g_window.hwnd))
                g_window.hwnd = FindWindowW(L"Battlefield 4", nullptr);
            if (!g_window.hwnd || !IsWindow(g_window.hwnd))
            {
                g_window.valid = false;
                return false;
            }
            if (IsIconic(g_window.hwnd))
            {
                g_window.valid = false; // minimizada: sin sustitución
                return false;
            }
            RECT r;
            if (!GetWindowRect(g_window.hwnd, &r))
            {
                g_window.valid = false;
                return false;
            }
            // Ventana fuera de pantalla (monitor desconectado): sin sustitución.
            const MONITORINFOEXW mi{ sizeof(mi) };
            if (!GetMonitorInfoW(MonitorFromWindow(g_window.hwnd, MONITOR_DEFAULTTONULL), &mi))
            {
                g_window.valid = false;
                return false;
            }
            g_window.rect = r;
            g_window.valid = true;
            return true;
        }

        bool output_matches_game(const DXGI_OUTPUT_DESC& desc)
        {
            if (!refresh_game_window_cache())
                return false;
            std::lock_guard lk(g_window_mutex);
            if (!g_window.valid)
                return false;

            const RECT out = desc.DesktopCoordinates;
            const RECT& win = g_window.rect;

            // ¿La ventana está minimizada, fuera de pantalla o no intersecta?
            const LONG left = max(out.left, win.left);
            const LONG top = max(out.top, win.top);
            const LONG right = min(out.right, win.right);
            const LONG bottom = min(out.bottom, win.bottom);
            if (left >= right || top >= bottom)
                return false;

            // Solo se sustituye cuando la salida corresponde al monitor del
            // juego: el centro de la ventana cae dentro de la salida.
            const LONG cx = (win.left + win.right) / 2;
            const LONG cy = (win.top + win.bottom) / 2;
            return cx >= out.left && cx < out.right && cy >= out.top && cy < out.bottom;
        }

        // -------------------------------------------------------------------
        // Origen del fotograma limpio (multi-dispositivo)
        // -------------------------------------------------------------------
        void close_clean_cache_locked()
        {
            if (g_clean.texture) { g_clean.texture->Release(); g_clean.texture = nullptr; }
            if (g_clean.device) { g_clean.device->Release(); g_clean.device = nullptr; }
        }

        // Abre la textura limpia en el dispositivo del capturador.
        bool open_clean_on_capturer(ID3D11Device* capturer_d3d, IDXGIDevice* dxgi_device)
        {
            std::lock_guard lk(g_clean_mutex);

            HANDLE nt = present::duplicate_clean_frame_nt_handle();
            if (!nt)
                return false;

            ID3D11Texture2D* tex = nullptr;
            const HRESULT hr = capturer_d3d
                ? capturer_d3d->OpenSharedResource(nt, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex))
                : (dxgi_device ? E_FAIL : E_FAIL);
            CloseHandle(nt);
            if (FAILED(hr) || !tex)
            {
                if (tex) tex->Release();
                return false;
            }

            ID3D11Device* dev = nullptr;
            if (FAILED(dxgi_device->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&dev))) || !dev)
            {
                tex->Release();
                return false;
            }

            close_clean_cache_locked();
            g_clean.device = dev;
            g_clean.texture = tex;
            g_clean.opened_tick = qpc_now();
            return true;
        }

        // -------------------------------------------------------------------
        // Respaldo BitBlt del área cliente (agnóstico de dispositivo)
        // -------------------------------------------------------------------
        bool bitblt_fallback_into(ID3D11Device* dst_device, ID3D11Texture2D* dst_tex)
        {
            if (!dst_device || !dst_tex || !refresh_game_window_cache())
                return false;

            RECT win;
            HWND hwnd;
            {
                std::lock_guard lk(g_window_mutex);
                if (!g_window.valid) return false;
                win = g_window.rect;
                hwnd = g_window.hwnd;
            }
            const int w = win.right - win.left;
            const int h = win.bottom - win.top;
            if (w <= 0 || h <= 0)
                return false;

            D3D11_TEXTURE2D_DESC td{};
            dst_tex->GetDesc(&td);
            if (td.Width < (UINT)w || td.Height < (UINT)h)
                return false;

            HDC wnd_dc = GetDC(hwnd);
            if (!wnd_dc)
                return false;

            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = w;
            bmi.bmiHeader.biHeight = -h; // top-down
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            void* bits = nullptr;
            HDC mem_dc = CreateCompatibleDC(wnd_dc);
            HBITMAP dib = CreateDIBSection(wnd_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);

            bool ok = false;
            if (mem_dc && dib && bits)
            {
                SelectObject(mem_dc, dib);
                const BOOL bb = BitBlt(mem_dc, 0, 0, w, h, wnd_dc, 0, 0, SRCCOPY);
                if (bb)
                {
                    D3D11_SUBRESOURCE_DATA srd{ bits, static_cast<UINT>(w * 4), 0 };
                    D3D11_TEXTURE2D_DESC up_desc{};
                    up_desc.Width = (UINT)w;
                    up_desc.Height = (UINT)h;
                    up_desc.MipLevels = 1;
                    up_desc.ArraySize = 1;
                    up_desc.SampleDesc.Count = 1;
                    up_desc.Usage = D3D11_USAGE_DEFAULT;
                    up_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    up_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                    ID3D11Texture2D* uploaded = nullptr;
                    if (SUCCEEDED(dst_device->CreateTexture2D(&up_desc, &srd, &uploaded)) && uploaded)
                    {
                        // Recorte al mínimo común si el tamaño difiere.
                        D3D11_BOX box{};
                        box.right = min((UINT)w, td.Width);
                        box.bottom = min((UINT)h, td.Height);
                        box.front = 1;
                        auto* ctx = dst_device->GetImmediateContext();
                        if (ctx)
                        {
                            if (g_ctx_mutex.try_lock())
                            {
                                ctx->CopySubresourceRegion(dst_tex, 0, 0, 0, 0, uploaded, 0, &box);
                                g_ctx_mutex.unlock();
                                ok = true;
                            }
                        }
                        uploaded->Release();
                    }
                }
            }

            ReleaseDC(hwnd, wnd_dc);
            if (dib) DeleteObject(dib);
            if (mem_dc) DeleteDC(mem_dc);
            return ok;
        }

        // -------------------------------------------------------------------
        // Stub de AcquireNextFrame
        // -------------------------------------------------------------------
        HRESULT STDMETHODCALLTYPE hk_AcquireNextFrame(void* pDup, UINT timeout_ms,
                                                      DXGI_OUTDUPL_FRAME_INFO* pFrameInfo,
                                                      IDXGIResource** ppDesktopResource)
        {
            // Reentrancia, cierre o auto-desactivación: llamada original directa.
            const bool reentrant = !claim_stub_thread();
            if (reentrant || g_closing.load(std::memory_order_relaxed) ||
                g_auto_disabled.load(std::memory_order_relaxed) || !g_original)
            {
                return g_original ? g_original(pDup, timeout_ms, pFrameInfo, ppDesktopResource)
                                  : DXGI_ERROR_INVALID_CALL;
            }

            StubGuard guard;
            guard.owned = true;
            InterlockedIncrement(&g_inflight);

            const ULONGLONG t_start = qpc_now();
            HRESULT hr_out = DXGI_ERROR_INVALID_CALL;

            __try
            {
                // La llamada real va PRIMERO, fuera de locks; el trabajo
                // ocurre después y nunca extiende el timeout.
                hr_out = g_original(pDup, timeout_ms, pFrameInfo, ppDesktopResource);

                // No se tocan los parámetros de salida si la llamada falla.
                if (FAILED(hr_out) || !ppDesktopResource || !*ppDesktopResource)
                {
                    if (hr_out == DXGI_ERROR_DEVICE_REMOVED || hr_out == DXGI_ERROR_DEVICE_RESET)
                    {
                        // Caso 8: liberar texturas; reconstrucción en siguiente llamada.
                        std::lock_guard lk(g_clean_mutex);
                        close_clean_cache_locked();
                        record_degradation(DegradationCode::DeviceRemovedRebuild,
                            "DEVICE_REMOVED/RESET: texturas liberadas, reconstrucción pendiente");
                    }
                    __leave;
                }

                // Coste cero si no hay nada que ocultar (overlay visible o ESP).
                const bool overlay_visible = g_shared &&
                    (InterlockedCompareExchange(&g_shared->menu_visible, 0, 0) != 0 ||
                     InterlockedCompareExchange(&g_shared->esp_active, 0, 0) != 0);
                if (!overlay_visible)
                    __leave;

                IDXGIResource* res = *ppDesktopResource;

                // Emparejamiento de salida con la ventana del juego.
                {
                    auto** vtable = *reinterpret_cast<***>(pDup);
                    typedef HRESULT(STDMETHODCALLTYPE* tGetDesc)(void*, DXGI_OUTPUT_DESC*);
                    const auto get_desc = reinterpret_cast<tGetDesc>(vtable[IDX_GET_DESC]);
                    DXGI_OUTPUT_DESC out_desc{};
                    if (get_desc && SUCCEEDED(get_desc(pDup, &out_desc)) && !output_matches_game(out_desc))
                        __leave; // otra salida: fotograma original sin trabajo
                }

                ID3D11Texture2D* frame_tex = nullptr;
                if (FAILED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&frame_tex))) || !frame_tex)
                {
                    note_failure();
                    record_degradation(DegradationCode::FormatMismatchClipped,
                        "recurso del fotograma no es ID3D11Texture2D");
                    __leave;
                }

                // Máximo una sustitución por fotograma de presentación.
                const uint64_t present_time = pFrameInfo
                    ? static_cast<uint64_t>(pFrameInfo->LastPresentTime.QuadPart) : 0;
                if (present_time != 0 && frame_tex == g_last_swapped_texture &&
                    present_time == g_last_swapped_present_time)
                {
                    frame_tex->Release();
                    __leave;
                }

                // Dispositivo del capturador (QueryInterface desde la duplicación).
                IDXGIDevice* dxgi_dev = nullptr;
                if (FAILED(res->GetDevice(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi_dev))) || !dxgi_dev)
                {
                    frame_tex->Release();
                    note_failure();
                    record_degradation(DegradationCode::DeviceUnavailable,
                        "GetDevice del dispositivo capturador falló");
                    __leave;
                }

                ID3D11Device* capturer_d3d = nullptr;
                if (FAILED(dxgi_dev->QueryInterface(__uuidof(ID3D11Device), reinterpret_cast<void**>(&capturer_d3d))) || !capturer_d3d)
                {
                    dxgi_dev->Release();
                    frame_tex->Release();
                    note_failure();
                    record_degradation(DegradationCode::DeviceUnavailable,
                        "ID3D11Device del capturador no obtenible");
                    __leave;
                }

                // Textura limpia en el dispositivo del capturador (obligatorio:
                // CopyResource entre dispositivos distintos falla).
                {
                    std::lock_guard lk(g_clean_mutex);
                    const bool stale = !g_clean.texture ||
                        qpc_now() - g_clean.opened_tick > g_qpc_freq * 2;
                    if (stale)
                    {
                        close_clean_cache_locked();
                        if (!open_clean_on_capturer(capturer_d3d, dxgi_dev))
                        {
                            // Caso 3: degradar a BitBlt del área cliente.
                            close_clean_cache_locked();
                            const bool bb = bitblt_fallback_into(capturer_d3d, frame_tex);
                            if (bb)
                            {
                                note_success();
                                g_last_swapped_texture = frame_tex;
                                g_last_swapped_present_time = present_time;
                                if (g_shared)
                                    InterlockedIncrement64(&g_shared->dd_frames_swapped);
                                record_degradation(DegradationCode::SharedOpenFailed,
                                    "textura compartida no abrible; BitBlt de respaldo usado");
                            }
                            else
                            {
                                note_failure();
                                record_degradation(DegradationCode::DeviceUnavailable,
                                    "sin textura limpia ni BitBlt viable: fotograma original");
                            }
                            dxgi_dev->Release();
                            capturer_d3d->Release();
                            frame_tex->Release();
                            __leave;
                        }
                    }
                }

                ID3D11Texture2D* clean = nullptr;
                {
                    std::lock_guard lk(g_clean_mutex);
                    clean = g_clean.texture;
                    if (clean) clean->AddRef();
                }

                if (clean)
                {
                    D3D11_TEXTURE2D_DESC cd{}, fd{};
                    clean->GetDesc(&cd);
                    frame_tex->GetDesc(&fd);

                    auto* ctx = capturer_d3d->GetImmediateContext();
                    bool did_copy = false;

                    if (ctx && g_ctx_mutex.try_lock())
                    {
                        // Copia por regiones recortada al mínimo común (caso 4).
                        D3D11_BOX box{};
                        box.right = min(cd.Width, fd.Width);
                        box.bottom = min(cd.Height, fd.Height);
                        box.front = 1;
                        if (box.right > 0 && box.bottom > 0)
                        {
                            ctx->CopySubresourceRegion(frame_tex, 0, 0, 0, 0, clean, 0, &box);
                            did_copy = true;
                            if (cd.Width != fd.Width || cd.Height != fd.Height)
                                record_degradation(DegradationCode::FormatMismatchClipped,
                                    "copia recortada al mínimo común");
                        }
                        g_ctx_mutex.unlock();
                    }
                    else if (!ctx)
                    {
                        // Caso 5: contexto no obtenible -> fotograma original.
                        record_degradation(DegradationCode::ReentrantFrameOriginal,
                            "contexto inmediato no disponible");
                    }
                    else
                    {
                        // Caso 5: mutex tomado -> fotograma original sin esperar.
                        record_degradation(DegradationCode::ReentrantFrameOriginal,
                            "contexto ocupado (try_lock falló)");
                    }

                    if (did_copy)
                    {
                        note_success();
                        g_last_swapped_texture = frame_tex;
                        g_last_swapped_present_time = present_time;
                        if (g_shared)
                            InterlockedIncrement64(&g_shared->dd_frames_swapped);
                    }
                    else
                    {
                        note_failure();
                    }
                    clean->Release();
                }
                else
                {
                    note_failure();
                    record_degradation(DegradationCode::SharedOpenFailed,
                        "textura limpia no disponible en este dispositivo");
                }

                dxgi_dev->Release();
                capturer_d3d->Release();
                frame_tex->Release();
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                // Caso 10: excepción en stub -> contabilizada, nunca propagada.
                note_failure();
                record_degradation(DegradationCode::StubException, "excepción SEH en stub");
            }

            // Pacing: media móvil del trabajo extra (umbral 1,5 ms, caso 7).
            const ULONGLONG elapsed = qpc_now() - t_start;
            const long elapsed_us = static_cast<long>(elapsed * 1000000ull / (g_qpc_freq ? g_qpc_freq : 1));
            const long prev = g_pacing_avg_us.load(std::memory_order_relaxed);
            const long next = prev - (prev >> 3) + (elapsed_us >> 3);
            g_pacing_avg_us.store(next, std::memory_order_relaxed);
            if (g_shared)
                g_shared->hook_overhead_ms = static_cast<float>(next) / 1000.f;
            if (next > 1500 && g_shared &&
                InterlockedCompareExchange(&g_shared->route_dxgi, 0, 0) == static_cast<LONG>(RouteStatus::Active))
            {
                record_degradation(DegradationCode::FramePacingOverload,
                    "media móvil de sobrecarga > 1,5 ms");
            }

            InterlockedDecrement(&g_inflight);
            return hr_out;
        }

        // -------------------------------------------------------------------
        // Verificación de prólogo y segmento de dxgi.dll
        // -------------------------------------------------------------------
        bool address_inside_dxgi(void* fn)
        {
            HMODULE dxgi = GetModuleHandleW(L"dxgi.dll");
            if (!dxgi)
                return false;
            const auto base = reinterpret_cast<uintptr_t>(dxgi);
            const auto image = reinterpret_cast<PIMAGE_DOS_HEADER>(base);
            if (image->e_magic != IMAGE_DOS_SIGNATURE)
                return false;
            const auto nt = reinterpret_cast<PIMAGE_NT_HEADERS>(base + image->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE)
                return false;
            const auto addr = reinterpret_cast<uintptr_t>(fn);
            return addr >= base && addr < base + nt->OptionalHeader.SizeOfImage;
        }

        bool prologue_ok(void* fn, UINT8* matched_sig)
        {
            // Firmas de prólogo plausibles para funciones COM de dxgi.dll.
            // NO VERIFICADAS contra una build concreta de Windows en este
            // entorno: se registran en el log la firma usada y la versión del
            // módulo para diagnosticar tras una actualización de Windows.
            static const UINT8 signatures[][6] = {
                { 0x48, 0x89, 0x5C, 0x24, 0x00, 0x00 }, // mov [rsp+xx], rbx
                { 0x48, 0x89, 0x74, 0x24, 0x00, 0x00 }, // mov [rsp+xx], rsi
                { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x00 }, // push rbx; sub rsp, xx
                { 0x48, 0x89, 0x4C, 0x24, 0x00, 0x00 }, // mov [rsp+xx], rcx
                { 0x4C, 0x8B, 0xDC, 0x49, 0x8B, 0xD5 }, // mov r11,r12; mov r10,r13
            };
            UINT8 bytes[6] = {};
            SIZE_T got = 0;
            if (!ReadProcessMemory(GetCurrentProcess(), fn, bytes, 6, &got) || got != 6)
                return false;
            for (const auto& sig : signatures)
            {
                bool match = true;
                for (int i = 0; i < 6; ++i)
                {
                    if (sig[i] != 0x00 && bytes[i] != sig[i]) { match = false; break; }
                }
                if (match && matched_sig)
                {
                    matched_sig[0] = bytes[0]; matched_sig[1] = bytes[1];
                    matched_sig[2] = bytes[2]; matched_sig[3] = bytes[3];
                    matched_sig[4] = bytes[4]; matched_sig[5] = bytes[5];
                }
                if (match)
                    return true;
            }
            return false;
        }
    } // namespace

    // -----------------------------------------------------------------------
    // API pública
    // -----------------------------------------------------------------------
    InstallResult install(SharedState* shared)
    {
        g_shared = shared;
        g_result = InstallResult{};

        if (g_installed.exchange(true))
            return g_result; // idempotente: enlazar dos veces no duplica nada

        auto fail_unsupported = [&](DegradationCode code, const char* detail)
        {
            g_result.status = RouteStatus::Unsupported;
            g_result.code = code;
            _snprintf_s(g_result.detail, sizeof(g_result.detail), _TRUNCATE, "%s", detail);
            g_installed.exchange(false);
            set_route(g_result.status);
            record_degradation(code, detail);
            CORE_LOG_WARN("[dxgi] capa no instalada: %s", detail);
        };

        // Resolver la dirección de AcquireNextFrame creando una duplicación
        // propia sobre la salida del juego. El hook MinHook sobre ESA dirección
        // cubre todas las instancias, incluidas las del capturador.
        ID3D11Device* game_d3d = present::get_game_device();
        if (!game_d3d)
        {
            fail_unsupported(DegradationCode::DeviceUnavailable,
                "dispositivo D3D11 del juego no obtenible (OFFSET_DXRENDERER)");
            return g_result;
        }

        IDXGIAdapter1* adapter = nullptr;
        IDXGIOutput1* output1 = nullptr;
        IDXGIOutputDuplication* dup = nullptr;

        {
            IDXGIFactory1* factory = nullptr;
            if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) && factory)
            {
                for (UINT ai = 0;; ++ai)
                {
                    IDXGIAdapter1* a = nullptr;
                    if (FAILED(factory->EnumAdapters1(ai, &a)) || !a) break;
                    for (UINT oi = 0;; ++oi)
                    {
                        IDXGIOutput* o = nullptr;
                        if (FAILED(a->EnumOutputs(oi, &o)) || !o) break;
                        IDXGIOutput1* o1 = nullptr;
                        if (SUCCEEDED(o->QueryInterface(__uuidof(IDXGIOutput1), reinterpret_cast<void**>(&o1))) && o1)
                        {
                            IDXGIOutputDuplication* d = nullptr;
                            if (SUCCEEDED(o1->DuplicateOutput(game_d3d, &d)) && d)
                            {
                                adapter = a; output1 = o1; dup = d;
                                o->Release();
                                break;
                            }
                            o1->Release();
                        }
                        o->Release();
                    }
                    if (dup) break;
                    a->Release();
                }
                factory->Release();
            }
        }

        if (!dup)
        {
            game_d3d->Release();
            fail_unsupported(DegradationCode::DeviceUnavailable,
                "no se pudo crear duplicación propia para resolver la función");
            return g_result;
        }

        auto** vtable = *reinterpret_cast<***>(dup);
        void* fn = vtable[IDX_ACQUIRE_NEXT_FRAME];

        {
            char buf[192];
            _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "[dxgi] índice AcquireNextFrame=%u (offsetof en compilación), dxgi=%s, fn=%p",
                static_cast<unsigned>(IDX_ACQUIRE_NEXT_FRAME), dxgi_module_version(), fn);
            CORE_LOG_INFO("%s", buf);
        }

        // Verificación 1: la dirección cae dentro del segmento de dxgi.dll.
        if (!address_inside_dxgi(fn))
        {
            dup->Release();
            if (output1) output1->Release();
            if (adapter) adapter->Release();
            game_d3d->Release();
            fail_unsupported(DegradationCode::IndexResolveFailed,
                "la función resuelta no cae dentro del segmento de dxgi.dll");
            return g_result;
        }

        // Verificación 2: prólogo de la función antes de escribir.
        UINT8 sig[6] = {};
        if (!prologue_ok(fn, sig))
        {
            dup->Release();
            if (output1) output1->Release();
            if (adapter) adapter->Release();
            game_d3d->Release();
            fail_unsupported(DegradationCode::PrologueMismatch,
                "prólogo de AcquireNextFrame no reconocido en esta build de dxgi.dll");
            return g_result;
        }
        {
            char buf[128];
            _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "[dxgi] prólogo verificado: %02X %02X %02X %02X %02X %02X",
                sig[0], sig[1], sig[2], sig[3], sig[4], sig[5]);
            CORE_LOG_INFO("%s", buf);
        }

        // MinHook sobre la función (mecanismo primario).
        g_original = reinterpret_cast<tAcquireNextFrame>(fn);
        g_hooked_fn = fn;

        bool mh_ok = false;
        if (MH_Initialize() == MH_OK &&
            MH_CreateHook(fn, reinterpret_cast<void*>(&hk_AcquireNextFrame),
                          reinterpret_cast<void**>(&g_original)) == MH_OK &&
            MH_EnableHook(fn) == MH_OK)
        {
            mh_ok = true;
        }

        if (mh_ok)
        {
            g_result.installed = true;
            g_result.status = RouteStatus::Active;
            _snprintf_s(g_result.detail, sizeof(g_result.detail), _TRUNCATE,
                "MinHook activo sobre AcquireNextFrame (fn=%p)", fn);
            set_route(RouteStatus::Active);
            CORE_LOG_INFO("[dxgi] capa instalada (MinHook)");
        }
        else
        {
            // Respaldo: parche de vtable de la duplicación propia. Cubre esta
            // instancia; las del capturador requerirían su propia instancia
            // (documentado como limitación: el respaldo es parcial).
            g_using_vtable_fallback = true;
            g_vtable_object = dup;
            g_hooked_vtable_entry = &vtable[IDX_ACQUIRE_NEXT_FRAME];
            g_vtable_original_entry = fn;

            // AddRef al objeto antes de parchear (restore solo si sigue el stub).
            auto** obj_vt = *reinterpret_cast<***>(dup);
            typedef LONG(STDMETHODCALLTYPE* tAddRef)(void*);
            if (obj_vt[IDX_ADDREF])
                reinterpret_cast<tAddRef>(obj_vt[IDX_ADDREF])(dup);

            DWORD old_protect = 0;
            if (VirtualProtect(g_hooked_vtable_entry, sizeof(void*), PAGE_EXECUTE_READWRITE, &old_protect))
            {
                *g_hooked_vtable_entry = reinterpret_cast<void*>(&hk_AcquireNextFrame);
                VirtualProtect(g_hooked_vtable_entry, sizeof(void*), old_protect, &old_protect);
                g_result.installed = true;
                g_result.status = RouteStatus::Degraded; // respaldo parcial: instance-bound
                _snprintf_s(g_result.detail, sizeof(g_result.detail), _TRUNCATE,
                    "MinHook falló; parche de vtable activo (cobertura parcial: solo esta instancia)");
                set_route(RouteStatus::Degraded);
                record_degradation(DegradationCode::MinHookFailed, g_result.detail);
                CORE_LOG_WARN("[dxgi] MinHook falló; respaldo de vtable instalado (parcial)");
            }
            else
            {
                // Caso 2 -> 1: ni MinHook ni vtable -> no instalado.
                g_using_vtable_fallback = false;
                g_hooked_vtable_entry = nullptr;
                game_d3d->Release();
                dup->Release();
                if (output1) output1->Release();
                if (adapter) adapter->Release();
                fail_unsupported(DegradationCode::VtablePatchFailed,
                    "MinHook y VirtualProtect sobre la vtable fallaron");
                return g_result;
            }
        }

        dup->Release();
        if (output1) output1->Release();
        if (adapter) adapter->Release();
        game_d3d->Release();
        return g_result;
    }

    void uninstall()
    {
        if (!g_installed.exchange(false))
            return;

        // 1) Bandera de cierre.
        g_closing.store(true);

        // 2) Unhook / restauración.
        if (g_using_vtable_fallback && g_hooked_vtable_entry)
        {
            // Restaurar antes de la espera y solo si sigue apuntando al stub.
            if (*g_hooked_vtable_entry == reinterpret_cast<void*>(&hk_AcquireNextFrame))
            {
                DWORD old_protect = 0;
                if (VirtualProtect(g_hooked_vtable_entry, sizeof(void*), PAGE_EXECUTE_READWRITE, &old_protect))
                {
                    *g_hooked_vtable_entry = g_vtable_original_entry;
                    VirtualProtect(g_hooked_vtable_entry, sizeof(void*), old_protect, &old_protect);
                    CORE_LOG_INFO("[dxgi] entrada de vtable restaurada");
                }
            }
            if (g_vtable_object)
            {
                auto** obj_vt = *reinterpret_cast<***>(g_vtable_object);
                typedef ULONG(STDMETHODCALLTYPE* tRelease)(void*);
                if (obj_vt && obj_vt[IDX_RELEASE])
                    reinterpret_cast<tRelease>(obj_vt[IDX_RELEASE])(g_vtable_object);
                g_vtable_object = nullptr;
            }
            g_using_vtable_fallback = false;
        }
        else if (g_hooked_fn)
        {
            MH_DisableHook(g_hooked_fn);
            MH_RemoveHook(g_hooked_fn);
            g_hooked_fn = nullptr;
        }

        // 3) Drenaje: espera a que el contador llegue a cero (timeout 2 s).
        const ULONGLONG deadline = qpc_now() + g_qpc_freq * 2;
        bool drained = true;
        while (InterlockedCompareExchange(&g_inflight, 0, 0) != 0)
        {
            if (qpc_now() > deadline)
            {
                drained = false;
                break;
            }
            Sleep(10);
        }
        if (!drained)
        {
            // Se desmapea asumiendo el riesgo de forma explícita, no en silencio.
            record_degradation(DegradationCode::DrainTimeout,
                "drenaje expiró (2 s); desmapeo con riesgo explícito");
            CORE_LOG_WARN("[dxgi] drenaje expiró; continuando con riesgo explícito");
        }

        // 4) Liberación de texturas y referencias.
        {
            std::lock_guard lk(g_clean_mutex);
            close_clean_cache_locked();
        }

        g_closing.store(false);
        g_original = nullptr;
        set_route(RouteStatus::NotInstalled);
        CORE_LOG_INFO("[dxgi] capa desinstalada%s", drained ? " y drenada" : " con drenaje expirado");
    }

    bool is_installed() { return g_installed.load(); }
    RouteStatus current_status() { return g_result.status; }
    uint32_t resolved_index() { return static_cast<uint32_t>(IDX_ACQUIRE_NEXT_FRAME); }

    const char* dxgi_module_version()
    {
        static char version[64] = "desconocida";
        static bool done = false;
        if (!done)
        {
            done = true;
            HMODULE dxgi = GetModuleHandleW(L"dxgi.dll");
            if (dxgi)
            {
                wchar_t path[MAX_PATH] = {};
                if (GetModuleFileNameW(dxgi, path, MAX_PATH))
                {
                    const DWORD len = GetFileVersionInfoSizeW(path, nullptr);
                    if (len > 0)
                    {
                        std::vector<BYTE> buf(len);
                        if (GetFileVersionInfoW(path, 0, len, buf.data()))
                        {
                            VS_FIXEDFILEINFO* ffi = nullptr;
                            UINT ffi_len = 0;
                            if (VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&ffi), &ffi_len) && ffi)
                            {
                                _snprintf_s(version, sizeof(version), _TRUNCATE,
                                    "%lu.%lu.%lu.%lu",
                                    (ffi->dwFileVersionMS >> 16) & 0xFFFF, ffi->dwFileVersionMS & 0xFFFF,
                                    (ffi->dwFileVersionLS >> 16) & 0xFFFF, ffi->dwFileVersionLS & 0xFFFF);
                            }
                        }
                    }
                }
            }
        }
        return version;
    }
} // namespace sf::core::dxgi_layer