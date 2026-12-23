// core.cpp — Ciclo de vida del núcleo (hilo de trabajo, hooks, snapshot).
#include "core.h"
#include "core_log.h"
#include "gdi_hooks.h"
#include "present_hook.h"
#include "dxgi_layer.h"
#include "features.h"
#include "game_structs.h"
#include "bf4_offsets_generated.h"

#include <atomic>
#include <thread>
#include <chrono>

namespace sf::core
{
    namespace
    {
        std::atomic<bool> g_running{false};
        std::atomic<bool> g_stop_requested{false};
        std::thread g_worker;
        SharedStateMap g_shared_map;
        gdi::Stats g_gdi_stats;

        bool game_ready()
        {
            // ¿La cadena DxRenderer ya está viva? (el juego puede tardar en
            // inicializar el renderer tras arrancar bf4.exe).
            __try
            {
                auto renderer = *reinterpret_cast<game::DxRenderer* const*>(
                    reinterpret_cast<uintptr_t>(bf4_offsets::OFF_OFFSET_DXRENDERER));
                return renderer != nullptr &&
                    game::plausible_pointer(reinterpret_cast<uint64_t>(renderer));
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return false;
            }
        }

        void worker_main()
        {
            init_logger();
            CORE_LOG_INFO("[core] núcleo iniciado (build %llu, offsets %llu)",
                static_cast<unsigned long long>(SOURCE_HASH_VERSION),
                static_cast<unsigned long long>(bf4_offsets::SOURCE_HASH_VERSION));

            // Estado de enlace: Adjuntando -> Adjunto.
            if (g_shared_map.valid())
            {
                auto* st = g_shared_map.state();
                InterlockedExchange(&st->attach_state, static_cast<LONG>(AttachState::Attached));
            }

            // Espera a que el renderer del juego esté listo (backoff, sin
            // busy-wait; máx. 120 s).
            bool ready = false;
            for (int i = 0; i < 120 && !g_stop_requested.load(); ++i)
            {
                if (game_ready()) { ready = true; break; }
                Sleep(1000);
            }
            if (!ready && !g_stop_requested.load())
                CORE_LOG_WARN("[core] el renderer del juego no estuvo listo en 120 s; "
                              "los hooks se instalarán cuando haya instancia");

            // Orden de instalación: presente (fotograma limpio) -> GDI -> DXGI.
            if (ready)
            {
                present::install(g_shared_map.valid() ? g_shared_map.state() : nullptr);
                gdi::install(g_shared_map.valid() ? g_shared_map.state() : nullptr, &g_gdi_stats);
                dxgi_layer::install(g_shared_map.valid() ? g_shared_map.state() : nullptr);
            }
            else
            {
                // Reintento con backoff creciente hasta 30 s; si no, la capa
                // queda NotInstalled (la UI lo refleja; nunca Activo sin hook).
                for (int delay = 1; delay <= 30 && !g_stop_requested.load(); delay *= 2)
                {
                    Sleep(static_cast<unsigned>(delay) * 1000);
                    if (game_ready())
                    {
                        present::install(g_shared_map.valid() ? g_shared_map.state() : nullptr);
                        gdi::install(g_shared_map.valid() ? g_shared_map.state() : nullptr, &g_gdi_stats);
                        dxgi_layer::install(g_shared_map.valid() ? g_shared_map.state() : nullptr);
                        break;
                    }
                }
            }

            // Bucle principal: snapshot a ~30 Hz con espera bloqueante.
            while (!g_stop_requested.load())
            {
                if (g_shared_map.valid())
                {
                    auto* st = g_shared_map.state();
                    if (InterlockedCompareExchange(&st->shutdown_requested, 0, 0) != 0)
                        break;
                    features::update_snapshot(st);
                }
                Sleep(33);
            }

            // Cierre ordenado: dxgi (drenaje) -> presente -> gdi.
            dxgi_layer::uninstall();
            present::uninstall();
            gdi::uninstall();

            if (g_shared_map.valid())
            {
                auto* st = g_shared_map.state();
                // Volver a "no adjunto" con cachés limpias.
                st->player_count = 0;
                for (auto& p : st->players) p = PlayerSnapshot{};
                st->camera = CameraSnapshot{};
                InterlockedExchange(&st->attach_state, static_cast<LONG>(AttachState::Detached));
                InterlockedExchange(&st->clean_frame_ready, 0);
                InterlockedExchange(&st->overlay_suppressed, 0);
            }

            g_running.store(false);
            shutdown_logger();
            CORE_LOG_INFO("[core] núcleo detenido ordenadamente");
        }
    }

