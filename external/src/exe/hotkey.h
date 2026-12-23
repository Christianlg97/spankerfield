// hotkey.h — Tecla global con RegisterHotKey y respaldo de hook de bajo nivel.
//
// Orden vinculante:
//  1) RegisterHotKey (no añade latencia a la entrada).
//  2) Si el atajo está ocupado, hook de teclado de bajo nivel (WH_KEYBOARD_LL).
// El fallo se muestra en Settings, nunca se traga.
#pragma once

#include <windows.h>
#include <functional>
#include <string>

namespace sf::exe
{
    class HotkeyManager
    {
    public:
        // Registra el atajo. hwnd recibe WM_HOTKEY; cb se usa solo en el
        // respaldo de hook de bajo nivel. Devuelve false y llena error si ni
        // RegisterHotKey ni el hook de respaldo son posibles.
        bool register_hotkey(HWND hwnd, uint32_t vk, std::function<void()> cb, std::string* error);

        // Reasignación en caliente: desregistra el anterior e instala el nuevo.
        bool reassign(uint32_t new_vk, std::string* error);

        void unregister();

        bool using_fallback_hook() const { return m_using_hook; }
        uint32_t current_vk() const { return m_vk; }

        // Id del atajo usado con RegisterHotKey.
        static constexpr UINT HOTKEY_ID = 0x5346; // 'SF'

    private:
        static LRESULT CALLBACK LowLevelKeyboardProc(int code, WPARAM wp, LPARAM lp);

        HWND m_hwnd = nullptr;
        uint32_t m_vk = VK_INSERT;
        bool m_using_hook = false;
        HHOOK m_hook = nullptr;
        std::function<void()> m_callback;
    };
} // namespace sf::exe