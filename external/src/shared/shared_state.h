// shared_state.h — Gestor RAII de la memoria compartida EXE<->núcleo.
#pragma once

#include "protocol.h"
#include <windows.h>
#include <string>

namespace sf
{
    // Creador (EXE): crea la sección y el evento de awakening.
    // Apertor (núcleo inject): abre la sección existente; si el EXE no está,
    // el núcleo funciona en modo autónomo (estado Detached visible = falso).
    class SharedStateMap
    {
    public:
        SharedStateMap() = default;
        ~SharedStateMap() { close(); }
        SharedStateMap(const SharedStateMap&) = delete;
        SharedStateMap& operator=(const SharedStateMap&) = delete;

        // EXE: crea o abre la sección propia y la mapea.
        bool create_owner();

        // Núcleo: abre la sección creada por el EXE (con reintento breve).
        bool open_existing(std::wstring* err = nullptr);

        void close();

        SharedState* state() const { return m_state; }
        HANDLE wake_event() const { return m_wake; }
        bool valid() const { return m_state != nullptr; }

        // Señala al otro lado que hay trabajo pendiente (no busy-wait).
        void signal_wake() const;

    private:
        void* m_mapping = nullptr;
        SharedState* m_state = nullptr;
        HANDLE m_wake = nullptr;
    };
} // namespace sf