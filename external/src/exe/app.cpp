// app.cpp — Orquestador del EXE: ciclo de vida, transiciones de enlace,
// monitor de proceso, conmutador de modo, snapshot externo y bandeja.
#include "app.h"
#include "ui.h"
#include "process_monitor.h"
#include "mapper.h"
#include "../shared/offsets_map.h"
#include <spdlog/spdlog.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <cmath>
#include <string>

namespace sf::exe
{
    App* App::s_instance = nullptr;

    // Valora si un puntero parece puntero de proceso x64 plausible (mismo
    // criterio que el núcleo; el EXE no incluye los headers del núcleo).
    inline bool plausible_ptr(uint64_t p)
    {
        return p >= 0x10000 && p < 0x7FFFFFFFFFFF;
    }

    namespace
    {
        ULONGLONG qpc_now()
        {
            static ULONGLONG freq = 0;
            if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
            LARGE_INTEGER li; QueryPerformanceCounter(&li);
            return li.QuadPart;
        }

        // Ruta de SpankerfieldCore.dll junto al EXE.
        std::wstring core_dll_path()
        {
            wchar_t path[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, path, MAX_PATH);
            std::wstring p(path);
            const auto pos = p.find_last_of(L"\\/");
            if (pos != std::wstring::npos)
                p = p.substr(0, pos + 1);
            return p + L"SpankerfieldCore.dll";
        }
    }

    bool App::init(HWND hwnd)
    {
        s_instance = this;
        this->hwnd = hwnd;

        // Cargar configuración (tolerante; nunca aborta).
        std::string cfg_err;
        settings.load(&cfg_err);
        if (!cfg_err.empty())
            spdlog::info("[config] {}", cfg_err.c_str());

        // Modo inicial desde settings.
        set_run_mode(settings.mode == "external" ? RunMode::External : RunMode::Inject);

        // Memoria compartida: el EXE es el creador (owner). El núcleo (inject)
        // la abre. En external el EXE rellena el snapshot él mismo.
        if (!shared.create_owner())
            spdlog::warn("[app] no se pudo crear la memoria compartida; la UI muestra defaults");
        else
            wr(shared.state()->run_mode, static_cast<LONG>(m_mode.load()));

        // Renderer ImGui/DX11.
        const float dpi = (float)GetDpiForWindow(hwnd) / 96.0f;
        if (!renderer.init(hwnd, dpi > 0.f ? dpi : 1.0f))
            spdlog::error("[app] fallo la inicialización del renderer");

        // Hotkey (INSERT por defecto; RegisterHotKey con respaldo de hook).
        if (!m_hotkey.register_hotkey(hwnd, settings.hotkey_vk,
                [this] { toggle_menu(); }, &m_hotkey_error))
            spdlog::warn("[app] hotkey: {}", m_hotkey_error.c_str());

        // Bandeja.
        m_tray.create(hwnd, GetModuleHandleW(nullptr));

        // Monitor de proceso con backoff; callbacks de transición.
        m_monitor = std::make_unique<ProcessMonitor>();
        m_monitor->on_attached = [this](const ProcessInfo& info)
        {
            if (!info.valid) return;
            m_pid.store(info.pid);
            if (m_mode.load() == RunMode::External)
                attach_external(info.pid);
            else
                attach_inject(info.pid);
        };
        m_monitor->on_detached = [this] { detach(); };
        m_monitor->start(this);

        // Visibilidad inicial según settings (menú oculto al arrancar por defecto).
        set_menu_visible(settings.menu_visible_on_start);

        spdlog::info("[app] iniciado en modo {}", settings.mode.c_str());
        return true;
    }

    void App::shutdown()
    {
        // Parada ordenada: monitor fuera, des/enlace, renderer, bandeja, hotkey.
        if (m_monitor) { m_monitor->stop(); m_monitor.reset(); }
        detach();
        m_hotkey.unregister();
        m_tray.remove();
        renderer.shutdown();
        shared.close();
        s_instance = nullptr;
        spdlog::info("[app] detenido ordenadamente");
    }

    AttachState App::attach_state() const
    {
        return m_attach.load();
    }

