// protocol.h — Contrato compartido entre Spankerfield.exe (UI/loader) y
// SpankerfieldCore.dll (núcleo inyectado en bf4.exe). Ambos lados ven este
// mismo header; no hay serialización intermedia: estado en memoria compartida.
#pragma once

#include <windows.h>
#include <cstdint>

namespace sf
{
    // -----------------------------------------------------------------------
    // Identidad de la memoria compartida
    // -----------------------------------------------------------------------
    inline constexpr uint32_t SHARED_MAGIC   = 0x53464B31; // 'SFK1'
    inline constexpr uint32_t SHARED_VERSION = 1;
    inline constexpr wchar_t* SHARED_MAP_NAME  = L"Local\\SpankerfieldShared_v1";
    inline constexpr wchar_t* SHARED_WAKE_NAME = L"Local\\SpankerfieldWake_v1";
    inline constexpr wchar_t* SINGLE_INSTANCE_NAME = L"Local\\SpankerfieldExe_v1";

    // -----------------------------------------------------------------------
    // Enumeraciones estables (valores numerados: nunca reordenar)
    // -----------------------------------------------------------------------
    enum class AttachState : uint32_t
    {
        Detached = 0,   // sin bf4.exe: valores por defecto, escrituras bloqueadas
        Attaching = 1,  // detección hecha, enlace en curso
        Attached = 2,   // capa de memoria viva
        Dying = 3,      // proceso muerto: drenando, desmapeando
    };

    enum class RunMode : uint32_t
    {
        Inject = 0,     // por defecto: loader + manual mapping del núcleo
        External = 1,   // RPM/WPM/VirtualQueryEx desde el EXE
    };

    enum class RouteStatus : uint32_t
    {
        NotInstalled = 0, // sin hook puesto (la UI nunca muestra "activo" aquí)
        Active = 1,       // hook verificado puesto
        Unsupported = 2,  // prólogo/índice no reconocidos; motivo en log
        Degraded = 3,     // funcionando con respaldo (p. ej. BitBlt)
        Disabled = 4,     // interruptor del usuario o auto-desactivación
    };

    enum class BypassRoute : uint32_t
    {
        Gdi = 0,    // BitBlt / StretchBlt / PrintWindow
        DxgiDD = 1, // DXGI Desktop Duplication (AcquireNextFrame)
        Wgc = 2,    // Windows Graphics Capture (cobertura parcial, no verificada)
    };

    // Códigos de degradación con identificador estable (README, tabla completa).
    enum class DegradationCode : uint32_t
    {
        None = 0,
        PrologueMismatch = 1,          // prólogo no reconocido -> capa no instalada
        IndexResolveFailed = 2,        // índice de vtable no verificable en compilación
        MinHookFailed = 3,             // MinHook falló -> se intenta vtable
        VtablePatchFailed = 4,         // vtable también falló -> caso no instalado
        DeviceUnavailable = 5,         // dispositivo capturador no obtenible -> BitBlt
        FormatMismatchClipped = 6,     // formato/tamaño distintos -> copia recortada
        ReentrantFrameOriginal = 7,    // reentrancia o mutex tomado -> fotograma original
        ThresholdAutoDisable = 8,      // >=5 fallos o >10% en 300 fotogramas -> apagado
        FramePacingOverload = 9,       // media móvil > 1,5 ms -> aviso en UI
        DeviceRemovedRebuild = 10,     // DEVICE_REMOVED/RESET -> reconstrucción
        DrainTimeout = 11,             // drenaje expiró -> desmapeo con riesgo explícito
        StubException = 12,            // excepción en stub -> fotograma original
        SharedOpenFailed = 13,         // texture compartida no abrible -> BitBlt fallback
    };

    inline constexpr uint32_t MAX_PLAYERS = 64;

