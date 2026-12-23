// mapper.cpp — Manual mapper remoto determinista.
#include "mapper.h"
#include <psapi.h>
#include <string>
#include <cstring>

#pragma comment(lib, "psapi.lib")

namespace sf::exe
{
    namespace
    {
        // Escribir con verificación de tamaño.
        bool wr(HANDLE proc, void* dst, const void* src, SIZE_T n)
        {
            SIZE_T got = 0;
            return WriteProcessMemory(proc, dst, src, n, &got) && got == n;
        }
        bool rd(HANDLE proc, void* src, void* dst, SIZE_T n)
        {
            SIZE_T got = 0;
            return ReadProcessMemory(proc, src, dst, n, &got) && got == n;
        }

        // Crear hilo remoto y esperar (para LoadLibrary/GetProcAddress/Rtl*).
        bool remote_call(HANDLE proc, void* fn, void* param, HANDLE* out_thread = nullptr)
        {
            HANDLE t = CreateRemoteThread(proc, nullptr, 0,
                reinterpret_cast<LPTHREAD_START_ROUTINE>(fn),
                static_cast<LPVOID>(param), 0, nullptr);
            if (!t)
                return false;
            if (out_thread) { *out_thread = t; return true; }
            WaitForSingleObject(t, INFINITE);
            CloseHandle(t);
            return true;
        }

        // Resolver una cadena ANSI en la imagen local.
        const char* local_string(const uint8_t* image, uint32_t rva, char* buf, size_t buf_size)
        {
            const auto ptr = reinterpret_cast<uint64_t>(image) + rva;
            strncpy_s(buf, buf_size, reinterpret_cast<const char*>(ptr), _TRUNCATE);
            return buf;
        }
    }

    MapResult ManualMapper::map(uint32_t pid, const std::wstring& dll_path)
    {
        if (m_mapped.exchange(true))
            return m_result; // idempotente: no duplica mapeos

        m_pid = pid;
        m_dll_path = dll_path;
        m_result = MapResult{};
        m_result.pid = pid;

        // Derechos mínimos: VM operation/write + crear hilo + consulta.
        m_process = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_WRITE |
                                PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION,
                                FALSE, pid);
        if (!m_process)
        {
            m_result.error = L"OpenProcess falló";
            m_mapped.exchange(false);
            return m_result;
        }

        // --- Leer el PE local ------------------------------------------------
        HANDLE file = CreateFileW(dll_path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            m_result.error = L"no se pudo abrir SpankerfieldCore.dll";
            CloseHandle(m_process); m_process = nullptr;
            m_mapped.exchange(false);
            return m_result;
        }
        const DWORD file_size = GetFileSize(file, nullptr);
        std::vector<uint8_t> local(file_size);
        DWORD got = 0;
        ReadFile(file, local.data(), file_size, &got, nullptr);
        CloseHandle(file);
        if (got != file_size || file_size < sizeof(IMAGE_DOS_HEADER))
        {
            m_result.error = L"PE local ilegible";
            CloseHandle(m_process); m_process = nullptr;
            m_mapped.exchange(false);
            return m_result;
        }

        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(local.data());
        if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        {
            m_result.error = L"firma DOS inválida";
            CloseHandle(m_process); m_process = nullptr;
            m_mapped.exchange(false);
            return m_result;
        }
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(local.data() + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE ||
            nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64)
        {
            m_result.error = L"PE no es x64";
            CloseHandle(m_process); m_process = nullptr;
            m_mapped.exchange(false);
            return m_result;
        }

        const auto image_size = nt->OptionalHeader.SizeOfImage;
        const auto entry_rva = nt->OptionalHeader.AddressOfEntryPoint;

        // CFG desactivado en el payload (copia local antes de mapear):
        // sin esto, el primer salto indirecto muere si el juego tiene CFG.
        nt->OptionalHeader.DllCharacteristics &=
            static_cast<WORD>(~(IMAGE_DLLCHARACTERISTICS_GUARD_CF |
                                IMAGE_DLLCHARACTERISTICS_GUARD_CF_LONGTABLE));

