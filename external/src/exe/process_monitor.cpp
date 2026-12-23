// process_monitor.cpp — Detección con backoff exponencial y transiciones.
#include "process_monitor.h"
#include "app.h"
#include <TlHelp32.h>
#include <psapi.h>

namespace sf::exe
{
    ProcessInfo ProcessMonitor::find_bf4()
    {
        ProcessInfo info;

        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
            return info;

        PROCESSENTRY32W pe{ sizeof(pe) };
        if (Process32FirstW(snap, &pe))
        {
            do
            {
                // Nombre exacto bf4.exe (case-insensitive por convención Win).
                if (_wcsicmp(pe.szExeFile, L"bf4.exe") != 0)
                    continue;

                info.pid = pe.th32ProcessID;

                // Arquitectura x64 y bitness coherente.
                HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (!proc)
                    continue;

                // Arquitectura x64: un proceso x64 no es WoW64.
                BOOL is_wow64 = FALSE;
                if (IsWow64Process(proc, &is_wow64))
                    info.is_x64 = !is_wow64;
                else
                    info.is_x64 = FALSE;

                // Base del módulo principal.
                HMODULE mods[1] = {};
                DWORD cb = 0;
                if (EnumProcessModules(proc, mods, sizeof(mods), &cb) && mods[0])
                    info.base = reinterpret_cast<uint64_t>(mods[0]);

                info.valid = true;
                CloseHandle(proc);
                break;
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        return info;
    }

    void ProcessMonitor::start(App* app)
    {
        if (m_running.exchange(true))
            return;
        m_app = app;
        m_thread = std::thread([this] { run(); });
    }

    void ProcessMonitor::stop()
    {
        if (!m_running.exchange(false))
            return;
        if (m_thread.joinable())
            m_thread.join();
    }

    void ProcessMonitor::run()
    {
        // Backoff exponencial: 500 ms -> 5 s. Sin busy-wait.
        DWORD backoff_ms = 500;
        const DWORD backoff_max = 5000;
        uint32_t attached_pid = 0;

        while (m_running.load())
        {
            const ProcessInfo info = find_bf4();

            if (info.valid)
            {
                if (info.pid != attached_pid)
                {
                    // Transición idempotente: adjuntar.
                    attached_pid = info.pid;
                    backoff_ms = 500;
                    if (on_attached)
                        on_attached(info);
                }
            }
            else if (attached_pid != 0)
            {
                // El proceso murió: drenar, desmapear, volver a "no adjunto".
                attached_pid = 0;
                if (on_detached)
                    on_detached();
                backoff_ms = 500;
            }
            else
            {
                // Sin proceso: backoff creciente.
                Sleep(backoff_ms);
                backoff_ms = min(backoff_ms * 2, backoff_max);
            }

            // Cuando hay proceso, also polls at a calm 1 s (sin busy-wait).
            if (info.valid)
                Sleep(1000);
        }
    }
} // namespace sf::exe