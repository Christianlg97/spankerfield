// ui.cpp — Menú ImGui del EXE: paleta original, 10 pestañas, banner de
// estado 'no adjunto', barra inferior y estado por ruta de bypass.
//
// Fidelidad: diseño, paleta, tipografía, pestañas, espaciados y navegación
// del original (gui.cpp dx_init), sin rediseño. Separación estricta: la UI
// NO conoce offsets; solo consume el snapshot de la memoria compartida y el
// estado de enlace del App.
#include "ui.h"
#include "app.h"
#include "../shared/protocol.h"
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <string>
#include <vector>

namespace sf::exe::ui
{
    namespace
    {
        // -------------------------------------------------------------------
        // Helpers de color (Color4 <-> float[4] de ImGui).
        // -------------------------------------------------------------------
        void color_edit(const char* label, Color4& c)
        {
            float f[4] = { c.r, c.g, c.b, c.a };
            if (ImGui::ColorEdit4(label, f, ImGuiColorEditFlags_AlphaBar))
            {
                c.r = f[0]; c.g = f[1]; c.b = f[2]; c.a = f[3];
            }
        }

        // -------------------------------------------------------------------
        // Etiquetas de teclas para el selector de hotkey (combo, sin foco).
        // -------------------------------------------------------------------
        struct VkEntry { uint32_t vk; const char* label; };
        const VkEntry k_vk_list[] = {
            { VK_INSERT, "INSERT" }, { VK_END, "END" }, { VK_HOME, "HOME" },
            { VK_DELETE, "DELETE" }, { VK_NUMLOCK, "NUM LOCK" }, { VK_PAUSE, "PAUSE" },
            { VK_F1, "F1" }, { VK_F2, "F2" }, { VK_F3, "F3" }, { VK_F4, "F4" },
            { VK_F5, "F5" }, { VK_F6, "F6" }, { VK_F7, "F7" }, { VK_F8, "F8" },
            { VK_F9, "F9" }, { VK_F10, "F10" }, { VK_F11, "F11" }, { VK_F12, "F12" },
            { VK_BACK, "BACKSPACE" }, { VK_TAB, "TAB" }, { VK_CAPITAL, "CAPS LOCK" },
            { VK_OEM_1, "; ;" }, { VK_OEM_PLUS, "+ =" }, { VK_OEM_COMMA, ", ," },
            { VK_OEM_MINUS, "- -" }, { VK_OEM_PERIOD, ". ." }, { VK_OEM_2, "/ ?" },
            { VK_OEM_3, "` `" }, { VK_OEM_4, "[ [" }, { VK_OEM_5, "\\ \\" },
            { VK_OEM_6, "] ]" }, { VK_OEM_7, "' '" },
        };
        const char* vk_label(uint32_t vk)
        {
            for (const auto& e : k_vk_list)
                if (e.vk == vk) return e.label;
            static char buf[16];
            snprintf(buf, sizeof(buf), "0x%02X", vk);
            return buf;
        }
        int vk_index(uint32_t vk)
        {
            for (int i = 0; i < (int)(sizeof(k_vk_list) / sizeof(k_vk_list[0])); ++i)
                if (k_vk_list[i].vk == vk) return i;
            return -1;
        }

        // -------------------------------------------------------------------
        // Estado de ruta de bypass leído de la memoria compartida. La UI
        // nunca muestra "activo" sin que el núcleo reporte RouteStatus::Active.
        // -------------------------------------------------------------------
        RouteStatus get_route(App& app, BypassRoute route)
        {
            if (!app.shared.valid()) return RouteStatus::NotInstalled;
            auto* st = app.shared.state();
            LONG v = (route == BypassRoute::Gdi) ? rd(st->route_gdi)
                   : (route == BypassRoute::DxgiDD) ? rd(st->route_dxgi)
                   : rd(st->route_wgc);
            return static_cast<RouteStatus>(v);
        }
        const char* route_label(RouteStatus s)
        {
            switch (s)
            {
            case RouteStatus::Active:      return "activo";
            case RouteStatus::Unsupported: return "no soportado";
            case RouteStatus::Degraded:    return "degradado";
            case RouteStatus::Disabled:    return "desactivado";
            default:                       return "inactivo";
            }
        }
        ImVec4 route_color(RouteStatus s)
        {
            switch (s)
            {
            case RouteStatus::Active:      return ImVec4(0.30f, 0.85f, 0.35f, 1.f);
            case RouteStatus::Degraded:    return ImVec4(0.95f, 0.75f, 0.25f, 1.f);
            case RouteStatus::Unsupported: return ImVec4(0.90f, 0.45f, 0.35f, 1.f);
            case RouteStatus::Disabled:    return ImVec4(0.55f, 0.55f, 0.55f, 1.f);
            default:                       return ImVec4(0.55f, 0.55f, 0.55f, 1.f);
            }
        }