    // -----------------------------------------------------------------------
    // Snapshot de jugador que consume la UI. La UI nunca toca memoria ni
    // offsets: solo lee este snapshot, relleno por el lector (externo) o por
    // el núcleo (inject) a través de la memoria compartida.
    // -----------------------------------------------------------------------
    struct PlayerSnapshot
    {
        bool    valid = false;
        char    name[32] = {};
        float   pos[3] = {};       // mundo
        float   head[3] = {};      // mundo (cabeza)
        float   health01 = 0.f;    // 0..1; -1 = desconocido
        int32_t teamId = -1;
        bool    isLocal = false;
        bool    onScreen = false;  // world-to-screen válido
        float   screenX = 0.f;
        float   screenY = 0.f;
        float   boxW = 0.f;
        float   boxH = 0.f;
    };
    static_assert(sizeof(PlayerSnapshot) <= 128, "PlayerSnapshot creció; revisar layout");

    struct CameraSnapshot
    {
        float pos[3] = {};
        float yaw = 0.f;
        float pitch = 0.f;
        bool  valid = false;
    };

    // -----------------------------------------------------------------------
    // Estado compartido (memoria compartida nombrada, mapeada en ambos lados)
    // Todos los campos volatile LONG/LONG64 para acceso atómico simple.
    // -----------------------------------------------------------------------
    struct SharedState
    {
        // Identidad
        uint32_t magic = SHARED_MAGIC;
        uint32_t version = SHARED_VERSION;
        volatile LONG  attach_state = static_cast<LONG>(AttachState::Detached);
        volatile LONG  run_mode = static_cast<LONG>(RunMode::Inject);

        // Rutas de bypass: la UI solo muestra Activo si el núcleo reporta Active.
        volatile LONG  route_gdi = static_cast<LONG>(RouteStatus::NotInstalled);
        volatile LONG  route_dxgi = static_cast<LONG>(RouteStatus::NotInstalled);
        volatile LONG  route_wgc = static_cast<LONG>(RouteStatus::NotInstalled);

        // Última degradación y contador
        volatile LONG  last_degradation = static_cast<LONG>(DegradationCode::None);
        volatile LONG64 degradation_total = 0;
        char           last_degradation_detail[128] = {};
        ULONGLONG      last_degradation_qpc = 0;

        // Control de overlay
        volatile LONG  menu_visible = 0;      // UI: menú visible ahora
        volatile LONG  esp_active = 0;        // UI: hay algo que ocultar
        volatile LONG  overlay_suppressed = 0;// núcleo: overlay suprimido (captura en curso)
        volatile LONG  clean_frame_ready = 0; // núcleo: hay fotograma limpio

        // Interruptores en caliente (UI -> núcleo)
        volatile LONG  sw_gdi_enabled = 1;
        volatile LONG  sw_dxgi_enabled = 1;
        volatile LONG  sw_wgc_enabled = 1;

        // Snapshot de gameplay (lector -> UI)
        volatile LONG  player_count = 0;
        PlayerSnapshot players[MAX_PLAYERS] = {};
        CameraSnapshot camera = {};
        volatile ULONGLONG snapshot_tick = 0; // QPC del último snapshot

        // Estadísticas
        volatile LONG64 screenshots_seen = 0;   // capturas GDI detectadas
        volatile LONG64 dd_frames_swapped = 0;  // fotogramas DXGI sustituidos
        volatile float  hook_overhead_ms = 0.f; // media móvil del stub DXGI
        volatile LONG   auto_disabled = 0;      // capa DXGI auto-desactivada

        // Cierre
        volatile LONG  shutdown_requested = 0;
    };
    static_assert(sizeof(SharedState) < 64 * 1024, "SharedState desbordó la sección prevista");

    // Helpers de lectura/escritura atómica sobre los campos volatile.
    inline LONG  rd(const volatile LONG& v) { return InterlockedCompareExchange(&const_cast<volatile LONG&>(v), 0, 0); }
    inline void  wr(volatile LONG& v, LONG x) { InterlockedExchange(&v, x); }
    inline LONG64 rd64(const volatile LONG64& v) { return InterlockedCompareExchange64(&const_cast<volatile LONG64&>(v), 0, 0); }
    inline void  wr64(volatile LONG64& v, LONG64 x) { InterlockedExchange64(&v, x); }
} // namespace sf