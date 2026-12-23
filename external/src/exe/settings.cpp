// settings.cpp — Implementación con nlohmann/json y migrador tolerante.
#include "settings.h"
#include <nlohmann/json.hpp>
#include <shlobj.h>
#include <fstream>
#include <sstream>

namespace sf::exe
{
    namespace
    {
        using json = nlohmann::json;

        // Lectura tolerante campo a campo: campo corrupto -> default.
        template <typename T>
        T json_get(const json& j, const char* key, T def)
        {
            try
            {
                if (j.contains(key) && !j[key].is_null())
                    return j[key].get<T>();
            }
            catch (...)
            {
            }
            return def;
        }

        json color_to_json(const Color4& c)
        {
            return json{ {"r", c.r}, {"g", c.g}, {"b", c.b}, {"a", c.a} };
        }
        Color4 color_from_json(const json& j, const char* key, Color4 def)
        {
            if (!j.contains(key) || !j[key].is_object())
                return def;
            const auto& o = j[key];
            Color4 c = def;
            c.r = json_get(o, "r", c.r);
            c.g = json_get(o, "g", c.g);
            c.b = json_get(o, "b", c.b);
            c.a = json_get(o, "a", c.a);
            return c;
        }

        json settings_to_json(const Settings& s)
        {
            json j;
            j["version"] = s.version;
            j["mode"] = s.mode;
            j["hotkey_vk"] = s.hotkey_vk;
            j["menu_visible_on_start"] = s.menu_visible_on_start;

            j["window"] = {
                {"x", s.window.x}, {"y", s.window.y},
                {"width", s.window.width}, {"height", s.window.height},
            };

            j["esp"] = {
                {"draw_esp", s.esp.draw_esp}, {"esp_distance", s.esp.esp_distance},
                {"draw_vehicles", s.esp.draw_vehicles}, {"draw_teammates", s.esp.draw_teammates},
                {"draw_friends", s.esp.draw_friends}, {"draw_box", s.esp.draw_box},
                {"box_fill", s.esp.box_fill}, {"box_style", s.esp.box_style},
                {"draw_3d_box", s.esp.draw_3d_box}, {"draw_eye_tracer", s.esp.draw_eye_tracer},
                {"draw_line", s.esp.draw_line}, {"draw_name", s.esp.draw_name},
                {"draw_distance", s.esp.draw_distance}, {"draw_health", s.esp.draw_health},
                {"draw_crosshair", s.esp.draw_crosshair}, {"crosshair_type", s.esp.crosshair_type},
                {"crosshair_size", s.esp.crosshair_size}, {"skeleton", s.esp.skeleton},
                {"draw_health_bar", s.esp.draw_health_bar},
                {"box_color", color_to_json(s.esp.box_color)},
                {"text_color", color_to_json(s.esp.text_color)},
                {"crosshair_color", color_to_json(s.esp.crosshair_color)},
            };

            j["aimbot"] = {
                {"enabled", s.aimbot.enabled}, {"vehicle", s.aimbot.vehicle},
                {"snap_to_target", s.aimbot.snap_to_target}, {"non_standard", s.aimbot.non_standard},
                {"fov_method", s.aimbot.fov_method}, {"must_be_visible", s.aimbot.must_be_visible},
                {"must_not_reload", s.aimbot.must_not_reload}, {"ignore_friends", s.aimbot.ignore_friends},
                {"draw_aim_point", s.aimbot.draw_aim_point}, {"aim_point_size", s.aimbot.aim_point_size},
                {"draw_fov", s.aimbot.draw_fov}, {"fov", s.aimbot.fov},
                {"aim_key", s.aimbot.aim_key}, {"target_selection", s.aimbot.target_selection},
                {"auto_bone", s.aimbot.auto_bone}, {"bone", s.aimbot.bone},
                {"min_time_to_target", s.aimbot.min_time_to_target},
                {"max_time_to_target", s.aimbot.max_time_to_target},
                {"vehicle_smooth", s.aimbot.vehicle_smooth},
                {"smoothing", s.aimbot.smoothing}, {"max_angle_per_tick", s.aimbot.max_angle_per_tick},
                {"legit_profile", s.aimbot.legit_profile},
                {"fov_color", color_to_json(s.aimbot.fov_color)},
                {"aim_point_color", color_to_json(s.aimbot.aim_point_color)},
            };

            j["weapons"] = {
                {"c4_bot", s.weapons.c4_bot}, {"c4_always_active", s.weapons.c4_always_active},
                {"c4_auto_detonate", s.weapons.c4_auto_detonate},
                {"c4_detonation_key", s.weapons.c4_detonation_key},
                {"c4_radius", s.weapons.c4_radius}, {"c4_min_damage", s.weapons.c4_min_damage},
                {"c4_damage_radius", s.weapons.c4_damage_radius}, {"c4_lethal_radius", s.weapons.c4_lethal_radius},
                {"c4_prevent_self_damage", s.weapons.c4_prevent_self_damage},
                {"c4_ignore_friends", s.weapons.c4_ignore_friends},
                {"no_recoil", s.weapons.no_recoil}, {"recoil_decrease_scale", s.weapons.recoil_decrease_scale},
            };

            j["radar"] = { {"radar", s.radar.radar}, {"circular", s.radar.circular}, {"zoom", s.radar.zoom} };
            j["spectator"] = { {"spectator_list", s.spectator.spectator_list}, {"raw_drawing", s.spectator.raw_drawing} };
            j["infantry"] = { {"nearby_enemies", s.infantry.nearby_enemies}, {"light_tech", s.infantry.light_tech} };
            j["misc"] = { {"overheat_control", s.misc.overheat_control}, {"overheat_duration", s.misc.overheat_duration} };

            j["fairfight"] = {
                {"smoothing_enabled", s.fairfight.smoothing_enabled},
                {"fov_limit", s.fairfight.fov_limit},
                {"jitter", s.fairfight.jitter},
                {"aim_tick_hz", s.fairfight.aim_tick_hz},
            };

            j["toggles"] = {
                {"gdi", s.toggle_gdi}, {"dxgi", s.toggle_dxgi}, {"wgc", s.toggle_wgc},
            };

            j["streamer_mode"] = s.streamer_mode;
            j["disable_watermark"] = s.disable_watermark;
            j["log_level"] = s.log_level;

            j["friends"] = s.friends;
            j["blacklist"] = s.blacklist;
            j["blacklist_enabled"] = s.blacklist_enabled;
            j["blacklist_warn"] = s.blacklist_warn;
            return j;
        }