    void App::set_run_mode(RunMode m)
    {
        // Cambio de modo: solo tiene efecto en limpio (desenlazado). Si hay
        // enlace, se mantiene el modo actual hasta el desenlace.
        if (m_attach.load() != AttachState::Detached && m != m_mode.load())
            return;
        m_mode.store(m);
        settings.mode = (m == RunMode::External) ? "external" : "inject";
        if (shared.valid())
            wr(shared.state()->run_mode, static_cast<LONG>(m));
    }

    void App::set_esp_active(bool v)
    {
        if (!shared.valid()) return;
        // Hay algo que ocultar solo si hay ESP activo y estamos enlazados.
        const bool active = v && (m_attach.load() == AttachState::Attached);
        wr(shared.state()->esp_active, active ? 1 : 0);
    }

    bool App::apply_hotkey(uint32_t vk)
    {
        std::string err;
        const bool ok = m_hotkey.reassign(vk, &err);
        m_hotkey_error = err.empty() ? std::string() : err;
        if (ok)
        {
            settings.hotkey_vk = vk;
            settings.save();
        }
        return ok;
    }

    void App::toggle_menu()
    {
        set_menu_visible(!m_menu_visible.load());
    }

    void App::set_menu_visible(bool v)
    {
        if (m_menu_visible.load() == v)
            return; // idempotente

        if (!v)
        {
            // Al ocultar: persistir posición y no capturar entrada.
            RECT rc;
            if (GetWindowRect(hwnd, &rc))
            {
                settings.window.x = rc.left;
                settings.window.y = rc.top;
                settings.window.width = rc.right - rc.left;
                settings.window.height = rc.bottom - rc.top;
                settings.save();
            }
        }

        m_menu_visible.store(v);
        ShowWindow(hwnd, v ? SW_SHOW : SW_HIDE);
        if (v)
        {
            // Topmost y exclusión de captura reaplicadas al mostrar.
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            renderer.apply_capture_affinity(hwnd);
        }
        // Señalizar al otro lado (el núcleo puede reaccionar a visibilidad).
        if (shared.valid())
        {
            wr(shared.state()->menu_visible, v ? 1 : 0);
            shared.signal_wake();
        }
    }

    // -----------------------------------------------------------------------
    // Transiciones de enlace (idempotentes, serializadas con m_attach_mutex).
    // -----------------------------------------------------------------------
    void App::attach_external(uint32_t pid)
    {
        std::lock_guard lk(m_attach_mutex);
        if (m_attach.load() == AttachState::Attached && m_pid.load() == pid)
            return; // idempotente

        if (shared.valid())
            wr(shared.state()->attach_state, static_cast<LONG>(AttachState::Attaching));
        m_attach.store(AttachState::Attaching);

        std::wstring err;
        if (!reader.attach(pid, &err))
        {
            spdlog::warn("[app] external: {}", std::string(err.begin(), err.end()).c_str());
            m_attach.store(AttachState::Detached);
            if (shared.valid())
                wr(shared.state()->attach_state, static_cast<LONG>(AttachState::Detached));
            return;
        }
        // Base del módulo principal para direcciones absolutas del TXT.
        ProcessInfo info = ProcessMonitor::find_bf4();
        if (info.valid && info.pid == pid)
            reader.set_module_base(info.base);

        m_attach.store(AttachState::Attached);
        if (shared.valid())
        {
            wr(shared.state()->attach_state, static_cast<LONG>(AttachState::Attached));
            wr(shared.state()->run_mode, static_cast<LONG>(RunMode::External));
        }
        spdlog::info("[app] external: enlazado a bf4.exe (pid {})", pid);
    }