    void start()
    {
        if (g_running.exchange(true))
            return; // idempotente
        g_stop_requested.store(false);

        // El núcleo abre la memoria compartida del EXE. Si no existe (úcleo
        // cargado sin EXE), trabaja en modo autónomo: estado visible = falso.
        std::wstring err;
        if (!g_shared_map.open_existing(&err))
            CORE_LOG_WARN("[core] memoria compartida no abrible (%S); modo autónomo", err.c_str());

        g_worker = std::thread(worker_main);
        g_worker.detach(); // el hilo termina solo en el cierre ordenado
    }

    void request_stop()
    {
        if (g_stop_requested.exchange(true))
            return;
        if (g_shared_map.valid())
            InterlockedExchange(&g_shared_map.state()->shutdown_requested, 1);
    }

    void wait_until_stopped(unsigned timeout_ms)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (g_running.load() && std::chrono::steady_clock::now() < deadline)
            Sleep(20);
    }

    bool is_running() { return g_running.load(); }
}

// ---------------------------------------------------------------------------
// Exportaciones para el manual mapper del EXE.
// ---------------------------------------------------------------------------
extern "C"
{
    __declspec(dllexport) void SF_MapEntry(void* module_base)
    {
        // Inicialización de CRT con _CRT_INIT antes de "DllMain" (el mapper
        // no ejecuta DllMain en un payload mapeado a mano).
        extern "C" void _CRT_INIT(HINSTANCE, DWORD, PVOID);
        _CRT_INIT(static_cast<HINSTANCE>(module_base), DLL_PROCESS_ATTACH, nullptr);

        sf::core::start();
    }

    __declspec(dllexport) void SF_MapShutdown()
    {
        sf::core::request_stop();
        sf::core::wait_until_stopped(5000);

        extern "C" void _CRT_INIT(HINSTANCE, DWORD, PVOID);
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&SF_MapShutdown), &self);
        if (self)
            _CRT_INIT(self, DLL_PROCESS_DETACH, nullptr);
    }

    __declspec(dllexport) void SF_RegisterExceptions(void* module_base)
    {
        // Registro del .pdata propio vía RtlAddFunctionTable: sin esto el
        // C++ EH / SEH del payload no desplegaria marcos correctamente.
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(module_base);
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(
            reinterpret_cast<uint8_t*>(module_base) + dos->e_lfanew);
        const auto& pdata = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        if (pdata.VirtualAddress == 0 || pdata.Size == 0)
            return;

        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll)
            return;
        typedef BOOL(WINAPI* tRtlAddFunctionTable)(PRUNTIME_FUNCTION, DWORD, DWORD64);
        auto fn = reinterpret_cast<tRtlAddFunctionTable>(
            reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlAddFunctionTable")));
        if (!fn)
            return;
        fn(reinterpret_cast<PRUNTIME_FUNCTION>(
            reinterpret_cast<uint8_t*>(module_base) + pdata.VirtualAddress),
            static_cast<DWORD>(pdata.Size / sizeof(RUNTIME_FUNCTION)),
            reinterpret_cast<DWORD64>(module_base));
    }

    __declspec(dllexport) uint32_t SF_AbiVersion()
    {
        return sf::core::ABI_VERSION;
    }
}