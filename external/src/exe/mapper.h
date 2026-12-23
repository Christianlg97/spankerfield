// mapper.h — Manual mapper remoto determinista.
//
// Mapea SpankerfieldCore.dll dentro de bf4.exe SIN LoadLibrary (sin entrada
// en la lista de módulos del proceso): secciones, relocalizaciones, imports,
// TLS estático, registro de directorio de excepciones, CFG
// (SetProcessValidCallTargets si el juego tiene CFG activo), cabeceras PE
// borradas tras relocalizar, CRT inicializado con _CRT_INIT antes de
// SF_MapEntry. Desmapeo reversible: SF_MapShutdown + drenaje + MEM_RELEASE.
#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <atomic>

namespace sf::exe
{
    struct MapResult
    {
        bool ok = false;
        void* remote_base = nullptr;
        uint32_t pid = 0;
        std::wstring error;
        bool cfg_registered = false;
        bool exceptions_registered = false;
    };

    class ManualMapper
    {
    public:
        ManualMapper() = default;
        ~ManualMapper() { unmap(); }
        ManualMapper(const ManualMapper&) = delete;
        ManualMapper& operator=(const ManualMapper&) = delete;

        // Mapea dll_path en el proceso pid. Idempotente por instancia:
        // mapear dos veces sin desmapear no duplica nada.
        MapResult map(uint32_t pid, const std::wstring& dll_path);

        // Cierre ordenado: llama SF_MapShutdown, espera drenaje, desmapea.
        void unmap();

        bool is_mapped() const { return m_result.ok; }
        const MapResult& result() const { return m_result; }

    private:
        struct RemoteModule
        {
            void* base = nullptr;
            size_t image_size = 0;
            std::vector<void*> allocations; // regiones auxiliares a liberar
            bool thread_created = false;
            HANDLE thread = nullptr;
        };

        bool resolve_imports_remote();
        bool setup_tls_remote();
        bool register_exceptions_remote();
        bool register_cfg_remote();
        bool erase_headers();

        RemoteModule m_mod;
        MapResult m_result;
        uint32_t m_pid = 0;
        void* m_shutdown_fn = nullptr; // dirección de SF_MapShutdown (cabeceras borradas después)
        HANDLE m_process = nullptr;
        std::wstring m_dll_path;
        std::atomic<bool> m_mapped{false};
    };
} // namespace sf::exe