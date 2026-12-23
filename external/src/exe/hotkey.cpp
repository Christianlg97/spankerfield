// hotkey.cpp
#include "hotkey.h"

namespace sf::exe
{
    namespace
    {
        HotkeyManager* s_self = nullptr;
    }

    LRESULT CALLBACK HotkeyManager::LowLevelKeyboardProc(int code, WPARAM wp, LPARAM lp)
    {
        if (code == HC_ACTION && s_self)
        {
            const auto* kbd = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
            // Detección por flanco: solo al presionar, sin parpadeo al mantener.
            if (kbd->vkCode == s_self->m_vk && wp == WM_KEYDOWN)
            {
                if (s_self->m_callback)
                    s_self->m_callback();
            }
        }
        return CallNextHookEx(nullptr, code, wp, lp);
    }

    bool HotkeyManager::register_hotkey(HWND hwnd, uint32_t vk, std::function<void()> cb, std::string* error)
    {
        unregister();
        m_hwnd = hwnd;
        m_vk = vk;
        m_callback = std::move(cb);

        if (RegisterHotKey(hwnd, HOTKEY_ID, 0, vk))
        {
            m_using_hook = false;
            return true;
        }

        // Respaldo: hook de teclado de bajo nivel.
        s_self = this;
        m_hook = SetWindowsHookExW(WH_KEYBOARD_LL, &HotkeyManager::LowLevelKeyboardProc,
                                   GetModuleHandleW(nullptr), 0);
        if (m_hook)
        {
            m_using_hook = true;
            if (error)
                *error = "RegisterHotKey ocupado; se usa hook de bajo nivel (respaldo)";
            return true;
        }

        if (error)
            *error = "ni RegisterHotKey ni el hook de respaldo están disponibles";
        return false;
    }

    bool HotkeyManager::reassign(uint32_t new_vk, std::string* error)
    {
        return register_hotkey(m_hwnd, new_vk, std::move(m_callback), error);
    }

    void HotkeyManager::unregister()
    {
        if (m_hwnd)
            UnregisterHotKey(m_hwnd, HOTKEY_ID);
        if (m_hook)
        {
            UnhookWindowsHookEx(m_hook);
            m_hook = nullptr;
            if (s_self == this)
                s_self = nullptr;
        }
        m_using_hook = false;
    }
} // namespace sf::exe