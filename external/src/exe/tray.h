// tray.h — Icono en bandeja con mostrar/ocultar, salir y estado.
#pragma once

#include <windows.h>
#include <shellapi.h>
#include <functional>

namespace sf::exe
{
    class TrayIcon
    {
    public:
        bool create(HWND hwnd, HINSTANCE hinst);
        void remove();

        // Mensajes de bandeja; el app los procesa en su WndProc.
        static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

        // Texto de estado (se muestra en el menú contextual y tooltip).
        void set_status_text(const wchar_t* text);

        static constexpr UINT CALLBACK_ID = 0x5346; // coincide con app
        static constexpr UINT UID_SHOW = 1;
        static constexpr UINT UID_EXIT = 2;

    private:
        HWND m_hwnd = nullptr;
        NOTIFYICONDATAW m_nid{};
    };
} // namespace sf::exe