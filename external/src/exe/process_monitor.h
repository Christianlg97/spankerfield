// process_monitor.h — Detección de bf4.exe en segundo plano con backoff
// exponencial (sin busy-wait) y transiciones idempotentes de enlace.
#pragma once

#include "../shared/protocol.h"
#include <windows.h>
#include <atomic>
#include <thread>
#include <functional>

namespace sf::exe
{
    class App;

    struct ProcessInfo
    {
        uint32_t pid = 0;
        bool is_x64 = false;
        uint64_t base = 0;
        bool valid = false;
    };

    class ProcessMonitor
    {
    public:
        // Callbacks de transición (se ejecutan en el hilo del monitor).
        std::function<void(const ProcessInfo&)> on_attached;
        std::function<void()> on_detached;

        void start(App* app);
        void stop(); // parada ordenada; drena el hilo

        // Detección puntual: nombre exacto bf4.exe, x64, bitness coherente.
        static ProcessInfo find_bf4();

    private:
        void run();
        std::thread m_thread;
        std::atomic<bool> m_running{false};
        App* m_app = nullptr;
    };
} // namespace sf::exe