        // -------------------------------------------------------------------
        // Banner de cabecera (estado de enlace). Persistente en 'no adjunto'.
        // -------------------------------------------------------------------
        void draw_header(App& app)
        {
            const auto st = app.attach_state();
            switch (st)
            {
            case AttachState::Detached:
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.78f, 0.25f, 1.f));
                ImGui::TextWrapped("bf4.exe no detectado — estado «no adjunto»: se muestran valores por "
                                   "defecto y los controles de escritura están deshabilitados. La app "
                                   "enlazará sola al abrir el juego.");
                ImGui::PopStyleColor();
                break;
            case AttachState::Attaching:
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.80f, 1.f, 1.f));
                ImGui::Text("Enlazando con bf4.exe…");
                ImGui::PopStyleColor();
                break;
            case AttachState::Attached:
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.90f, 0.45f, 1.f));
                ImGui::Text("Adjunto a bf4.exe — capa de memoria activa.");
                ImGui::PopStyleColor();
                break;
            case AttachState::Dying:
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.70f, 0.30f, 1.f));
                ImGui::Text("Proceso terminado — drenando y restaurando…");
                ImGui::PopStyleColor();
                break;
            }
            ImGui::Separator();
        }

        // -------------------------------------------------------------------
        // Barra inferior de estado (indicador de estado por ruta + snapshot).
        // -------------------------------------------------------------------
        void draw_footer(App& app)
        {
            const ImVec2 ds = ImGui::GetIO().DisplaySize;
            const float footer_h = 26.f;
            ImGui::SetNextWindowPos(ImVec2(0.f, ds.y - footer_h));
            ImGui::SetNextWindowSize(ImVec2(ds.x, footer_h));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.08f, 0.08f, 0.08f, 0.96f));
            ImGui::Begin("##footer", nullptr,
                ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoScrollWithMouse |
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoFocusOnAppearing |
                ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);

            const auto st = app.attach_state();
            const bool attached = (st == AttachState::Attached);

            ImGui::Text("%s", attached ? "ENLAZADO" :
                        (st == AttachState::Attaching ? "ENLAZANDO" :
                        (st == AttachState::Dying ? "DRENANDO" : "NO ADJUNTO")));
            ImGui::SameLine(0, 14);
            ImGui::TextDisabled("modo %s", app.run_mode() == RunMode::External ? "external" : "inject");

            // Estado por ruta: nunca "activo" sin hook puesto.
            ImGui::SameLine(0, 14);
            ImGui::TextDisabled("GDI:");
            ImGui::SameLine(0, 4);
            { RouteStatus r = get_route(app, BypassRoute::Gdi); ImGui::PushStyleColor(ImGuiCol_Text, route_color(r)); ImGui::TextUnformatted(route_label(r)); ImGui::PopStyleColor(); }
            ImGui::SameLine(0, 10);
            ImGui::TextDisabled("DXGI DD:");
            ImGui::SameLine(0, 4);
            { RouteStatus r = get_route(app, BypassRoute::DxgiDD); ImGui::PushStyleColor(ImGuiCol_Text, route_color(r)); ImGui::TextUnformatted(route_label(r)); ImGui::PopStyleColor(); }
            ImGui::SameLine(0, 10);
            ImGui::TextDisabled("WGC:");
            ImGui::SameLine(0, 4);
            { RouteStatus r = get_route(app, BypassRoute::Wgc); ImGui::PushStyleColor(ImGuiCol_Text, route_color(r)); ImGui::TextUnformatted(route_label(r)); ImGui::PopStyleColor(); }

            // Snapshot (placeholders sin fingir datos reales).
            ImGui::SameLine(0, 14);
            if (attached && app.shared.valid())
                ImGui::Text("jugadores: %d", (int)rd(app.shared.state()->player_count));
            else
                ImGui::TextDisabled("jugadores: —");

            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }

        // Sección deshabilitada cuando no hay adjunción (controles de
        // escritura/estado de juego). Muestra un tooltip explicativo.
        struct DisabledWhenDetached
        {
            bool attached;
            DisabledWhenDetached(bool a) : attached(a) { if (!a) ImGui::BeginDisabled(); }
            ~DisabledWhenDetached() { if (!attached) ImGui::EndDisabled(); }
        };

        // -------------------------------------------------------------------
        // Pestaña: Aimbot
        // -------------------------------------------------------------------
        void tab_aimbot(App& app, bool attached)
        {
            auto& a = app.settings.aimbot;
            DisabledWhenDetached dis(attached);

            ImGui::Checkbox("Aimbot", &a.enabled);
            ImGui::Checkbox("Vehicle aimbot", &a.vehicle);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Se activa al ir dentro de vehículos.");
            ImGui::Checkbox("Snap to target", &a.snap_to_target);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Apunta automáticamente a los enemigos.");
            ImGui::Checkbox("Support non-standart weapons", &a.non_standard);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Permite predecir lanzacohetes y similares.");
            ImGui::Checkbox("FOV target selection", &a.fov_method);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bloquea objetivos sin visibility completa.");
            ImGui::Checkbox("Target must be visible", &a.must_be_visible);
            ImGui::Checkbox("Don't aim while reloading", &a.must_not_reload);
            ImGui::Checkbox("Ignore friends", &a.ignore_friends);

            ImGui::Separator();
            ImGui::Checkbox("Draw aim point", &a.draw_aim_point);
            if (a.draw_aim_point)
            {
                ImGui::PushItemWidth(300.f);
                ImGui::SliderFloat("Point scale##AP", &a.aim_point_size, 0.1f, 10.f);
                ImGui::PopItemWidth();
                color_edit("Point color##AP", a.aim_point_color);
            }

            if (a.fov_method)
            {
                ImGui::Separator();
                ImGui::Checkbox("Draw FOV", &a.draw_fov);
                ImGui::PushItemWidth(300.f);
                ImGui::SliderFloat("FOV##Aimbot", &a.fov, 0.f, 180.f);
                ImGui::PopItemWidth();
                if (a.fov >= 80.f)
                {
                    ImGui::SameLine();
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.6f, 0.3f, 1.f));
                    ImGui::TextUnformatted("(FOV alto: riesgo de baneo)");
                    ImGui::PopStyleColor();
                }
                color_edit("FOV color##FOV", a.fov_color);
                ImGui::Separator();
            }

            ImGui::Separator();
            ImGui::Text("Target Selection");
            const char* methods[] = { "FOV", "Distance with FOV" };
            ImGui::PushItemWidth(300.f);
            ImGui::Combo("Target selection method##Aimbot", &a.target_selection, methods, 2);
            ImGui::PopItemWidth();
            ImGui::Checkbox("Auto aim bone", &a.auto_bone);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Selecciona el mejor hueso (cabeza -> torso -> cadera).");

            ImGui::Separator();
            ImGui::Text("Soldier");
            ImGui::PushItemWidth(300.f);
            ImGui::SliderFloat("Minimum time to target (sec)##Aimbot", &a.min_time_to_target, 0.01f, a.max_time_to_target);
            ImGui::SliderFloat("Maximum time to target (sec)##Aimbot", &a.max_time_to_target, a.min_time_to_target, 10.f);
            ImGui::Text("Vehicle");
            ImGui::SliderFloat("Smoothing factor##Aimbot", &a.vehicle_smooth, 0.f, 20.f);
            ImGui::PopItemWidth();

            ImGui::Separator();
            ImGui::Text("FairFight (legit)");
            ImGui::PushItemWidth(300.f);
            ImGui::SliderFloat("Smoothing##Legit", &a.smoothing, 0.f, 1.f);
            ImGui::SliderFloat("Max angle per tick##Legit", &a.max_angle_per_tick, 0.1f, 10.f);
            const char* profiles[] = { "off", "legit", "balanced", "hard" };
            int prof_idx = 2;
            {
                const std::string p(a.legit_profile);
                for (int i = 0; i < 4; ++i) if (p == profiles[i]) { prof_idx = i; break; }
            }
            if (ImGui::Combo("Legit profile##Legit", &prof_idx, profiles, 4))
                snprintf(a.legit_profile, sizeof(a.legit_profile), "%s", profiles[prof_idx]);
            ImGui::PopItemWidth();
        }

        // -------------------------------------------------------------------
        // Pestaña: Weapons
        // -------------------------------------------------------------------
        void tab_weapons(App& app, bool attached)
        {
            auto& w = app.settings.weapons;
            DisabledWhenDetached dis(attached);

            if (ImGui::CollapsingHeader("C4 Bot", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Text("Se recomiendan los valores por defecto.");
                ImGui::Checkbox("C4 Bot##C4", &w.c4_bot);
                ImGui::Checkbox("Always active", &w.c4_always_active);
                ImGui::Checkbox("Auto detonate", &w.c4_auto_detonate);
                ImGui::PushItemWidth(300.f);
                ImGui::SliderFloat("Enemy detection radius", &w.c4_radius, 0.f, 7.f);
                ImGui::SliderFloat("Minimum amount of damage dealt", &w.c4_min_damage, 0.f, 95.f);
                ImGui::SliderFloat("Damage radius", &w.c4_damage_radius, 0.f, 5.f);
                ImGui::SliderFloat("Lethal radius", &w.c4_lethal_radius, 0.f, 3.f);
                ImGui::PopItemWidth();
                ImGui::Checkbox("Prevent self damage", &w.c4_prevent_self_damage);
                ImGui::Checkbox("Ignore friends", &w.c4_ignore_friends);
            }

            ImGui::Separator();

            if (ImGui::CollapsingHeader("Weapon sway", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::Checkbox("No recoil", &w.no_recoil);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Si te espectean, el retroceso raro delata el uso.");
                ImGui::PushItemWidth(200.f);
                ImGui::SliderFloat("Recoil decrease scale##RC", &w.recoil_decrease_scale, 0.f, 100.f, "%.2f");
                ImGui::PopItemWidth();
            }
        }

        // -------------------------------------------------------------------
        // Pestaña: Visuals
        // -------------------------------------------------------------------
        void tab_visuals(App& app, bool attached)
        {
            auto& e = app.settings.esp;
            DisabledWhenDetached dis(attached);

            ImGui::Checkbox("Draw ESP", &e.draw_esp);
            ImGui::PushItemWidth(300.f);
            ImGui::SliderFloat("Distance##ESP", &e.esp_distance, 1.f, 10000.f);
            ImGui::PopItemWidth();

            ImGui::Separator();
            ImGui::Checkbox("Draw vehicles##ESP", &e.draw_vehicles);
            ImGui::SameLine();
            ImGui::Checkbox("Draw teammates##ESP", &e.draw_teammates);
            ImGui::SameLine();
            ImGui::Checkbox("Draw friends##ESP", &e.draw_friends);

            ImGui::Separator();
            ImGui::Checkbox("Draw 2D box", &e.draw_box);
            ImGui::SameLine();
            ImGui::Checkbox("Fill box", &e.box_fill);
            ImGui::PushItemWidth(300.f);
            ImGui::SliderInt("Box style", &e.box_style, 1, 6);
            ImGui::PopItemWidth();
            color_edit("Box color", e.box_color);
            if (e.box_fill) color_edit("Box fill color", e.box_color);

            ImGui::Separator();
            ImGui::Checkbox("Draw 3D box", &e.draw_3d_box);
            ImGui::Checkbox("Draw eye tracer", &e.draw_eye_tracer);
            ImGui::Checkbox("Draw line", &e.draw_line);

            ImGui::Separator();
            ImGui::Checkbox("Draw name", &e.draw_name);
            ImGui::SameLine();
            ImGui::Checkbox("Draw distance", &e.draw_distance);
            ImGui::SameLine();
            ImGui::Checkbox("Draw health bar", &e.draw_health);

            ImGui::Separator();
            ImGui::Checkbox("Draw crosshair", &e.draw_crosshair);
            ImGui::SameLine();
            ImGui::Checkbox("Draw skeleton", &e.skeleton);
            ImGui::PushItemWidth(300.f);
            ImGui::SliderInt("Crosshair type", &e.crosshair_type, 0, 5);
            ImGui::SliderFloat("Crosshair size", &e.crosshair_size, 0.1f, 100.f);
            ImGui::PopItemWidth();
            color_edit("Crosshair##CS", e.crosshair_color);

            ImGui::Separator();
            ImGui::Text("Text color");
            color_edit("Text##TX", e.text_color);

            // Snapshot de jugadores (placeholders sin adjunción).
            ImGui::Separator();
            ImGui::Text("Snapshot (solo lectura)");
            if (attached && app.shared.valid())
            {
                auto* st = app.shared.state();
                ImGui::Text("Jugadores leídos: %d", (int)rd(st->player_count));
                ImGui::Text("Cámara: %.1f, %.1f, %.1f", st->camera.pos[0], st->camera.pos[1], st->camera.pos[2]);
            }
            else
            {
                ImGui::TextDisabled("Jugadores leídos: —");
                ImGui::TextDisabled("Cámara: —");
            }
        }

        // -------------------------------------------------------------------
        // Pestaña: Radar
        // -------------------------------------------------------------------
        void tab_radar(App& app, bool attached)
        {
            auto& r = app.settings.radar;
            DisabledWhenDetached dis(attached);
            ImGui::Checkbox("Radar", &r.radar);
            ImGui::SameLine();
            ImGui::Checkbox("Circular shape", &r.circular);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Radar circular en vez de cuadrado.");
            ImGui::PushItemWidth(300.f);
            ImGui::SliderFloat("Zoom##Radar", &r.zoom, 0.5f, 4.f);
            ImGui::PopItemWidth();
        }

        // -------------------------------------------------------------------
        // Pestaña: Spectator list
        // -------------------------------------------------------------------
        void tab_spectator(App& app, bool attached)
        {
            auto& s = app.settings.spectator;
            DisabledWhenDetached dis(attached);
            ImGui::Checkbox("Spectator list", &s.spectator_list);
            ImGui::SameLine();
            ImGui::Checkbox("Raw drawing", &s.raw_drawing);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Dibuja la lista de espectadores sin estilo.");
        }

        // -------------------------------------------------------------------
        // Pestaña: Infantry alert
        // -------------------------------------------------------------------
        void tab_infantry(App& app, bool attached)
        {
            auto& i = app.settings.infantry;
            DisabledWhenDetached dis(attached);
            ImGui::Checkbox("Nearby enemies", &i.nearby_enemies);
            ImGui::SameLine();
            ImGui::Checkbox("Infantry vehicles", &i.light_tech);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Avisar de vehículos de infantería cercanos.");
        }

        // -------------------------------------------------------------------
        // Pestaña: Misc
        // -------------------------------------------------------------------
        void tab_misc(App& app, bool attached)
        {
            auto& m = app.settings.misc;
            DisabledWhenDetached dis(attached);
            ImGui::Checkbox("Overheat control", &m.overheat_control);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Permite seguir disparando cuando la torre se recalienta.");
            ImGui::PushItemWidth(300.f);
            ImGui::SliderFloat("Overheat duration", &m.overheat_duration, 0.1f, 10.f);
            ImGui::PopItemWidth();
        }

        // -------------------------------------------------------------------
        // Pestaña: Friends (lista editable)
        // -------------------------------------------------------------------
        void tab_friends(App& app, bool /*attached*/)
        {
            auto& friends = app.settings.friends;
            ImGui::PushItemFlag(ImGuiTreeNodeFlags_DefaultOpen, true);
            if (ImGui::TreeNode("Friends list"))
            {
                static char new_name[64] = "";
                ImGui::PushItemWidth(200.f);
                ImGui::InputText("##NewFriend", new_name, sizeof(new_name));
                ImGui::PopItemWidth();
                ImGui::SameLine();
                if (ImGui::Button("Add") && new_name[0])
                {
                    friends.push_back(new_name);
                    new_name[0] = '\0';
                    app.settings.save();
                }
                ImGui::BeginChild("##friends_list", ImVec2(0, 300), true);
                for (int i = 0; i < (int)friends.size(); )
                {
                    ImGui::TextUnformatted(friends[i].c_str());
                    ImGui::SameLine();
                    if (ImGui::SmallButton("X##f"))
                    {
                        friends.erase(friends.begin() + i);
                        app.settings.save();
                        continue; // no ++i: la lista se desplazó
                    }
                    ++i;
                }
                ImGui::EndChild();
                ImGui::TreePop();
            }
            ImGui::PopItemFlag();
        }

        // -------------------------------------------------------------------
        // Pestaña: Blacklist (lista editable)
        // -------------------------------------------------------------------
        void tab_blacklist(App& app, bool /*attached*/)
        {
            auto& bl = app.settings.blacklist;
            ImGui::Checkbox("Blacklist##BL", &app.settings.blacklist_enabled);
            ImGui::SameLine();
            ImGui::Checkbox("Warn about blacklisted players", &app.settings.blacklist_warn);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Avisa cuando un jugador de la blacklist está en pantalla.");

            ImGui::Separator();
            static char new_name[64] = "";
            ImGui::PushItemWidth(200.f);
            ImGui::InputText("##NewBlack", new_name, sizeof(new_name));
            ImGui::PopItemWidth();
            ImGui::SameLine();
            if (ImGui::Button("Add##BL") && new_name[0])
            {
                bl.push_back(new_name);
                new_name[0] = '\0';
                app.settings.save();
            }
            ImGui::BeginChild("##blacklist_list", ImVec2(0, 300), true);
            for (int i = 0; i < (int)bl.size(); )
            {
                ImGui::TextUnformatted(bl[i].c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("X##bl"))
                {
                    bl.erase(bl.begin() + i);
                    app.settings.save();
                    continue;
                }
                ++i;
            }
            ImGui::EndChild();
        }

        // -------------------------------------------------------------------
        // Pestaña: Settings (config de la app, modo, hotkey, bypass, config)
        // -------------------------------------------------------------------
        void tab_settings(App& app, bool /*attached*/)
        {
            auto& s = app.settings;

            // Contadores de capturas (reportados por el núcleo).
            if (app.shared.valid())
            {
                auto* st = app.shared.state();
                ImGui::Text("Capturas GDI detectadas: %lld", (long long)rd64(st->screenshots_seen));
                ImGui::SameLine(0, 14);
                ImGui::Text("Fotogramas DXGI sustituidos: %lld", (long long)rd64(st->dd_frames_swapped));
                ImGui::SameLine(0, 14);
                ImGui::Text("Sobrecarga hook: %.3f ms", st->hook_overhead_ms);
                if (rd(st->auto_disabled))
                {
                    ImGui::SameLine(0, 14);
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.5f, 0.3f, 1.f));
                    ImGui::TextUnformatted("(capa DXGI auto-desactivada)");
                    ImGui::PopStyleColor();
                }
            }

            ImGui::Separator();
            ImGui::Text("Rutas de bypass (estado real por ruta)");
            ImGui::TextColored(route_color(get_route(app, BypassRoute::Gdi)), "  GDI (BitBlt/StretchBlt/PrintWindow): %s",
                               route_label(get_route(app, BypassRoute::Gdi)));
            ImGui::TextColored(route_color(get_route(app, BypassRoute::DxgiDD)), "  DXGI Desktop Duplication: %s",
                               route_label(get_route(app, BypassRoute::DxgiDD)));
            ImGui::TextColored(route_color(get_route(app, BypassRoute::Wgc)), "  Windows Graphics Capture (parcial, no verificado): %s",
                               route_label(get_route(app, BypassRoute::Wgc)));
            ImGui::TextDisabled("  «activo» solo si el hook está puesto de verdad.");

            ImGui::Separator();
            ImGui::Text("Interruptores de bypass");
            if (ImGui::Checkbox("Bypass GDI", &s.toggle_gdi) && app.shared.valid())
                wr(app.shared.state()->sw_gdi_enabled, s.toggle_gdi ? 1 : 0);
            if (ImGui::Checkbox("Bypass DXGI DD", &s.toggle_dxgi) && app.shared.valid())
                wr(app.shared.state()->sw_dxgi_enabled, s.toggle_dxgi ? 1 : 0);
            if (ImGui::Checkbox("Bypass WGC (parcial)", &s.toggle_wgc) && app.shared.valid())
                wr(app.shared.state()->sw_wgc_enabled, s.toggle_wgc ? 1 : 0);

            ImGui::Separator();
            ImGui::Text("Modo de operación");
            const char* modes[] = { "inject (manual mapping, por defecto)", "external (RPM/WPM, bypass parcial)" };
            int mode_idx = (app.run_mode() == RunMode::External) ? 1 : 0;
            ImGui::PushItemWidth(300.f);
            if (ImGui::Combo("##Mode", &mode_idx, modes, 2))
                app.set_run_mode(mode_idx == 1 ? RunMode::External : RunMode::Inject);
            ImGui::PopItemWidth();
            if (app.attach_state() != AttachState::Detached)
                ImGui::TextDisabled("(el cambio de modo aplica al desenlazar)");

            ImGui::Separator();
            ImGui::Text("Tecla de apertura del menú");
            ImGui::Text("Tecla actual: %s", vk_label(s.hotkey_vk));
            if (app.hotkey_using_fallback())
                ImGui::TextDisabled("(RegisterHotKey ocupado; se usa hook de bajo nivel)");
            if (!app.hotkey_error().empty())
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.6f, 0.3f, 1.f));
                ImGui::TextWrapped("%s", app.hotkey_error().c_str());
                ImGui::PopStyleColor();
            }
            {
                int cur = vk_index(s.hotkey_vk);
                if (cur < 0) cur = 0;
                ImGui::PushItemWidth(200.f);
                if (ImGui::BeginCombo("##Hotkey", vk_label(s.hotkey_vk)))
                {
                    for (int i = 0; i < (int)(sizeof(k_vk_list) / sizeof(k_vk_list[0])); ++i)
                    {
                        const bool sel = (i == cur);
                        if (ImGui::Selectable(k_vk_list[i].label, sel))
                        {
                            if (!app.apply_hotkey(k_vk_list[i].vk))
                                ImGui::OpenPopup("##hotkey_fail");
                        }
                        if (sel) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();
            }

            ImGui::Separator();
            ImGui::Checkbox("Streamer mode", &s.streamer_mode);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Nombres falsos en ESP y censura en la lista de espectadores. Independiente del bypass.");
            ImGui::SameLine();
            ImGui::Checkbox("Disable watermark", &s.disable_watermark);

            ImGui::Separator();
            ImGui::Text("Nivel de log");
            const char* levels[] = { "trace", "debug", "info", "warn", "error", "off" };
            int lvl = 2;
            { const std::string l = s.log_level; for (int i = 0; i < 6; ++i) if (l == levels[i]) { lvl = i; break; } }
            ImGui::PushItemWidth(200.f);
            if (ImGui::Combo("##LogLevel", &lvl, levels, 6))
                s.log_level = levels[lvl];
            ImGui::PopItemWidth();

            ImGui::Separator();
            if (ImGui::Button("Guardar configuración"))
            {
                std::string err;
                s.save(&err);
                if (!err.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.6f, 0.3f, 1.f));
                    ImGui::TextWrapped("%s", err.c_str());
                    ImGui::PopStyleColor();
                }
                else
                    ImGui::TextDisabled("Configuración guardada.");
            }
            ImGui::SameLine();
            if (ImGui::Button("Salir"))
                app.request_quit();

            ImGui::Separator();
            ImGui::TextDisabled("Spankerfield external · offsets NewOffsetsBF4 (sin verificar contra el juego)");
        }
    } // namespace

    // -----------------------------------------------------------------------
    // init_style — paleta y estilo originales (gui.cpp dx_init), sin rediseño.
    // -----------------------------------------------------------------------
    void init_style()
    {
        ImGuiStyle& style = ImGui::GetStyle();

        style.WindowPadding = ImVec2(8.f, 8.f);
        style.PopupRounding = 0.f;
        style.FramePadding = ImVec2(4.f, 3.f);
        style.ItemSpacing = ImVec2(6.5f, 4.5f);
        style.ItemInnerSpacing = ImVec2(5.5f, 5.5f);
        style.TouchExtraPadding = ImVec2(0.f, 0.f);
        style.IndentSpacing = 20.f;
        style.ScrollbarSize = 10.f;
        style.GrabMinSize = 6.f;

        style.WindowRounding = 0.f;
        style.ChildRounding = 0.f;
        style.FrameRounding = 0.f;
        style.PopupRounding = 0.f;
        style.ScrollbarRounding = 0.f;
        style.GrabRounding = 0.f;
        style.TabRounding = 0.f;

        style.WindowBorderSize = 1.f;
        style.ChildBorderSize = 0.f;
        style.PopupBorderSize = 1.f;
        style.FrameBorderSize = 1.f;
        style.TabBorderSize = 0.f;

        style.WindowTitleAlign = ImVec2(0.5f, 0.5f);
        style.ButtonTextAlign = ImVec2(0.5f, 0.5f);

        ImVec4& c = style.Colors[ImGuiCol_WindowBg];
        const ImVec4 greenHighlight(0.22f, 0.69f, 0.2f, 1.00f);
        const ImVec4 darkBg(0.10f, 0.10f, 0.10f, 0.95f);
        const ImVec4 mediumBg(0.14f, 0.14f, 0.14f, 0.95f);
        const ImVec4 deepBlueCheck(0.10f, 0.50f, 1.00f, 1.00f);

        style.Colors[ImGuiCol_WindowBg] = darkBg;
        style.Colors[ImGuiCol_ChildBg] = ImVec4(0.12f, 0.12f, 0.12f, 0.00f);
        style.Colors[ImGuiCol_PopupBg] = ImVec4(0.08f, 0.08f, 0.08f, 0.95f);
        style.Colors[ImGuiCol_Border] = ImVec4(0.30f, 0.30f, 0.30f, 0.50f);
        style.Colors[ImGuiCol_BorderShadow] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);

        style.Colors[ImGuiCol_Text] = ImVec4(0.90f, 0.90f, 0.90f, 1.00f);
        style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.50f, 0.50f, 1.00f);
        style.Colors[ImGuiCol_TextSelectedBg] = ImVec4(0.20f, 0.40f, 0.70f, 0.35f);

        style.Colors[ImGuiCol_FrameBg] = ImVec4(0.18f, 0.18f, 0.18f, 1.00f);
        style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.22f, 0.22f, 0.22f, 1.00f);
        style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.24f, 0.24f, 0.24f, 1.00f);

        style.Colors[ImGuiCol_Tab] = mediumBg;
        style.Colors[ImGuiCol_TabHovered] = ImVec4(0.22f, 0.22f, 0.22f, 0.95f);
        style.Colors[ImGuiCol_TabActive] = greenHighlight;
        style.Colors[ImGuiCol_TabUnfocused] = mediumBg;
        style.Colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.18f, 0.18f, 0.18f, 0.95f);

        style.Colors[ImGuiCol_CheckMark] = deepBlueCheck;

        style.Colors[ImGuiCol_TitleBg] = ImVec4(0.08f, 0.08f, 0.08f, 0.95f);
        style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.12f, 0.12f, 0.12f, 0.95f);
        style.Colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.08f, 0.08f, 0.08f, 0.90f);

        style.Colors[ImGuiCol_Button] = ImVec4(0.18f, 0.18f, 0.18f, 1.00f);
        style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.22f, 0.22f, 1.00f);
        style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);

        style.Colors[ImGuiCol_Header] = ImVec4(0.18f, 0.18f, 0.18f, 1.00f);
        style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.22f, 0.22f, 0.22f, 1.00f);
        style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
        style.Colors[ImGuiCol_Separator] = ImVec4(0.30f, 0.30f, 0.30f, 0.50f);
        style.Colors[ImGuiCol_SeparatorHovered] = ImVec4(0.40f, 0.40f, 0.40f, 0.50f);
        style.Colors[ImGuiCol_SeparatorActive] = ImVec4(0.45f, 0.45f, 0.45f, 0.50f);
        style.Colors[ImGuiCol_ResizeGrip] = ImVec4(0.20f, 0.20f, 0.20f, 0.25f);
        style.Colors[ImGuiCol_ResizeGripHovered] = ImVec4(0.20f, 0.20f, 0.20f, 0.50f);
        style.Colors[ImGuiCol_ResizeGripActive] = ImVec4(0.20f, 0.20f, 0.20f, 0.70f);
        style.Colors[ImGuiCol_PlotLines] = ImVec4(0.50f, 0.50f, 0.50f, 1.00f);
        style.Colors[ImGuiCol_PlotLinesHovered] = ImVec4(0.90f, 0.40f, 0.35f, 1.00f);
        style.Colors[ImGuiCol_PlotHistogram] = ImVec4(0.80f, 0.60f, 0.00f, 1.00f);
        style.Colors[ImGuiCol_PlotHistogramHovered] = ImVec4(0.90f, 0.55f, 0.00f, 1.00f);
        style.Colors[ImGuiCol_DragDropTarget] = ImVec4(0.90f, 0.90f, 0.00f, 0.90f);
        style.Colors[ImGuiCol_NavHighlight] = ImVec4(0.20f, 0.40f, 0.70f, 1.00f);
        style.Colors[ImGuiCol_NavWindowingHighlight] = ImVec4(0.90f, 0.90f, 0.90f, 0.70f);
        style.Colors[ImGuiCol_NavWindowingDimBg] = ImVec4(0.20f, 0.20f, 0.20f, 0.20f);
        style.Colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.20f, 0.20f, 0.20f, 0.35f);

        style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
        style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.28f, 0.28f, 0.28f, 1.00f);
        style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.15f, 0.15f, 0.15f, 1.00f);
        style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
        style.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.28f, 0.28f, 0.28f, 1.00f);
        style.Colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.30f, 0.30f, 0.30f, 1.00f);
    }

    // -----------------------------------------------------------------------
    // draw — ventana raíz + barra de pestañas + barra inferior.
    // -----------------------------------------------------------------------
    void draw(App& app)
    {
        const ImVec2 ds = ImGui::GetIO().DisplaySize;
        const float footer_h = 26.f;
        const bool attached = (app.attach_state() == AttachState::Attached);

        ImGui::SetNextWindowPos(ImVec2(0.f, 0.f));
        ImGui::SetNextWindowSize(ImVec2(ds.x, ds.y - footer_h));
        if (ImGui::Begin("Spankerfield", nullptr,
                ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove))
        {
            draw_header(app);

            ImGui::BeginTabBar("TabBar");

            if (ImGui::BeginTabItem("Aimbot"))          { tab_aimbot(app, attached);     ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Weapons"))         { tab_weapons(app, attached);    ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Visuals"))         { tab_visuals(app, attached);    ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Radar"))           { tab_radar(app, attached);      ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Spectator list"))  { tab_spectator(app, attached);  ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Infantry alert"))  { tab_infantry(app, attached);   ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Misc"))            { tab_misc(app, attached);       ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Friends"))         { tab_friends(app, attached);    ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Blacklist"))       { tab_blacklist(app, attached);  ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Settings"))        { tab_settings(app, attached);   ImGui::EndTabItem(); }

            ImGui::EndTabBar();
        }
        ImGui::End();

        draw_footer(app);
    }
} // namespace sf::exe::ui