// main.cpp — Punto de entrada de Spankerfield.exe.
//
// Ventana Win32 propia (sin bordes, topmost, toolwindow, noactivate, layered),
// instancia única por mutex, bucle de mensajes con render bajo demanda,
// cableado de hotkey/bandeja y manejo de DPI/monitor.
#include "app.h"
#include <imgui.h>
#include <imgui_impl_win32.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <shlobj.h>
#include <string>

// Backend win32 de ImGui: reenvío de mensajes para entrada de ratón/teclado.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace sf::exe
{
    namespace
    {
        // Clase y título genéricos (higiene de presencia: sin cadenas delatoras).
        constexpr wchar_t k_window_class[] = L"DXOverlayWindowClass";
        constexpr wchar_t k_window_title[] = L"Overlay";

        App* g_app = nullptr;

        // Clamp de la ventana al área virtual (multimonitor: no quedar fuera).
        void clamp_to_virtual_screen(HWND hwnd)
        {
            RECT vs{ GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                     GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
                     GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) };
            RECT rc;
            if (!GetWindowRect(hwnd, &rc)) return;
            int dx = 0, dy = 0;
            if (rc.left < vs.left)   dx = vs.left - rc.left;
            if (rc.right > vs.right) dx = vs.right - rc.right;
            if (rc.top < vs.top)     dy = vs.top - rc.top;
            if (rc.bottom > vs.bottom) dy = vs.bottom - rc.bottom;
            if (dx || dy)
                SetWindowPos(hwnd, nullptr, dx, dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        }

        LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
        {
            App* app = g_app;

            // Reenvío a ImGui (entrada de ratón/teclado cuando hay foco).
            if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp))
                return TRUE;

            switch (msg)
            {
            case WM_HOTKEY:
                if (wp == HotkeyManager::HOTKEY_ID && app)
                    app->toggle_menu();
                return 0;

            case WM_APP + 1: // mensajes de bandeja
                return TrayIcon::WndProc(hwnd, msg, wp, lp);

            case WM_DPICHANGED:
            {
                const float new_scale = (float)LOWORD(wp) / 96.0f;
                if (app && new_scale > 0.f)
                    app->renderer.on_dpi_changed(new_scale);
                // Reposicionar al rectángulo sugerido por el sistema.
                if (auto* sug = reinterpret_cast<RECT*>(lp))
                    SetWindowPos(hwnd, nullptr, sug->left, sug->top,
                        sug->right - sug->left, sug->bottom - sug->top,
                        SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }

            case WM_SIZE:
                if (app && wp != SIZE_MINIMIZED)
                    app->renderer.on_size_changed(LOWORD(lp), HIWORD(lp));
                return 0;

            case WM_DISPLAYCHANGE:
                if (app)
                    clamp_to_virtual_screen(hwnd);
                return 0;

            case WM_ACTIVATEAPP:
                // Reaplicar exclusión de captura al reactivar (puede haberse
                // perdido al cambiar de sesión/monitor).
                if (app && app->menu_visible())
                    app->renderer.apply_capture_affinity(hwnd);
                return 0;

            case WM_CLOSE:
                // Cierre completo (tecla, contextual o bandeja también).
                if (app) app->request_quit();
                return 0;

            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        HWND create_window(HINSTANCE hinst, const Settings& settings)
        {
            WNDCLASSEXW wc{ sizeof(wc) };
            wc.style = CS_CLASSDC | CS_HREDRAW | CS_VREDRAW;
            wc.lpfnWndProc = WndProc;
            wc.hInstance = hinst;
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            wc.hbrBackground = nullptr; // superficie DX11 con alpha
            wc.lpszClassName = k_window_class;
            RegisterClassExW(&wc);

            // Ventana sin bordes, topmost, toolwindow, noactivate, layered.
            DWORD style = WS_POPUP;
            DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED;

            HWND hwnd = CreateWindowExW(ex, k_window_class, k_window_title, style,
                settings.window.x, settings.window.y,
                settings.window.width, settings.window.height,
                nullptr, nullptr, hinst, nullptr);
            if (!hwnd)
            {
                spdlog::error("CreateWindowExW falló (error {})", GetLastError());
                return nullptr;
            }
            return hwnd;
        }

        void init_logger()
        {
            // Log del EXE a archivo rotado simple; consola de depuración opcional.
            wchar_t path[MAX_PATH] = {};
            if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path)))
            {
                std::wstring dir = std::wstring(path) + L"\\Spankerfield\\logs";
                CreateDirectoryW(std::wstring(path) + L"\\Spankerfield", nullptr);
                CreateDirectoryW(dir.c_str(), nullptr);
                auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(
                    (dir + L"\\exe.log").c_str(), true);
                auto logger = std::make_shared<spdlog::logger>("exe", sink);
                logger->set_level(spdlog::level::info);
                spdlog::set_default_logger(std::move(logger));
                spdlog::flush_on(spdlog::level::info);
            }
        }
    }
} // namespace sf::exe

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int)
{
    using namespace sf::exe;

    // Conciencia de DPI por monitor (antes de crear la ventana).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    init_logger();
    spdlog::info("=== Spankerfield.exe iniciado ===");

    // Instancia única por mutex con nombre; la segunda notifica y termina.
    HANDLE single = CreateMutexW(nullptr, TRUE, SINGLE_INSTANCE_NAME);
    if (!single || GetLastError() == ERROR_ALREADY_EXISTS)
    {
        MessageBoxW(nullptr, L"Spankerfield ya se está ejecutando.",
                    L"Spankerfield", MB_OK | MB_ICONINFORMATION);
        if (single) CloseHandle(single);
        return 0;
    }

    // Cargar settings temprano para crear la ventana con posición/tamaño.
    Settings early;
    early.load();

    HWND hwnd = create_window(hInstance, early);
    if (!hwnd)
    {
        MessageBoxW(nullptr, L"No se pudo crear la ventana del overlay.",
                    L"Spankerfield", MB_OK | MB_ICONERROR);
        CloseHandle(single);
        return 1;
    }

    App app;
    g_app = &app;
    if (!app.init(hwnd))
        spdlog::error("app.init falló; se continúa en estado 'no adjunto'");

    // Exclusión de captura (WDA_EXCLUDEFROMCAPTURE con respaldo WDA_MONITOR).
    app.renderer.apply_capture_affinity(hwnd);

    // Menú oculto al arrancar (salvo que settings lo indique).
    if (!early.menu_visible_on_start)
        ShowWindow(hwnd, SW_HIDE);

    // Bucle de mensajes con render bajo demanda.
    MSG msg;
    while (!app.quit_requested.load())
    {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                app.quit_requested.store(true);
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (app.quit_requested.load())
            break;

        app.on_idle(); // monitor + snapshot externo + estado de bandeja (throttled)

        if (app.menu_visible())
        {
            app.render_frame(); // Present(1,0) throttla a vsync; sin busy-wait
        }
        else
        {
            // Oculto: espera bloqueante hasta mensaje o timeout (sin render,
            // sin busy-wait, CPU/GPU al mínimo).
            MsgWaitForMultipleObjectsEx(0, nullptr, 100, QS_ALLINPUT, MWMO_ALERTABLE);
        }
    }

    // Cierre ordenado: drenaje, desmapeo, unhook, liberación.
    app.shutdown();

    DestroyWindow(hwnd);
    UnregisterClassW(k_window_class, hInstance);
    ReleaseMutex(single);
    CloseHandle(single);

    spdlog::info("=== Spankerfield.exe detenido ===");
    spdlog::shutdown();
    return 0;
}