// app.h — Orquestador del EXE: settings, estado compartido, monitor de
// proceso, conmutador de modo, renderer, UI, hotkey y bandeja.
#pragma once

#include "settings.h"
#include "renderer.h"
#include "hotkey.h"
#include "tray.h"
#include "../shared/protocol.h"
#include "../shared/shared_state.h"
#include "../shared/external_reader.h"
#include <windows.h>
#include <atomic>
#include <thread>
#include <memory>
#include <string>
#include <mutex>

namespace sf::exe
{
    class ProcessMonitor;
    class ManualMapper;

    class App
    {
    public:
        static App* instance() { return s_instance; }

        bool init(HWND hwnd);
        void shutdown();

        // Bucle de la app (llamado por el message loop).
        void on_idle();          // trabajo periódico (monitor, snapshot externo)
        void render_frame();     // pinta UI si corresponde

        // Visibilidad del menú (INSERT / bandeja / contextual).
        void toggle_menu();
        void set_menu_visible(bool v);
        bool menu_visible() const { return m_menu_visible; }

        // Estado de enlace (lo consume la UI).
        AttachState attach_state() const;
        RunMode run_mode() const { return m_mode; }
        void set_run_mode(RunMode m);

        // Flags que alimentan al núcleo (hay algo que ocultar).
        void set_esp_active(bool v);

        // Hotkey: reasignación en caliente.
        bool apply_hotkey(uint32_t vk);
        std::string hotkey_error() const { return m_hotkey_error; }
        bool hotkey_using_fallback() const { return m_hotkey.using_fallback_hook(); }

        // Petición de cierre ordenado (tecla, contextual o bandeja).
        void request_quit() { quit_requested.store(true); }

        Settings settings;
        Renderer renderer;
        SharedStateMap shared;
        ExternalMemoryReader reader;

        HWND hwnd = nullptr;
        std::atomic<bool> quit_requested{false};

    private:
        // Transiciones idempotentes de enlace (se ejecutan en el hilo del
        // monitor; protegidas con m_attach_mutex frente al hilo principal).
        void attach_external(uint32_t pid);
        void attach_inject(uint32_t pid);
        void detach();

        // Snapshot externo (modo external): rellena la memoria compartida.
        void update_external_snapshot();

        static App* s_instance;

        std::unique_ptr<ProcessMonitor> m_monitor;
        std::unique_ptr<ManualMapper> m_mapper;
        std::atomic<RunMode> m_mode{RunMode::Inject};
        std::atomic<bool> m_menu_visible{false};
        std::atomic<uint32_t> m_pid{0};
        std::atomic<AttachState> m_attach{AttachState::Detached};
        std::string m_hotkey_error;
        ULONGLONG m_last_idle_qpc = 0;
        ULONGLONG m_qpc_freq = 0;

        HotkeyManager m_hotkey;
        TrayIcon m_tray;

        std::mutex m_attach_mutex; // serializa attach/detach/reader entre hilos
    };
} // namespace sf::exe