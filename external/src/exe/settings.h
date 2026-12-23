// settings.h — Configuración JSON persistente con validación de esquema.
//
// Reglas:
//  * Perfiles existentes cargan sin migración manual; si el esquema cambia,
//    versión + migrador tolerante en ambos sentidos.
//  * Validación de esquema al cargar: campo corrupto -> default de ese campo;
//    nunca abortar por un JSON mal formado.
//
// Cobertura: los campos reproducen los controles principales de cada pestaña
// del menu original (Aimbot, Weapons, Visuals, Radar, Spectator list,
// Infantry alert, Misc, Friends, Blacklist, Settings) para mantener fidelidad
// visual y de navegacion. Los campos dependientes de offsets NO VERIFICADOS se
// persisten igual, pero la UI los muestra deshabilitados (ver ui.cpp).
#pragma once

#include <string>
#include <vector>
#include <windows.h>

namespace sf::exe
{
    // Color RGBA serializable (0..1). Los wrappers de color del original se
    // reducen a un ColorEdit4 por grupo para mantener el JSON compacto.
    struct Color4
    {
        float r = 1.f, g = 1.f, b = 1.f, a = 1.f;
        bool operator==(const Color4& o) const {
            return r == o.r && g == o.g && b == o.b && a == o.a;
        }
    };
    inline Color4 color_from_u32(unsigned int rgba)
    {
        Color4 c;
        c.r = ((rgba >> 16) & 0xFF) / 255.f;
        c.g = ((rgba >> 8) & 0xFF) / 255.f;
        c.b = (rgba & 0xFF) / 255.f;
        c.a = 1.f;
        return c;
    }
    inline unsigned int color_to_u32(const Color4& c)
    {
        auto q = [](float v) -> int { int x = (int)(v * 255.f + 0.5f); return x < 0 ? 0 : (x > 255 ? 255 : x); };
        return ((unsigned int)q(c.r) << 16) | ((unsigned int)q(c.g) << 8) | (unsigned int)q(c.b);
    }

    struct WindowSettings
    {
        int x = 100;
        int y = 100;
        int width = 850;   // original: 850x750 inicial
        int height = 750;
    };

    struct EspSettings
    {
        bool draw_esp = true;
        float esp_distance = 1000.f;
        bool draw_vehicles = true;
        bool draw_teammates = true;
        bool draw_friends = true;
        bool draw_box = true;
        bool box_fill = false;
        int   box_style = 1;
        bool draw_3d_box = false;
        bool draw_eye_tracer = false;
        bool draw_line = false;
        bool draw_name = true;
        bool draw_distance = false;
        bool draw_health = true;
        bool draw_crosshair = true;
        int   crosshair_type = 0;
        float crosshair_size = 4.f;
        bool skeleton = false;
        bool draw_health_bar = true;
        Color4 box_color = color_from_u32(0x00FF00);
        Color4 text_color = color_from_u32(0xFFFFFF);
        Color4 crosshair_color = color_from_u32(0x00FF00);
    };

    struct AimbotSettings
    {
        bool  enabled = false;
        bool  vehicle = false;
        bool  snap_to_target = false;
        bool  non_standard = false;
        bool  fov_method = true;
        bool  must_be_visible = true;
        bool  must_not_reload = false;
        bool  ignore_friends = true;
        bool  draw_aim_point = false;
        float aim_point_size = 2.f;
        bool  draw_fov = true;
        float fov = 3.f;
        uint32_t aim_key = VK_LBUTTON;
        int   target_selection = 0;   // 0=FOV, 1=Distance with FOV
        bool  auto_bone = true;
        int   bone = 0;
        float min_time_to_target = 0.15f;
        float max_time_to_target = 1.0f;
        float vehicle_smooth = 5.f;
        float smoothing = 0.35f;          // suavizado legit
        float max_angle_per_tick = 2.5f;  // limite anti-snap
        char  legit_profile[16] = "balanced"; // off|legit|balanced|hard
        Color4 fov_color = color_from_u32(0xFFFFFF);
        Color4 aim_point_color = color_from_u32(0xFF0000);
    };

    struct WeaponsSettings
    {
        bool  c4_bot = false;
        bool  c4_always_active = false;
        bool  c4_auto_detonate = true;
        uint32_t c4_detonation_key = VK_E;
        float c4_radius = 3.f;
        float c4_min_damage = 50.f;
        float c4_damage_radius = 2.f;
        float c4_lethal_radius = 1.f;
        bool  c4_prevent_self_damage = true;
        bool  c4_ignore_friends = true;
        bool  no_recoil = false;
        float recoil_decrease_scale = 50.f;
    };

    struct RadarSettings
    {
        bool  radar = false;
        bool  circular = false;
        float zoom = 1.f;
    };

    struct SpectatorSettings
    {
        bool  spectator_list = true;
        bool  raw_drawing = false;
    };

    struct InfantrySettings
    {
        bool  nearby_enemies = true;
        bool  light_tech = true;
    };

    struct MiscSettings
    {
        bool  overheat_control = false;
        float overheat_duration = 1.f;
    };

    struct FairFightSettings
    {
        bool smoothing_enabled = true;   // activo por defecto
        float fov_limit = 4.0f;
        float jitter = 0.15f;
        int aim_tick_hz = 30;            // cadencia desacoplada del framerate
    };

    struct Settings
    {
        int version = 1;

        std::string mode = "inject";     // "inject" (por defecto) | "external"
        uint32_t hotkey_vk = VK_INSERT;  // reasignable, persistente, en caliente
        bool menu_visible_on_start = false; // menú oculto al arrancar

        WindowSettings window;
        EspSettings esp;
        AimbotSettings aimbot;
        WeaponsSettings weapons;
        RadarSettings radar;
        SpectatorSettings spectator;
        InfantrySettings infantry;
        MiscSettings misc;
        FairFightSettings fairfight;

        bool toggle_gdi = true;   // interruptores independientes, activos por defecto
        bool toggle_dxgi = true;
        bool toggle_wgc = true;

        bool streamer_mode = false; // conservado, independiente del bypass
        bool disable_watermark = true;
        std::string log_level = "info";

        std::vector<std::string> friends;
        std::vector<std::string> blacklist;
        bool blacklist_enabled = true;
        bool blacklist_warn = true;

        // Carga con validación tolerante. Nunca falla: ante JSON corrupto,
        // defaults. err recibe el motivo si lo hubo (no fatal).
        void load(std::string* err = nullptr);
        void save(std::string* err = nullptr) const;

        // Ruta del JSON (%LOCALAPPDATA%\Spankerfield\settings.json).
        static std::wstring config_path();
    };
} // namespace sf::exe