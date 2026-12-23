// features.cpp — Implementación del lector de snapshot (modo inject).
#include "features.h"
#include "game_structs.h"
#include "core_log.h"
#include "../shared/offsets_map.h"
#include "bf4_offsets_generated.h"

#include <atomic>
#include <cmath>

namespace sf::core::features
{
    namespace
    {
        std::atomic<bool> g_chain_ok{false};
        ULONGLONG g_chain_retry_qpc = 0;
        ULONGLONG g_qpc_freq = 0;

        ULONGLONG qpc()
        {
            if (!g_qpc_freq)
            {
                LARGE_INTEGER f;
                QueryPerformanceFrequency(&f);
                g_qpc_freq = f.QuadPart;
            }
            LARGE_INTEGER li;
            QueryPerformanceCounter(&li);
            return li.QuadPart;
        }

        // Lectura segura con SEH (el núcleo está dentro del proceso).
        template <typename T>
        bool safe_read(uint64_t addr, T& out)
        {
            __try
            {
                out = *reinterpret_cast<T*>(addr);
                return true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return false;
            }
        }

        bool plausible(uint64_t p) { return game::plausible_pointer(p); }

        // World-to-screen con el ViewProjection (hipótesis: RenderView en
        // GameRenderer+0x60; ViewProjection en +0x420 == OFFSET_VIEWPROJ).
        bool world_to_screen(const float pos[3], const game::Matrix& vp,
                             uint32_t screen_w, uint32_t screen_h,
                             float out[2])
        {
            // clip = vp * (x, y, z, 1)
            float clip[4];
            for (int r = 0; r < 4; ++r)
            {
                clip[r] = vp.m[r][0] * pos[0] + vp.m[r][1] * pos[1] +
                          vp.m[r][2] * pos[2] + vp.m[r][3];
            }
            if (std::fabs(clip[3]) < 1e-6f)
                return false;
            const float ndc_x = clip[0] / clip[3];
            const float ndc_y = clip[1] / clip[3];
            if (ndc_x < -1.5f || ndc_x > 1.5f || ndc_y < -1.5f || ndc_y > 1.5f)
                return false;
            out[0] = (ndc_x * 0.5f + 0.5f) * screen_w;
            out[1] = (0.5f - ndc_y * 0.5f) * screen_h;
            return true;
        }

