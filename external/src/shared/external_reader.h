// external_reader.h — Capa de memoria del juego.
//
// Dos implementaciones detrás de la misma interfaz:
//  * ExternalMemoryReader (EXE, modo external): ReadProcessMemory /
//    WriteProcessMemory / VirtualQueryEx sobre bf4.exe. Estado explícito
//    "no adjunto": sin handle, todas las lecturas devuelven los defaults
//    tipados (cero / vacío / false) sin que el consumidor distinga origen.
//  * InProcessMemoryReader (núcleo, modo inject): acceso directo al espacio
//    del propio proceso con protección SEH.
//
// Reglas de escritura (aplican a ambos):
//  * Verificación de rango contra la información de región.
//  * Copia del valor original, escritura, relectura de confirmación.
//  * Si la relectura no confirma: reversión y marca Broken (función rota).
#pragma once

#include "offsets_map.h"
#include <windows.h>
#include <cstdint>
#include <initializer_list>
#include <string>

namespace sf
{
    struct ReadResult
    {
        bool ok = false;
        // Defaults tipados cuando !ok: el consumidor usa valor() o el default.
    };

    struct WriteResult
    {
        bool ok = false;
        bool reverted = false;      // se restauró el valor original
        OffsetVerify new_status = OffsetVerify::Unverified;
    };

    class IMemoryReader
    {
    public:
        virtual ~IMemoryReader() = default;

        virtual bool attached() const = 0;

        // Lecturas tipadas. Si no hay adjunción o la lectura falla, devuelven
        // el valor por defecto tipado (0, false, cadena vacía) — contrato de
        // primera clase del estado "no adjunto".
        virtual uint32_t read_u32(uint64_t addr, uint32_t def = 0) = 0;
        virtual int32_t  read_i32(uint64_t addr, int32_t def = 0) = 0;
        virtual float    read_f32(uint64_t addr, float def = 0.f) = 0;
        virtual uint64_t read_u64(uint64_t addr, uint64_t def = 0) = 0;
        virtual double   read_f64(uint64_t addr, double def = 0.0) = 0;
        virtual void     read_bytes(uint64_t addr, void* out, size_t n) = 0; // out a cero si falla
        virtual std::string read_string(uint64_t addr, size_t max_len = 64) = 0;

        // Puntero a puntero: *(*addr + offset)
        virtual uint64_t read_ptr_chain(uint64_t base_addr, std::initializer_list<int32_t> offsets) = 0;

        // Escritura verificada con reversión. Solo para offsets con estado
        // VerifiedRead o superior; el consumidor aplica la política.
        virtual WriteResult write_verified(uint64_t addr, uint64_t new_value, size_t size,
                                           OffsetVerify* status_out = nullptr) = 0;

        // Marca un offset como verificado-roto (la UI deshabilita la función).
        virtual void mark_broken(const char* offset_name) = 0;
        virtual OffsetVerify offset_status(const char* offset_name) const = 0;
        virtual void set_offset_status(const char* offset_name, OffsetVerify st) = 0;
    };

    // -----------------------------------------------------------------------
    // Lector externo (EXE)
    // -----------------------------------------------------------------------
    class ExternalMemoryReader final : public IMemoryReader
    {
    public:
        ExternalMemoryReader() = default;
        ~ExternalMemoryReader() override { detach(); }

        // Adjunta al proceso bf4.exe vivo. Idempotente: adjuntar dos veces no
        // duplica handles. Devuelve false si el proceso no existe.
        bool attach(uint32_t pid, std::wstring* err = nullptr);
        void detach(); // cierra handle determinista; idempotente

        bool attached() const override { return m_process != nullptr; }

        uint32_t read_u32(uint64_t addr, uint32_t def = 0) override;
        int32_t  read_i32(uint64_t addr, int32_t def = 0) override;
        float    read_f32(uint64_t addr, float def = 0.f) override;
        uint64_t read_u64(uint64_t addr, uint64_t def = 0) override;
        double   read_f64(uint64_t addr, double def = 0.0) override;
        void     read_bytes(uint64_t addr, void* out, size_t n) override;
        std::string read_string(uint64_t addr, size_t max_len = 64) override;
        uint64_t read_ptr_chain(uint64_t base_addr, std::initializer_list<int32_t> offsets) override;
        WriteResult write_verified(uint64_t addr, uint64_t new_value, size_t size,
                                   OffsetVerify* status_out = nullptr) override;
        void mark_broken(const char* offset_name) override;
        OffsetVerify offset_status(const char* offset_name) const override;
        void set_offset_status(const char* offset_name, OffsetVerify st) override;

        // Comprobación de región (cacheada brevemente; sin busy-wait).
        bool region_ok(uint64_t addr, size_t n) const;

        uint32_t pid() const { return m_pid; }
        uint64_t module_base() const { return m_base; }
        void set_module_base(uint64_t b) { m_base = b; }

    private:
        bool read_raw(uint64_t addr, void* out, size_t n) const;

        HANDLE m_process = nullptr;
        uint32_t m_pid = 0;
        uint64_t m_base = 0; // base de bf4.exe (para direcciones absolutas del TXT)
    };

    // -----------------------------------------------------------------------
    // Lector in-process (núcleo inject): acceso directo con SEH.
    // -----------------------------------------------------------------------
    class InProcessMemoryReader final : public IMemoryReader
    {
    public:
        bool attach(uint64_t module_base) { m_base = module_base; m_attached = true; return true; }
        void detach() { m_attached = false; }
        bool attached() const override { return m_attached; }

        uint32_t read_u32(uint64_t addr, uint32_t def = 0) override;
        int32_t  read_i32(uint64_t addr, int32_t def = 0) override;
        float    read_f32(uint64_t addr, float def = 0.f) override;
        uint64_t read_u64(uint64_t addr, uint64_t def = 0) override;
        double   read_f64(uint64_t addr, double def = 0.0) override;
        void     read_bytes(uint64_t addr, void* out, size_t n) override;
        std::string read_string(uint64_t addr, size_t max_len = 64) override;
        uint64_t read_ptr_chain(uint64_t base_addr, std::initializer_list<int32_t> offsets) override;
        WriteResult write_verified(uint64_t addr, uint64_t new_value, size_t size,
                                   OffsetVerify* status_out = nullptr) override;
        void mark_broken(const char* offset_name) override;
        OffsetVerify offset_status(const char* offset_name) const override;
        void set_offset_status(const char* offset_name, OffsetVerify st) override;

    private:
        bool m_attached = false;
        uint64_t m_base = 0;
    };
} // namespace sf