    void App::attach_inject(uint32_t pid)
    {
        std::lock_guard lk(m_attach_mutex);
        if (m_mapper && m_mapper->is_mapped())
            return; // idempotente: no duplica mapeos

        if (shared.valid())
            wr(shared.state()->attach_state, static_cast<LONG>(AttachState::Attaching));
        m_attach.store(AttachState::Attaching);

        const auto dll = core_dll_path();
        m_mapper = std::make_unique<ManualMapper>();
        const MapResult res = m_mapper->map(pid, dll);
        if (!res.ok)
        {
            wchar_t buf[160];
            swprintf(buf, 160, L"%s", res.error.c_str());
            spdlog::warn("[app] inject: mapeo falló: {}", std::wstring(buf).c_str());
            m_mapper.reset();
            m_attach.store(AttachState::Detached);
            if (shared.valid())
                wr(shared.state()->attach_state, static_cast<LONG>(AttachState::Detached));
            return;
        }

        // El núcleo abre la memoria compartida y arranca su hilo. La UI pasa a
        // "Enlazando" hasta que el núcleo reporte Attached (on_idle lo promueve).
        m_attach.store(AttachState::Attaching);
        if (shared.valid())
            wr(shared.state()->run_mode, static_cast<LONG>(RunMode::Inject));
        spdlog::info("[app] inject: núcleo mapeado (pid {}, cfg={}, excepciones={})",
            pid, res.cfg_registered ? 1 : 0, res.exceptions_registered ? 1 : 0);
    }

    void App::detach()
    {
        std::lock_guard lk(m_attach_mutex);
        const auto state = m_attach.load();
        if (state == AttachState::Detached)
            return; // idempotente

        if (shared.valid())
            wr(shared.state()->attach_state, static_cast<LONG>(AttachState::Dying));
        m_attach.store(AttachState::Dying);

        // Pedir al núcleo (inject) parada ordenada: drenaje, unhook, vtables.
        if (shared.valid())
        {
            wr(shared.state()->shutdown_requested, 1);
            shared.signal_wake();
        }
        if (m_mapper)
        {
            m_mapper->unmap(); // llama SF_MapShutdown + drenaje + MEM_RELEASE
            m_mapper.reset();
        }

        // Cerrar handle del lector externo de forma determinista.
        reader.detach();

        // Limpiar cachés del snapshot: volver a defaults tipados.
        if (shared.valid())
        {
            auto* st = shared.state();
            st->player_count = 0;
            for (auto& p : st->players) p = PlayerSnapshot{};
            st->camera = CameraSnapshot{};
            wr(st->clean_frame_ready, 0);
            wr(st->overlay_suppressed, 0);
            wr(st->esp_active, 0);
            wr(st->shutdown_requested, 0);
            wr(st->attach_state, static_cast<LONG>(AttachState::Detached));
            wr(st->route_gdi, static_cast<LONG>(RouteStatus::NotInstalled));
            wr(st->route_dxgi, static_cast<LONG>(RouteStatus::NotInstalled));
            wr(st->route_wgc, static_cast<LONG>(RouteStatus::NotInstalled));
        }

        m_pid.store(0);
        m_attach.store(AttachState::Detached);
        spdlog::info("[app] desenlazado; estado 'no adjunto'");
    }

