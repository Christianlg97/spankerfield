// tray.cpp
#include "tray.h"
#include "app.h"

namespace sf::exe
{
    bool TrayIcon::create(HWND hwnd, HINSTANCE hinst)
    {
        m_hwnd = hwnd;

        ZeroMemory(&m_nid, sizeof(m_nid));
        m_nid.cbSize = sizeof(m_nid);
        m_nid.hWnd = hwnd;
        m_nid.uID = CALLBACK_ID;
        m_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        m_nid.uCallbackMessage = WM_APP + 1;
        m_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wcscpy_s(m_nid.szTip, L"Spankerfield");

        return Shell_NotifyIconW(NIM_ADD, &m_nid) != FALSE;
    }

    void TrayIcon::remove()
    {
        if (m_hwnd)
        {
            Shell_NotifyIconW(NIM_DELETE, &m_nid);
            m_hwnd = nullptr;
        }
    }

    void TrayIcon::set_status_text(const wchar_t* text)
    {
        if (!m_hwnd)
            return;
        wcscpy_s(m_nid.szTip, 128, text);
        Shell_NotifyIconW(NIM_MODIFY, &m_nid);
    }

    LRESULT CALLBACK TrayIcon::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg != WM_APP + 1)
            return DefWindowProcW(hwnd, msg, wp, lp);

        auto* app = App::instance();
        switch (LOWORD(lp))
        {
        case WM_RBUTTONUP:
        {
            // Menú contextual: mostrar/ocultar, salir, estado.
            POINT pt;
            GetCursorPos(&pt);
            HMENU menu = CreatePopupMenu();
            if (!menu)
                break;

            const bool visible = app && app->menu_visible();
            AppendMenuW(menu, MF_STRING, UID_SHOW,
                visible ? L"Ocultar menú" : L"Mostrar menú");

            // Estado (solo lectura).
            wchar_t状态[160];
            const wchar_t* state = L"Sin adjuntar";
            if (app)
            {
                switch (app->attach_state())
                {
                case AttachState::Attached: state = L"Adjunto a bf4.exe"; break;
                case AttachState::Attaching: state = L"Enlazando…"; break;
                case AttachState::Dying: state = L"Drenando…"; break;
                default: break;
                }
            }
            swprintf_s(状态, 160, L"Estado: %s", state);
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, 状态);

            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, UID_EXIT, L"Salir");

            SetForegroundWindow(hwnd); // requerimiento del menú de bandeja
            const int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
            DestroyMenu(menu);

            if (cmd == UID_SHOW && app)
                app->toggle_menu();
            else if (cmd == UID_EXIT && app)
                app->quit_requested.store(true);
            break;
        }
        case WM_LBUTTONUP:
            if (app)
                app->toggle_menu();
            break;
        }
        return 0;
    }
} // namespace sf::exe