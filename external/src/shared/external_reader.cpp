#include "external_reader.h"
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace sf
{
    // -----------------------------------------------------------------------
    // Tabla de estado de verificación por nombre de offset (compartida por
    // ambas implementaciones; protegida con mutex, fuera de rutas calientes).
    // -----------------------------------------------------------------------
    namespace
    {
        std::mutex g_status_mutex;
        std::unordered_map<std::string, OffsetVerify> g_status;

        OffsetVerify get_status(const char* name)
        {
            std::lock_guard lk(g_status_mutex);
            auto it = g_status.find(name);
            return it == g_status.end() ? OffsetVerify::Unverified : it->second;
        }
        void set_status(const char* name, OffsetVerify st)
        {
            std::lock_guard lk(g_status_mutex);
            g_status[name] = st;
        }
    }

    // -----------------------------------------------------------------------
    // ExternalMemoryReader
    // -----------------------------------------------------------------------
    bool ExternalMemoryReader::read_raw(uint64_t addr, void* out, size_t n) const
    {
        if (!m_process || n == 0 || addr < 0x10000)
        {
            if (out && n) std::memset(out, 0, n);
            return false;
        }
        SIZE_T got = 0;
        const BOOL ok = ReadProcessMemory(m_process, reinterpret_cast<LPCVOID>(addr), out, n, &got);
        if (!ok || got != n)
        {
            if (out && n) std::memset(out, 0, n);
            return false;
        }
        return true;
    }

    bool ExternalMemoryReader::region_ok(uint64_t addr, size_t n) const
    {
        if (!m_process)
            return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQueryEx(m_process, reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)))
            return false;
        if (mbi.State != MEM_COMMIT)
            return false;
        if (!(mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                             PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            return false;
        // El rango completo debe caber en la región.
        const uint64_t region_start = reinterpret_cast<uint64_t>(mbi.BaseAddress);
        const uint64_t region_end = region_start + mbi.RegionSize;
        return addr >= region_start && (addr + n) <= region_end;
    }

    bool ExternalMemoryReader::attach(uint32_t pid, std::wstring* err)
    {
        if (m_process && m_pid == pid)
            return true; // idempotente

        detach();

        // Derechos mínimos suficientes: lectura/escritura de memoria +
        // consulta. Sin PROCESS_ALL_ACCESS.
        m_process = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_QUERY_INFORMATION,
                                FALSE, pid);
        if (!m_process)
        {
            if (err)
            {
                wchar_t buf[128];
                swprintf(buf, 128, L"OpenProcess(%u) falló: error %lu", pid, GetLastError());
                *err = buf;
            }
            return false;
        }
        m_pid = pid;
        return true;
    }

    void ExternalMemoryReader::detach()
    {
        if (m_process)
        {
            CloseHandle(m_process);
            m_process = nullptr;
        }
        m_pid = 0;
    }

    uint32_t ExternalMemoryReader::read_u32(uint64_t a, uint32_t def)
    {
        uint32_t v = def;
        if (read_raw(a, &v, sizeof(v))) return v;
        return def;
    }
    int32_t ExternalMemoryReader::read_i32(uint64_t a, int32_t def)
    {
        int32_t v = def;
        if (read_raw(a, &v, sizeof(v))) return v;
        return def;
    }
    float ExternalMemoryReader::read_f32(uint64_t a, float def)
    {
        float v = def;
        if (read_raw(a, &v, sizeof(v))) return v;
        return def;
    }
    uint64_t ExternalMemoryReader::read_u64(uint64_t a, uint64_t def)
    {
        uint64_t v = def;
        if (read_raw(a, &v, sizeof(v))) return v;
        return def;
    }
    double ExternalMemoryReader::read_f64(uint64_t a, double def)
    {
        double v = def;
        if (read_raw(a, &v, sizeof(v))) return v;
        return def;
    }
    void ExternalMemoryReader::read_bytes(uint64_t a, void* out, size_t n)
    {
        read_raw(a, out, n);
    }

    std::string ExternalMemoryReader::read_string(uint64_t a, size_t max_len)
    {
        if (!attached() || a == 0)
            return {};
        std::string s;
        s.reserve(max_len);
        char c = 0;
        for (size_t i = 0; i < max_len; ++i)
        {
            if (!read_raw(a + i, &c, 1))
                break;
            if (c == 0)
                break;
            s.push_back(c);
        }
        return s;
    }

    uint64_t ExternalMemoryReader::read_ptr_chain(uint64_t addr, std::initializer_list<int32_t> offsets)
    {
        uint64_t cur = addr;
        for (int32_t off : offsets)
        {
            cur = read_u64(cur + static_cast<uint64_t>(off));
            if (cur == 0)
                return 0;
        }
        return cur;
    }

    WriteResult ExternalMemoryReader::write_verified(uint64_t addr, uint64_t new_value, size_t size,
                                                     OffsetVerify* status_out)
    {
        WriteResult res;
        const auto fail = [&](bool reverted)
        {
            res.ok = false;
            res.reverted = reverted;
            res.new_status = OffsetVerify::Broken;
            if (status_out) *status_out = res.new_status;
            return res;
        };

        if (!m_process || size == 0 || size > 8)
            return fail(false);

        // 1) Verificación de rango contra la región.
        if (!region_ok(addr, size))
            return fail(false);

        // 2) Copia del valor original.
        uint8_t original[8] = {};
        if (!read_raw(addr, original, size))
            return fail(false);

        // 3) Escritura.
        SIZE_T wrote = 0;
        if (!WriteProcessMemory(m_process, reinterpret_cast<LPVOID>(addr), &new_value, size, &wrote)
            || wrote != size)
            return fail(false);

        // 4) Relectura de confirmación.
        uint8_t confirm[8] = {};
        const uint8_t expected[8] = {};
        (void)expected;
        uint8_t want[8] = {};
        memcpy(want, &new_value, size);
        if (!read_raw(addr, confirm, size) || memcmp(confirm, want, size) != 0)
        {
            // No confirmó: revertir.
            SIZE_T rw = 0;
            const bool rev = WriteProcessMemory(m_process, reinterpret_cast<LPVOID>(addr), original, size, &rw)
                && rw == size;
            return fail(rev);
        }

        res.ok = true;
        res.reverted = false;
        res.new_status = OffsetVerify::VerifiedWrite;
        if (status_out) *status_out = res.new_status;
        return res;
    }

    void ExternalMemoryReader::mark_broken(const char* name) { set_status(name, OffsetVerify::Broken); }
    OffsetVerify ExternalMemoryReader::offset_status(const char* name) const { return get_status(name); }
    void ExternalMemoryReader::set_offset_status(const char* name, OffsetVerify st) { set_status(name, st); }

    // -----------------------------------------------------------------------
    // InProcessMemoryReader (núcleo): SEH en lecturas/escrituras.
    // -----------------------------------------------------------------------
    namespace
    {
        // Helpers con __try/__except. Las lambdas no pueden llevar __try,
        // así que se usan funciones con estructura SEH clásica.
        bool seh_read(uint64_t addr, void* out, size_t n)
        {
            __try
            {
                memcpy(out, reinterpret_cast<void*>(addr), n);
                return true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                std::memset(out, 0, n);
                return false;
            }
        }
        bool seh_write(uint64_t addr, const void* src, size_t n)
        {
            __try
            {
                memcpy(reinterpret_cast<void*>(addr), src, n);
                return true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return false;
            }
        }
    }

    uint32_t InProcessMemoryReader::read_u32(uint64_t a, uint32_t def)
    {
        uint32_t v = def;
        if (!m_attached || !seh_read(a, &v, 4)) return def;
        return v;
    }
    int32_t InProcessMemoryReader::read_i32(uint64_t a, int32_t def)
    {
        int32_t v = def;
        if (!m_attached || !seh_read(a, &v, 4)) return def;
        return v;
    }
    float InProcessMemoryReader::read_f32(uint64_t a, float def)
    {
        float v = def;
        if (!m_attached || !seh_read(a, &v, 4)) return def;
        return v;
    }
    uint64_t InProcessMemoryReader::read_u64(uint64_t a, uint64_t def)
    {
        uint64_t v = def;
        if (!m_attached || !seh_read(a, &v, 8)) return def;
        return v;
    }
    double InProcessMemoryReader::read_f64(uint64_t a, double def)
    {
        double v = def;
        if (!m_attached || !seh_read(a, &v, 8)) return def;
        return v;
    }
    void InProcessMemoryReader::read_bytes(uint64_t a, void* out, size_t n)
    {
        seh_read(a, out, n);
    }
    std::string InProcessMemoryReader::read_string(uint64_t a, size_t max_len)
    {
        if (!m_attached || a == 0) return {};
        std::string s;
        s.reserve(max_len);
        for (size_t i = 0; i < max_len; ++i)
        {
            char c = 0;
            if (!seh_read(a + i, &c, 1) || c == 0) break;
            s.push_back(c);
        }
        return s;
    }
    uint64_t InProcessMemoryReader::read_ptr_chain(uint64_t addr, std::initializer_list<int32_t> offsets)
    {
        uint64_t cur = addr;
        for (int32_t off : offsets)
        {
            cur = read_u64(cur + static_cast<uint64_t>(off));
            if (cur == 0) return 0;
        }
        return cur;
    }
    WriteResult InProcessMemoryReader::write_verified(uint64_t addr, uint64_t new_value, size_t size,
                                                      OffsetVerify* status_out)
    {
        WriteResult res;
        const auto fail = [&](bool reverted)
        {
            res.ok = false; res.reverted = reverted; res.new_status = OffsetVerify::Broken;
            if (status_out) *status_out = res.new_status;
            return res;
        };
        if (!m_attached || size == 0 || size > 8) return fail(false);

        uint8_t original[8] = {};
        if (!seh_read(addr, original, size)) return fail(false);
        uint8_t want[8] = {};
        memcpy(want, &new_value, size);
        if (!seh_write(addr, want, size)) return fail(false);

        uint8_t confirm[8] = {};
        if (!seh_read(addr, confirm, size) || memcmp(confirm, want, size) != 0)
        {
            const bool rev = seh_write(addr, original, size);
            return fail(rev);
        }
        res.ok = true; res.new_status = OffsetVerify::VerifiedWrite;
        if (status_out) *status_out = res.new_status;
        return res;
    }
    void InProcessMemoryReader::mark_broken(const char* name) { set_status(name, OffsetVerify::Broken); }
    OffsetVerify InProcessMemoryReader::offset_status(const char* name) const { return get_status(name); }
    void InProcessMemoryReader::set_offset_status(const char* name, OffsetVerify st) { set_status(name, st); }
} // namespace sf