        // Migrador tolerante en ambos sentidos: versiones futuras conservan
        // campos desconocidos; versiones antiguas reciben defaults.
        void migrate(json& j, int from_version)
        {
            if (from_version < 1)
            {
                // Esquema inicial: nada que migrar todavía.
            }
            j["version"] = 1;
        }

        void load_string_list(const json& j, const char* key, std::vector<std::string>& out)
        {
            out.clear();
            if (!j.contains(key) || !j[key].is_array())
                return;
            for (const auto& v : j[key])
            {
                if (v.is_string())
                    out.push_back(v.get<std::string>());
            }
        }
    }

    std::wstring Settings::config_path()
    {
        wchar_t path[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path)))
        {
            std::wstring dir = std::wstring(path) + L"\\Spankerfield";
            CreateDirectoryW(dir.c_str(), nullptr);
            return dir + L"\\settings.json";
        }
        return L"settings.json";
    }

    void Settings::load(std::string* err)
    {
        const auto path = config_path();
        std::ifstream f(path);
        if (!f.is_open())
        {
            if (err) *err = "sin archivo de configuración; se usan defaults";
            return; // defaults
        }

        json j;
        try
        {
            j = json::parse(f);
        }
        catch (const std::exception& e)
        {
            if (err) *err = std::string("JSON mal formado; se usan defaults: ") + e.what();
            return; // nunca abortar por un JSON mal formado
        }

        if (!j.is_object())
        {
            if (err) *err = "JSON no es un objeto; se usan defaults";
            return;
        }

        const int from_version = json_get(j, "version", 1);
        migrate(j, from_version);

        version = json_get(j, "version", 1);
        mode = json_get(j, "mode", std::string("inject"));
        if (mode != "inject" && mode != "external")
            mode = "inject";
        hotkey_vk = json_get(j, "hotkey_vk", static_cast<uint32_t>(VK_INSERT));
        menu_visible_on_start = json_get(j, "menu_visible_on_start", false);

        if (j.contains("window") && j["window"].is_object())
        {
            const auto& w = j["window"];
            window.x = json_get(w, "x", window.x);
            window.y = json_get(w, "y", window.y);
            window.width = json_get(w, "width", window.width);
            window.height = json_get(w, "height", window.height);
            // Sanidad: 850x750 inicial como piso.
            if (window.width < 400) window.width = 850;
            if (window.height < 400) window.height = 750;
        }
        if (j.contains("esp") && j["esp"].is_object())
        {
            const auto& e = j["esp"];
            esp.draw_esp = json_get(e, "draw_esp", esp.draw_esp);
            esp.esp_distance = json_get(e, "esp_distance", esp.esp_distance);
            esp.draw_vehicles = json_get(e, "draw_vehicles", esp.draw_vehicles);
            esp.draw_teammates = json_get(e, "draw_teammates", esp.draw_teammates);
            esp.draw_friends = json_get(e, "draw_friends", esp.draw_friends);
            esp.draw_box = json_get(e, "draw_box", esp.draw_box);
            esp.box_fill = json_get(e, "box_fill", esp.box_fill);
            esp.box_style = json_get(e, "box_style", esp.box_style);
            esp.draw_3d_box = json_get(e, "draw_3d_box", esp.draw_3d_box);
            esp.draw_eye_tracer = json_get(e, "draw_eye_tracer", esp.draw_eye_tracer);
            esp.draw_line = json_get(e, "draw_line", esp.draw_line);
            esp.draw_name = json_get(e, "draw_name", esp.draw_name);
            esp.draw_distance = json_get(e, "draw_distance", esp.draw_distance);
            esp.draw_health = json_get(e, "draw_health", esp.draw_health);
            esp.draw_crosshair = json_get(e, "draw_crosshair", esp.draw_crosshair);
            esp.crosshair_type = json_get(e, "crosshair_type", esp.crosshair_type);
            esp.crosshair_size = json_get(e, "crosshair_size", esp.crosshair_size);
            esp.skeleton = json_get(e, "skeleton", esp.skeleton);
            esp.draw_health_bar = json_get(e, "draw_health_bar", esp.draw_health_bar);
            esp.box_color = color_from_json(e, "box_color", esp.box_color);
            esp.text_color = color_from_json(e, "text_color", esp.text_color);
            esp.crosshair_color = color_from_json(e, "crosshair_color", esp.crosshair_color);
        }
        if (j.contains("aimbot") && j["aimbot"].is_object())
        {
            const auto& a = j["aimbot"];
            aimbot.enabled = json_get(a, "enabled", aimbot.enabled);
            aimbot.vehicle = json_get(a, "vehicle", aimbot.vehicle);
            aimbot.snap_to_target = json_get(a, "snap_to_target", aimbot.snap_to_target);
            aimbot.non_standard = json_get(a, "non_standard", aimbot.non_standard);
            aimbot.fov_method = json_get(a, "fov_method", aimbot.fov_method);
            aimbot.must_be_visible = json_get(a, "must_be_visible", aimbot.must_be_visible);
            aimbot.must_not_reload = json_get(a, "must_not_reload", aimbot.must_not_reload);
            aimbot.ignore_friends = json_get(a, "ignore_friends", aimbot.ignore_friends);
            aimbot.draw_aim_point = json_get(a, "draw_aim_point", aimbot.draw_aim_point);
            aimbot.aim_point_size = json_get(a, "aim_point_size", aimbot.aim_point_size);
            aimbot.draw_fov = json_get(a, "draw_fov", aimbot.draw_fov);
            aimbot.fov = json_get(a, "fov", aimbot.fov);
            aimbot.aim_key = json_get(a, "aim_key", aimbot.aim_key);
            aimbot.target_selection = json_get(a, "target_selection", aimbot.target_selection);
            aimbot.auto_bone = json_get(a, "auto_bone", aimbot.auto_bone);
            aimbot.bone = json_get(a, "bone", aimbot.bone);
            aimbot.min_time_to_target = json_get(a, "min_time_to_target", aimbot.min_time_to_target);
            aimbot.max_time_to_target = json_get(a, "max_time_to_target", aimbot.max_time_to_target);
            aimbot.vehicle_smooth = json_get(a, "vehicle_smooth", aimbot.vehicle_smooth);
            aimbot.smoothing = json_get(a, "smoothing", aimbot.smoothing);
            aimbot.max_angle_per_tick = json_get(a, "max_angle_per_tick", aimbot.max_angle_per_tick);
            const auto prof = json_get(a, "legit_profile", std::string("balanced"));
            _snprintf_s(aimbot.legit_profile, sizeof(aimbot.legit_profile), _TRUNCATE, "%s", prof.c_str());
            aimbot.fov_color = color_from_json(a, "fov_color", aimbot.fov_color);
            aimbot.aim_point_color = color_from_json(a, "aim_point_color", aimbot.aim_point_color);
        }
        if (j.contains("weapons") && j["weapons"].is_object())
        {
            const auto& w = j["weapons"];
            weapons.c4_bot = json_get(w, "c4_bot", weapons.c4_bot);
            weapons.c4_always_active = json_get(w, "c4_always_active", weapons.c4_always_active);
            weapons.c4_auto_detonate = json_get(w, "c4_auto_detonate", weapons.c4_auto_detonate);
            weapons.c4_detonation_key = json_get(w, "c4_detonation_key", weapons.c4_detonation_key);
            weapons.c4_radius = json_get(w, "c4_radius", weapons.c4_radius);
            weapons.c4_min_damage = json_get(w, "c4_min_damage", weapons.c4_min_damage);
            weapons.c4_damage_radius = json_get(w, "c4_damage_radius", weapons.c4_damage_radius);
            weapons.c4_lethal_radius = json_get(w, "c4_lethal_radius", weapons.c4_lethal_radius);
            weapons.c4_prevent_self_damage = json_get(w, "c4_prevent_self_damage", weapons.c4_prevent_self_damage);
            weapons.c4_ignore_friends = json_get(w, "c4_ignore_friends", weapons.c4_ignore_friends);
            weapons.no_recoil = json_get(w, "no_recoil", weapons.no_recoil);
            weapons.recoil_decrease_scale = json_get(w, "recoil_decrease_scale", weapons.recoil_decrease_scale);
        }
        if (j.contains("radar") && j["radar"].is_object())
        {
            const auto& r = j["radar"];
            radar.radar = json_get(r, "radar", radar.radar);
            radar.circular = json_get(r, "circular", radar.circular);
            radar.zoom = json_get(r, "zoom", radar.zoom);
        }
        if (j.contains("spectator") && j["spectator"].is_object())
        {
            const auto& s = j["spectator"];
            spectator.spectator_list = json_get(s, "spectator_list", spectator.spectator_list);
            spectator.raw_drawing = json_get(s, "raw_drawing", spectator.raw_drawing);
        }
        if (j.contains("infantry") && j["infantry"].is_object())
        {
            const auto& in = j["infantry"];
            infantry.nearby_enemies = json_get(in, "nearby_enemies", infantry.nearby_enemies);
            infantry.light_tech = json_get(in, "light_tech", infantry.light_tech);
        }
        if (j.contains("misc") && j["misc"].is_object())
        {
            const auto& m = j["misc"];
            misc.overheat_control = json_get(m, "overheat_control", misc.overheat_control);
            misc.overheat_duration = json_get(m, "overheat_duration", misc.overheat_duration);
        }
        if (j.contains("fairfight") && j["fairfight"].is_object())
        {
            const auto& ff = j["fairfight"];
            fairfight.smoothing_enabled = json_get(ff, "smoothing_enabled", fairfight.smoothing_enabled);
            fairfight.fov_limit = json_get(ff, "fov_limit", fairfight.fov_limit);
            fairfight.jitter = json_get(ff, "jitter", fairfight.jitter);
            fairfight.aim_tick_hz = json_get(ff, "aim_tick_hz", fairfight.aim_tick_hz);
        }
        if (j.contains("toggles") && j["toggles"].is_object())
        {
            const auto& t = j["toggles"];
            toggle_gdi = json_get(t, "gdi", toggle_gdi);
            toggle_dxgi = json_get(t, "dxgi", toggle_dxgi);
            toggle_wgc = json_get(t, "wgc", toggle_wgc);
        }
        streamer_mode = json_get(j, "streamer_mode", streamer_mode);
        disable_watermark = json_get(j, "disable_watermark", disable_watermark);
        log_level = json_get(j, "log_level", std::string("info"));
        load_string_list(j, "friends", friends);
        load_string_list(j, "blacklist", blacklist);
        blacklist_enabled = json_get(j, "blacklist_enabled", blacklist_enabled);
        blacklist_warn = json_get(j, "blacklist_warn", blacklist_warn);
    }

    void Settings::save(std::string* err) const
    {
        try
        {
            const auto path = config_path();
            std::ofstream f(path, std::ios::trunc);
            if (!f.is_open())
            {
                if (err) *err = "no se pudo abrir el archivo de configuración para escritura";
                return;
            }
            f << settings_to_json(*this).dump(2);
        }
        catch (const std::exception& e)
        {
            if (err) *err = std::string("error al guardar: ") + e.what();
        }
    }
} // namespace sf::exe