    // -----------------------------------------------------------------------
    // Snapshot externo (modo external): el EXE lee la memoria del juego y
    // rellena la memoria compartida. Misma disciplina que el núcleo: toda
    // cadena se valida y, ante fallo, defaults tipados (nunca a ciegas).
    // -----------------------------------------------------------------------
    void App::update_external_snapshot()
    {
        if (!shared.valid()) return;
        if (m_mode.load() != RunMode::External) return;
        if (m_attach.load() != AttachState::Attached) return;

        std::lock_guard lk(m_attach_mutex);
        if (!reader.attached()) return;

        auto* st = shared.state();

        // Cadena de jugadores (hipótesis no verificada, igual que el núcleo).
        // ctx = *(OFF_CLIENTGAMECONTEXT); players = ctx + OFF_PLAYERS_ARRAY.
        uint64_t ctx = reader.read_u64(bf4_offsets::OFF_OFFSET_CLIENTGAMECONTEXT, 0);
        if (ctx == 0 || !plausible_ptr(ctx))
        {
            st->player_count = 0;
            return;
        }
        uint64_t players_ptr = reader.read_u64(ctx + bf4_offsets::OFF_OFFSET_PLAYERS_ARRAY, 0);
        if (players_ptr == 0 || !plausible_ptr(players_ptr))
        {
            st->player_count = 0;
            return;
        }

        uint32_t written = 0;
        for (uint32_t i = 0; i < sf::MAX_PLAYERS && written < sf::MAX_PLAYERS; ++i)
        {
            const uint64_t player = reader.read_u64(players_ptr + i * 8, 0);
            if (player == 0 || !plausible_ptr(player))
                continue;
            const uint64_t soldier = reader.read_u64(player + bf4_offsets::OFF_OFFSET_SOLDIER, 0);
            if (soldier == 0 || !plausible_ptr(soldier))
                continue;

            PlayerSnapshot& ps = st->players[written];
            ps = PlayerSnapshot{};
            float px = reader.read_f32(soldier + bf4_offsets::OFF_OFFSET_POSITION, 0.f);
            float py = reader.read_f32(soldier + bf4_offsets::OFF_OFFSET_POSITION + 4, 0.f);
            float pz = reader.read_f32(soldier + bf4_offsets::OFF_OFFSET_POSITION + 8, 0.f);
            if (fabs(px) > 100000.f || fabs(py) > 100000.f || fabs(pz) > 100000.f)
                continue;
            ps.pos[0] = px; ps.pos[1] = py; ps.pos[2] = pz;
            ps.head[0] = px; ps.head[1] = py + 0.6f; ps.head[2] = pz;
            const int32_t team = reader.read_i32(soldier + bf4_offsets::OFF_OFFSET_TEAMID, -1);
            if (team >= 0 && team < 16) ps.teamId = team;
            ps.valid = true;
            ++written;
        }
        st->player_count = static_cast<LONG>(written);

        // Cámara (localPlayer).
        uint64_t local = reader.read_u64(ctx + bf4_offsets::OFF_OFFSET_LOCALPLAYER, 0);
        if (local && plausible_ptr(local))
        {
            uint64_t soldier = reader.read_u64(local + bf4_offsets::OFF_OFFSET_SOLDIER, 0);
            if (soldier && plausible_ptr(soldier))
            {
                st->camera.pos[0] = reader.read_f32(soldier + bf4_offsets::OFF_OFFSET_POSITION, 0.f);
                st->camera.pos[1] = reader.read_f32(soldier + bf4_offsets::OFF_OFFSET_POSITION + 4, 0.f);
                st->camera.pos[2] = reader.read_f32(soldier + bf4_offsets::OFF_OFFSET_POSITION + 8, 0.f);
                st->camera.valid = true;
            }
        }
        st->snapshot_tick = qpc_now();
    }

    void App::on_idle()
    {
        // Pausa a ~10 Hz; sin busy-wait.
        const ULONGLONG now = qpc_now();
        static ULONGLONG freq = 0;
        if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
        if (now - m_last_idle_qpc < freq / 10)
            return;
        m_last_idle_qpc = now;

        // Promoción Attaching -> Attached cuando el núcleo (inject) reporta listo.
        if (m_mode.load() == RunMode::Inject &&
            m_attach.load() == AttachState::Attaching && shared.valid())
        {
            if (rd(shared.state()->attach_state) == static_cast<LONG>(AttachState::Attached))
                m_attach.store(AttachState::Attached);
        }

        // Snapshot externo si aplica.
        update_external_snapshot();

        // Flag "hay algo que ocultar" para el núcleo/capa DXGI.
        set_esp_active(settings.esp.draw_esp);

        // Texto de estado de la bandeja.
        wchar_t tip[160];
        const auto st = m_attach.load();
        const wchar_t* state = L"Sin adjuntar";
        switch (st)
        {
        case AttachState::Attached: state = L"Adjunto"; break;
        case AttachState::Attaching: state = L"Enlazando…"; break;
        case AttachState::Dying: state = L"Drenando…"; break;
        default: break;
        }
        swprintf(tip, 160, L"Spankerfield · %s · modo %s", state,
                 m_mode.load() == RunMode::External ? L"external" : L"inject");
        m_tray.set_status_text(tip);
    }

    void App::render_frame()
    {
        if (!renderer.alive())
            return;
        ui::init_style();          // reaplica paleta tras cualquier recreación de contexto
        ImGui_ImplDX11_NewFrame();
        ImGui::NewFrame();
        ui::draw(*this);
        renderer.render();         // ImGui::Render + present DX11
    }
} // namespace sf::exe