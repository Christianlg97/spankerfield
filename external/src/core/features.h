// features.h — Lectura de estado de juego -> snapshot compartido.
//
// El lector NO conoce ImGui (separación estricta). La UI solo consume el
// snapshot de la memoria compartida. Todas las cadenas de punteros son
// HIPÓTESIS no verificadas (ver offsets_map.h y game_structs.h): cada
// desreferencia se valida (rango, plausibilidad) y si algo falla el snapshot
// se deja en defaults tipados — nunca lectura a ciegas ni valores inventados.
#pragma once

#include "../shared/protocol.h"

namespace sf::core::features
{
    // Rellena el snapshot de la memoria compartida. Llamado por el hilo de
    // trabajo del núcleo a ~30 Hz (sin busy-wait). Idempotente y barato.
    void update_snapshot(SharedState* shared);

    // ¿La cadena de jugador ha sido verificada alguna vez en esta sesión?
    bool player_chain_available();
}