        void update_players(SharedState* shared)
        {
            // Cadena (hipótesis no verificada):
            //   ctx = *(OFFSET_CLIENTGAMECONTEXT)
            //   players = ctx + OFFSET_PLAYERS_ARRAY (0x548)  -> array de punteros
            // Cada paso se valida; ante el menor fallo, defaults + reintento
            // con backoff (no busy-wait).
            const ULONGLONG now = qpc();
            if (!g_chain_ok.load() && now - g_chain_retry_qpc < g_qpc_freq * 5)
                return; // reintento cada 5 s
            g_chain_retry_qpc = now;

            uint64_t ctx = 0;
            if (!safe_read(reinterpret_cast<uint64_t>(bf4_offsets::OFF_OFFSET_CLIENTGAMECONTEXT), ctx) ||
                !plausible(ctx))
            {
                if (g_chain_ok.exchange(false))
                    CORE_LOG_WARN("[features] cadena de juego inválida; snapshot en defaults");
                return;
            }

            // Array de jugadores en ctx+0x548 (hipótesis).
            const uint64_t players_addr = ctx + bf4_offsets::OFF_OFFSET_PLAYERS_ARRAY;
            uint64_t players_ptr = 0;
            uint32_t player_count = 0;
            if (!safe_read(players_addr, players_ptr) || !plausible(players_ptr))
                return;
            // El recuento real lo da el juego; usamos un límite conservador.
            // Hipótesis: el array está precedido por un count en +0x540? No:
            // 0x540 es LOCALPLAYER. Se usan MAX_PLAYERS como tope y se valida
            // cada puntero individualmente.
            player_count = 0;

            game::Matrix vp{};
            uint32_t screen_w = 0, screen_h = 0;
            {
                auto game_renderer = *reinterpret_cast<game::GameRenderer* const*>(
                    reinterpret_cast<uint64_t>(bf4_offsets::OFF_OFFSET_GAMERENDERER));
                if (game_renderer && plausible(reinterpret_cast<uint64_t>(game_renderer)) &&
                    game_renderer->m_pRenderView &&
                    plausible(reinterpret_cast<uint64_t>(game_renderer->m_pRenderView)))
                {
                    auto* rv = reinterpret_cast<game::RenderView*>(game_renderer->m_pRenderView);
                    vp = rv->m_ViewProjection;
                }
                auto renderer = *reinterpret_cast<game::DxRenderer* const*>(
                    reinterpret_cast<uint64_t>(bf4_offsets::OFF_OFFSET_DXRENDERER));
                if (renderer && plausible(reinterpret_cast<uint64_t>(renderer)) && renderer->m_pScreen)
                {
                    auto* screen = reinterpret_cast<game::Screen*>(renderer->m_pScreen);
                    if (plausible(reinterpret_cast<uint64_t>(screen)))
                    {
                        screen_w = screen->m_Width;
                        screen_h = screen->m_Height;
                    }
                }
            }
            const bool vp_ok = vp.m[0][0] != 0.f || vp.m[1][1] != 0.f;

            uint32_t written = 0;
            for (uint32_t i = 0; i < MAX_PLAYERS && written < MAX_PLAYERS; ++i)
            {
                uint64_t player = 0;
                if (!safe_read(players_ptr + i * 8, player) || !plausible(player))
                    continue;

                PlayerSnapshot& ps = shared->players[written];
                ps = PlayerSnapshot{}; // defaults tipados

                // soldier = player + OFFSET_SOLDIER (0x14D0) — hipótesis.
                uint64_t soldier = 0;
                if (!safe_read(player + bf4_offsets::OFF_OFFSET_SOLDIER, soldier) || !plausible(soldier))
                    continue;

                // position = soldier + OFFSET_POSITION (0x30) — hipótesis.
                float px = 0, py = 0, pz = 0;
                if (!safe_read(soldier + bf4_offsets::OFF_OFFSET_POSITION, px) ||
                    !safe_read(soldier + bf4_offsets::OFF_OFFSET_POSITION + 4, py) ||
                    !safe_read(soldier + bf4_offsets::OFF_OFFSET_POSITION + 8, pz))
                    continue;
                // Plausibilidad de coordenadas de mundo BF4.
                if (std::fabs(px) > 100000.f || std::fabs(py) > 100000.f || std::fabs(pz) > 100000.f)
                    continue;
                ps.pos[0] = px; ps.pos[1] = py; ps.pos[2] = pz;
                ps.head[0] = px; ps.head[1] = py + 0.6f; ps.head[2] = pz; // altura hipótesis

                // teamId = soldier + OFFSET_TEAMID (0x13CC) — hipótesis.
                int32_t team = -1;
                if (safe_read(soldier + bf4_offsets::OFF_OFFSET_TEAMID, team) &&
                    team >= 0 && team < 16)
                    ps.teamId = team;

                // Nombre: cadena en player (hipótesis: puntero a nombre en
                // player+0x30? NO VERIFICADO). Se deja vacío hasta verificar;
                // la UI muestra placeholder.
                // (Sin lectura a ciegas.)

                // World-to-screen.
                if (vp_ok && screen_w && screen_h)
                {
                    float scr[2];
                    if (world_to_screen(ps.pos, vp, screen_w, screen_h, scr))
                    {
                        ps.onScreen = true;
                        ps.screenX = scr[0];
                        ps.screenY = scr[1];
                        ps.boxW = static_cast<float>(screen_h) * 0.06f; // estimación
                        ps.boxH = ps.boxW * 2.2f;
                    }
                }

                ps.valid = true;
                ++written;
            }

            shared->player_count = static_cast<LONG>(written);
            if (!g_chain_ok.exchange(written > 0))
            {
                if (written > 0)
                    CORE_LOG_INFO("[features] cadena de jugador operativa: %u jugadores", written);
            }
        }

        void update_camera(SharedState* shared)
        {
            // Cámara: localPlayer = ctx + OFFSET_LOCALPLAYER (0x540), posición
            // en soldier+POSITION. Misma disciplina de validación.
            uint64_t ctx = 0;
            if (!safe_read(reinterpret_cast<uint64_t>(bf4_offsets::OFF_OFFSET_CLIENTGAMECONTEXT), ctx) ||
                !plausible(ctx))
                return;
            uint64_t local = 0;
            if (!safe_read(ctx + bf4_offsets::OFF_OFFSET_LOCALPLAYER, local) || !plausible(local))
                return;
            uint64_t soldier = 0;
            if (!safe_read(local + bf4_offsets::OFF_OFFSET_SOLDIER, soldier) || !plausible(soldier))
                return;
            float px = 0, py = 0, pz = 0;
            if (!safe_read(soldier + bf4_offsets::OFF_OFFSET_POSITION, px) ||
                !safe_read(soldier + bf4_offsets::OFF_OFFSET_POSITION + 4, py) ||
                !safe_read(soldier + bf4_offsets::OFF_OFFSET_POSITION + 8, pz))
                return;
            if (std::fabs(px) > 100000.f || std::fabs(py) > 100000.f || std::fabs(pz) > 100000.f)
                return;
            shared->camera.pos[0] = px;
            shared->camera.pos[1] = py;
            shared->camera.pos[2] = pz;
            shared->camera.valid = true;
        }
    }

    void update_snapshot(SharedState* shared)
    {
        if (!shared)
            return;
        __try
        {
            update_players(shared);
            update_camera(shared);
            shared->snapshot_tick = qpc();
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            // Nunca propagar: snapshot en defaults.
            shared->player_count = 0;
        }
    }

    bool player_chain_available() { return g_chain_ok.load(); }
}