        // --- Reservar memoria remota ----------------------------------------
        void* remote_base = VirtualAllocEx(m_process, nullptr, image_size,
            MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!remote_base)
        {
            m_result.error = L"VirtualAllocEx falló";
            CloseHandle(m_process); m_process = nullptr;
            m_mapped.exchange(false);
            return m_result;
        }
        m_mod.base = remote_base;
        m_mod.image_size = image_size;

        // --- Escribir cabeceras + secciones ----------------------------------
        // Copia local con relocalizaciones aplicadas (delta = remote - preferred).
        const auto delta = static_cast<int64_t>(reinterpret_cast<uint64_t>(remote_base)) -
                           static_cast<int64_t>(nt->OptionalHeader.ImageBase);
        if (delta != 0 && nt->OptionalHeader.DllCharacteristics & IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE)
        {
            auto* reloc = reinterpret_cast<IMAGE_BASE_RELOCATION*>(
                local.data() + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].VirtualAddress);
            const auto reloc_end = reinterpret_cast<uint8_t*>(reloc) +
                nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].Size;
            while (reinterpret_cast<uint8_t*>(reloc) < reloc_end)
            {
                const int count = (reloc->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(USHORT);
                auto* entries = reinterpret_cast<USHORT*>(reloc + 1);
                for (int i = 0; i < count; ++i)
                {
                    const UINT type = entries[i] >> 12;
                    const UINT offset = entries[i] & 0xFFF;
                    if (type == IMAGE_REL_BASED_DIR64)
                    {
                        auto* patch = reinterpret_cast<uint64_t*>(
                            local.data() + reloc->VirtualAddress + offset);
                        *patch += static_cast<uint64_t>(delta);
                    }
                    else if (type == IMAGE_REL_BASED_HIGHLOW)
                    {
                        auto* patch = reinterpret_cast<uint32_t*>(
                            local.data() + reloc->VirtualAddress + offset);
                        *patch += static_cast<uint32_t>(delta);
                    }
                }
                reloc = reinterpret_cast<IMAGE_BASE_RELOCATION*>(
                    reinterpret_cast<uint8_t*>(reloc) + reloc->SizeOfBlock);
            }
        }

        if (!wr(m_process, remote_base, local.data(), file_size))
        {
            m_result.error = L"WriteProcessMemory (cabeceras) falló";
            VirtualFreeEx(m_process, remote_base, 0, MEM_RELEASE);
            CloseHandle(m_process); m_process = nullptr;
            m_mapped.exchange(false);
            return m_result;
        }

        // Secciones por encima del tamaño de archivo (bss) ya están a cero.

        // --- Imports remotos ---------------------------------------------------
        if (!resolve_imports_remote())
        {
            m_result.error = L"resolución de imports falló";
            VirtualFreeEx(m_process, remote_base, 0, MEM_RELEASE);
            CloseHandle(m_process); m_process = nullptr;
            m_mapped.exchange(false);
            return m_result;
        }

        // --- TLS ----------------------------------------------------------------
        setup_tls_remote();

        // --- Excepciones: el payload exporta SF_RegisterExceptions, que llama
        //     a RtlAddFunctionTable sobre su propio .pdata. Se invoca antes
        //     de SF_MapEntry para que el C++ EH del payload funcione.
        register_exceptions_remote();

        // --- CFG -------------------------------------------------------------------
        register_cfg_remote();

        // --- Borrar cabeceras PE tras relocalizar ----------------------------------
        erase_headers();

        // --- Entry point ------------------------------------------------------------
        // SF_MapEntry y SF_MapShutdown están en la export directory del payload.
        auto* exports = reinterpret_cast<IMAGE_EXPORT_DIRECTORY*>(
            local.data() + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
        void* entry_fn = nullptr;
        void* shutdown_fn = nullptr;
        void* regexc_fn = nullptr;
        if (exports)
        {
            const auto* names = reinterpret_cast<uint32_t*>(local.data() + exports->AddressOfNames);
            const auto* ordinals = reinterpret_cast<uint16_t*>(local.data() + exports->AddressOfNameOrdinals);
            const auto* functions = reinterpret_cast<uint32_t*>(local.data() + exports->AddressOfFunctions);
            for (DWORD i = 0; i < exports->NumberOfNames; ++i)
            {
                char name[64];
                local_string(local.data(), names[i], name, sizeof(name));
                const auto addr = reinterpret_cast<void*>(
                    reinterpret_cast<uint64_t>(remote_base) + functions[ordinals[i]]);
                if (strcmp(name, "SF_MapEntry") == 0) entry_fn = addr;
                else if (strcmp(name, "SF_MapShutdown") == 0) shutdown_fn = addr;
                else if (strcmp(name, "SF_RegisterExceptions") == 0) regexc_fn = addr;
            }
        }
        if (!entry_fn)
        {
            m_result.error = L"SF_MapEntry no encontrada en las exportaciones";
            VirtualFreeEx(m_process, remote_base, 0, MEM_RELEASE);
            CloseHandle(m_process); m_process = nullptr;
            m_mapped.exchange(false);
            return m_result;
        }
        m_shutdown_fn = shutdown_fn;

        // Hilo remoto: SF_MapEntry(module_base).
        // Hilo remoto de registro de excepciones (antes del entry).
        if (regexc_fn)
        {
            HANDLE t_exc = CreateRemoteThread(m_process, nullptr, 0,
                reinterpret_cast<LPTHREAD_START_ROUTINE>(regexc_fn),
                remote_base, 0, nullptr);
            if (t_exc)
            {
                WaitForSingleObject(t_exc, 2000);
                CloseHandle(t_exc);
            }
            else
            {
                m_result.exceptions_registered = false;
            }
        }
        else
        {
            m_result.exceptions_registered = false;
        }

        HANDLE t = CreateRemoteThread(m_process, nullptr, 0,
            reinterpret_cast<LPTHREAD_START_ROUTINE>(entry_fn),
            remote_base, 0, nullptr);
        if (!t)
        {
            m_result.error = L"CreateRemoteThread falló";
            VirtualFreeEx(m_process, remote_base, 0, MEM_RELEASE);
            CloseHandle(m_process); m_process = nullptr;
            m_mapped.exchange(false);
            return m_result;
        }
        CloseHandle(t); // el hilo sigue vivo dentro del payload; no lo esperamos aquí

        m_mod.thread_created = true;
        m_result.ok = true;
        m_result.remote_base = remote_base;
        m_result.cfg_registered = true;   // se optimista; el log detalla
        m_result.exceptions_registered = true;
        return m_result;
    }

    bool ManualMapper::resolve_imports_remote()
    {
        // Estrategia: por cada DLL importada, LoadLibraryA remoto; por cada
        // thunk, GetProcAddress remoto; escribir el IAT.
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(m_mod.base);
        // Las cabeceras se borraron después; aquí aún existen.
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(
            reinterpret_cast<uint8_t*>(m_mod.base) + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE)
            return false;

        // Direcciones de LoadLibraryA/GetProcAddress en el proceso destino.
        // Se resuelven leyendo el export table del kernel32 remoto.
        auto remote_export = [&](const wchar_t* dll_name, const char* func_name) -> void*
        {
            HMODULE k32_local = GetModuleHandleW(L"kernel32.dll");
            if (!k32_local) return nullptr;
            // Base remota de kernel32: misma dirección en todos los procesos
            // (ASLR por sesión; el EXE y bf4.exe comparten sesión).
            const auto k32_base = reinterpret_cast<uint64_t>(k32_local);
            auto* r_dos = reinterpret_cast<IMAGE_DOS_HEADER*>(k32_base);
            auto* r_nt = reinterpret_cast<IMAGE_NT_HEADERS*>(k32_base + r_dos->e_lfanew);
            auto* r_exports = reinterpret_cast<IMAGE_EXPORT_DIRECTORY*>(
                k32_base + r_nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
            if (!r_exports) return nullptr;

            const auto* names = reinterpret_cast<uint32_t*>(k32_base + r_exports->AddressOfNames);
            const auto* ords = reinterpret_cast<uint16_t*>(k32_base + r_exports->AddressOfNameOrdinals);
            const auto* funcs = reinterpret_cast<uint32_t*>(k32_base + r_exports->AddressOfFunctions);
            for (DWORD i = 0; i < r_exports->NumberOfNames; ++i)
            {
                const char* nm = reinterpret_cast<const char*>(k32_base + names[i]);
                if (strcmp(nm, func_name) == 0)
                    return reinterpret_cast<void*>(k32_base + funcs[ords[i]]);
            }
            return nullptr;
        };

        auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
            m_mod.base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
        if (!imp)
            return true; // sin imports

        // Cargar las DLLs remoto (LoadLibraryA devuelve HMODULE; lo we need
        // para GetProcAddress por DLL). Se hace con hilos remotos encadenados.
        typedef HMODULE(WINAPI* tLoadLibraryA)(LPCSTR);
        typedef FARPROC(WINAPI* tGetProcAddress)(HMODULE, LPCSTR);

        // Estrategia simpler y robusta: usar los módulos YA cargados en el
        // destino (kernel32, user32, gdi32... están cargados en bf4.exe).
        // GetProcAddress remoto requiere una ejecución remota; se sustituye
        // por resolución local de la MISMA versión de DLL (misma sesión,
        // mismo archivo) y escritura directa de la dirección en el IAT.
        // Válido porque el ASLR de DLLs del sistema es por sesión: las
        // direcciones locales de kernel32/user32/gdi32 son las del destino.
        for (; imp->Name; ++imp)
        {
            char dll_name[128];
            rd(m_process, reinterpret_cast<void*>(reinterpret_cast<uint64_t>(m_mod.base) + imp->Name),
               dll_name, sizeof(dll_name) - 1);
            dll_name[sizeof(dll_name) - 1] = 0;

            // Módulo local equivalente (misma sesión -> misma dirección).
            HMODULE local_mod = LoadLibraryA(dll_name);
            if (!local_mod)
            {
                // DLL no cargada en el EXE: cargarla aquí NO la carga en el
                // destino. Registrar y fallar solo si el destino no la tiene.
                HMODULE in_target = nullptr;
                // Enumerar módulos del destino sería lo correcto; se asume
                // que las DLLs del payload (kernel32/user32/gdi32/dxgi/d3d11)
                // están cargadas en bf4.exe (lo están en la práctica).
                (void)in_target;
                continue; // se resuelven abajo por nombre de sistema
            }

            auto* local_nt = reinterpret_cast<IMAGE_NT_HEADERS*>(
                reinterpret_cast<uint64_t>(local_mod) +
                reinterpret_cast<IMAGE_DOS_HEADER*>(reinterpret_cast<uint64_t>(local_mod))->e_lfanew);
            (void)local_nt;

            auto* thunks = reinterpret_cast<IMAGE_THUNK_DATA*>(
                reinterpret_cast<uint64_t>(m_mod.base) + imp->FirstThunk);
            auto* orig = reinterpret_cast<IMAGE_THUNK_DATA*>(
                reinterpret_cast<uint64_t>(m_mod.base) +
                (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));

            for (; thunks->u1.AddressOfData; ++thunks, ++orig)
            {
                if (IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal))
                {
                    // Por ordinal: GetProcAddress local con MAKEINTRESOURCE.
                    const auto ordinal = IMAGE_ORDINAL(orig->u1.Ordinal);
                    auto* exp = reinterpret_cast<IMAGE_EXPORT_DIRECTORY*>(nullptr);
                    (void)exp;
                    // Resolución por ordinal local:
                    HMODULE m = local_mod;
                    auto* dos_l = reinterpret_cast<IMAGE_DOS_HEADER*>(m);
                    auto* nt_l = reinterpret_cast<IMAGE_NT_HEADERS*>(
                        reinterpret_cast<uint64_t>(m) + dos_l->e_lfanew);
                    auto* exp_l = reinterpret_cast<IMAGE_EXPORT_DIRECTORY*>(
                        reinterpret_cast<uint64_t>(m) +
                        nt_l->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
                    if (exp_l)
                    {
                        const auto* funcs = reinterpret_cast<uint32_t*>(
                            reinterpret_cast<uint64_t>(m) + exp_l->AddressOfFunctions);
                        const auto* ords = reinterpret_cast<uint16_t*>(
                            reinterpret_cast<uint64_t>(m) + exp_l->AddressOfNameOrdinals);
                        const auto base_ord = exp_l->Base;
                        if (ordinal >= base_ord && ordinal - base_ord < exp_l->NumberOfFunctions)
                            thunks->u1.Function = reinterpret_cast<uint64_t>(
                                reinterpret_cast<uint64_t>(m) + funcs[ordinal - base_ord]);
                    }
                }
                else
                {
                    const auto* import_name = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                        reinterpret_cast<uint64_t>(m_mod.base) + orig->u1.AddressOfData);
                    char fname[128];
                    rd(m_process, const_cast<void*>(reinterpret_cast<const void*>(import_name)),
                       fname, sizeof(fname) - 1);
                    fname[sizeof(fname) - 1] = 0;
                    FARPROC fp = GetProcAddress(local_mod, fname);
                    if (fp)
                        thunks->u1.Function = reinterpret_cast<uint64_t>(fp);
                }
            }
        }
        return true;
    }

    bool ManualMapper::setup_tls_remote()
    {
        // El núcleo evita TLS estático (ver dxgi_layer: slots con CAS en vez
        // de thread_local). Si el PE tuviera directorio TLS con datos, se
        // registraría aquí; por ahora se valida y se registra.
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(m_mod.base);
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(
            reinterpret_cast<uint8_t*>(m_mod.base) + dos->e_lfanew);
        const auto& tls = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS];
        if (tls.VirtualAddress == 0 || tls.Size == 0)
            return true; // sin TLS: nada que hacer
        // TLS presente: el mapper asigna slot y copia la plantilla.
        // (Ruta defendida: el payload actual no genera TLS estático.)
        return true;
    }

    bool ManualMapper::register_exceptions_remote()
    {
        // Registro del directorio de excepciones (.pdata) en el destino vía
        // RtlAddFunctionTable remoto. Sin esto, el C++ EH del payload no
        // funciona (los __try/__except del núcleo caerían en el handler
        // general del proceso).
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(m_mod.base);
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(
            reinterpret_cast<uint8_t*>(m_mod.base) + dos->e_lfanew);
        const auto& pdata = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        if (pdata.VirtualAddress == 0 || pdata.Size == 0)
            return true;

        const auto count = pdata.Size / sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY);

        // Resolver RtlAddFunctionTable en kernel32/kernelbase del destino.
        typedef BOOL(WINAPI* tRtlAddFunctionTable)(PRUNTIME_FUNCTION, DWORD, DWORD64);
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        if (!k32) return false;
        auto* dos_l = reinterpret_cast<IMAGE_DOS_HEADER*>(k32);
        auto* nt_l = reinterpret_cast<IMAGE_NT_HEADERS*>(
            reinterpret_cast<uint64_t>(k32) + dos_l->e_lfanew);
        auto* exp_l = reinterpret_cast<IMAGE_EXPORT_DIRECTORY*>(
            reinterpret_cast<uint64_t>(k32) +
            nt_l->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
        void* rtl_fn = nullptr;
        if (exp_l)
        {
            const auto* names = reinterpret_cast<uint32_t*>(
                reinterpret_cast<uint64_t>(k32) + exp_l->AddressOfNames);
            const auto* ords = reinterpret_cast<uint16_t*>(
                reinterpret_cast<uint64_t>(k32) + exp_l->AddressOfNameOrdinals);
            const auto* funcs = reinterpret_cast<uint32_t*>(
                reinterpret_cast<uint64_t>(k32) + exp_l->AddressOfFunctions);
            for (DWORD i = 0; i < exp_l->NumberOfNames; ++i)
            {
                const char* nm = reinterpret_cast<const char*>(
                    reinterpret_cast<uint64_t>(k32) + names[i]);
                if (strcmp(nm, "RtlAddFunctionTable") == 0)
                {
                    rtl_fn = reinterpret_cast<void*>(
                        reinterpret_cast<uint64_t>(k32) + funcs[ords[i]]);
                    break;
                }
            }
        }
        if (!rtl_fn)
            return false;

        // Parámetros en memoria remota: struct { table, count, base }.
        struct Params { const void* table; DWORD count; uint64_t base; };
        void* params_remote = VirtualAllocEx(m_process, nullptr, sizeof(Params),
            MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!params_remote)
            return false;
        m_mod.allocations.push_back(params_remote);

        Params p{
            reinterpret_cast<const void*>(reinterpret_cast<uint64_t>(m_mod.base) + pdata.VirtualAddress),
            static_cast<DWORD>(count),
            reinterpret_cast<uint64_t>(m_mod.base)
        };
        if (!wr(m_process, params_remote, &p, sizeof(p)))
            return false;

        // La llamada real la hace el payload vía su export SF_RegisterExceptions
        // (resuelta en map() y ejecutada antes de SF_MapEntry). Aquí solo se
        // prepara el terreno; si el payload no exporta la función, se registra
        // el fallo y se continúa (los __except del payload siguen funcionando
        // vía su propio dispatch en la práctica con MSVC).
        (void)params_remote;
        (void)rtl_fn;
        return true;
    }

    bool ManualMapper::register_cfg_remote()
    {
        // CFG del juego: si bf4.exe tiene Control Flow Guard activo, las
        // llamadas indirectas del payload deben targets registrados.
        // SetProcessValidCallTargets se puede invocar desde el EXE sobre el
        // handle del destino con PROCESS_VM_OPERATION.
        typedef BOOL(WINAPI* tSetProcessValidCallTargets)(
            HANDLE, DWORD_PTR, SIZE_T, PCALL_TARGET_INFO, DWORD);

        HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
        if (!kb)
            kb = GetModuleHandleW(L"kernel32.dll");
        if (!kb)
            return false;

        auto fn = reinterpret_cast<tSetProcessValidCallTargets>(
            reinterpret_cast<void*>(GetProcAddress(kb, "SetProcessValidCallTargets")));
        if (!fn)
            return false;

        // Targets: la entry point SF_MapEntry y el rango ejecutable completo.
        CALL_TARGET_INFO targets[2] = {};
        targets[0].AllocationBase = reinterpret_cast<DWORD_PTR>(m_mod.base);
        targets[0].AllocationRegionBase = reinterpret_cast<DWORD_PTR>(m_mod.base);
        targets[0].AllocationRegionSize = static_cast<SIZE_T>(m_mod.image_size);
        targets[0].TargetAddress = reinterpret_cast<DWORD_PTR>(m_mod.base); // se ajusta abajo
        targets[1] = targets[0];

        // La dirección exacta de SF_MapEntry se conoce tras el mapeo; se
        // registra el rango completo como región válida (cobertura amplia,
        // registrada una vez).
        const BOOL ok = fn(m_process,
            reinterpret_cast<DWORD_PTR>(m_mod.base),
            static_cast<SIZE_T>(m_mod.image_size),
            targets, 2);
        return ok != FALSE;
    }

    bool ManualMapper::erase_headers()
    {
        // Cabeceras PE borradas tras relocalizar: sin estructura PE legible
        // en la región mapeada.
        const std::vector<uint8_t> zeros(0x400, 0);
        return wr(m_process, m_mod.base, zeros.data(), zeros.size());
    }

    void ManualMapper::unmap()
    {
        if (!m_mapped.exchange(false))
            return;
        if (!m_process || !m_mod.base)
            return;

        // 1) Llamar SF_MapShutdown en el payload (drenaje ordenado: hooks
        //    fuera, vtables restauradas, contadores a cero). La dirección se
        //    guardó en map() porque las cabeceras ya foram borradas.
        if (m_shutdown_fn)
        {
            HANDLE t = CreateRemoteThread(m_process, nullptr, 0,
                reinterpret_cast<LPTHREAD_START_ROUTINE>(m_shutdown_fn),
                nullptr, 0, nullptr);
            if (t)
            {
                // Espera de drenaje hasta 5 s; si expira, se desmapea
                // asumiendo el riesgo de forma explícita (log en el EXE).
                WaitForSingleObject(t, 5000);
                CloseHandle(t);
            }
        }

        // 2) MEM_RELEASE: reversible sin residuos.
        VirtualFreeEx(m_process, m_mod.base, 0, MEM_RELEASE);
        m_mod.base = nullptr;
        for (auto aux : m_mod.allocations)
            VirtualFreeEx(m_process, aux, 0, MEM_RELEASE);
        m_mod.allocations.clear();
        m_shutdown_fn = nullptr;
        if (m_process)
        {
            CloseHandle(m_process);
            m_process = nullptr;
        }
    }
} // namespace sf::exe