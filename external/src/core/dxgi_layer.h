// dxgi_layer.h — Capa de interceptación de DXGI Desktop Duplication.
//
// Mecanismo primario: MinHook sobre la FUNCIÓN IDXGIOutputDuplication::
// AcquireNextFrame (el puntero de vtable sigue apuntando a dxgi.dll; un solo
// hook cubre todas las instancias y monitores; unhook resuelto por MinHook).
// Respaldo: parche de la entrada de vtable del objeto (solo si MinHook falla),
// con VirtualProtect, parche idempotente, AddRef al objeto y restauración
// únicamente si la entrada sigue apuntando al stub.
//
// El índice de AcquireNextFrame se deriva en COMPILACIÓN con una estructura
// espejo + offsetof + static_assert (nada de enteros a mano). En ejecución se
// verifica el prólogo de la función y que la dirección cae dentro del
// segmento de código de dxgi.dll antes de escribir. Si falla: capa
// "no soportado", motivo en log, juego intacto, sin reintentos en bucle.
#pragma once

#include "../shared/protocol.h"
#include <dxgi.h>
#include <dxgi1_2.h>
#include <d3d11.h>
#include <windows.h>

namespace sf::core::dxgi_layer
{
    // -----------------------------------------------------------------------
    // Estructura espejo de la vtable de IDXGIOutputDuplication.
    // Órdenes reales (dxgi.h):
    //   IUnknown:            QueryInterface(0) AddRef(1) Release(2)
    //   IDXGIObject:         GetParent(3) SetPrivateData(4)
    //                        SetPrivateDataInterface(5) GetPrivateData(6)
    //                        GetPrivateDataInterface(7)
    //   IDXGIDeviceSubObject:GetDevice(8)
    //   IDXGIOutputDuplication:
    //                        GetDesc(9) GetDesc1(10) AcquireNextFrame(11)
    //                        GetFrameTexture(12) ReleaseFrameAcquireLock(13)
    //                        GetFrameStats(14) GetFrameColorSpace1(15)
    //                        GetOverlayColorSpace1(16)
    // -----------------------------------------------------------------------
    struct VTableMirror
    {
        HRESULT(STDMETHODCALLTYPE* QueryInterface)(void*, REFIID, void**);              // 0
        LONG    (STDMETHODCALLTYPE* AddRef)(void*);                                     // 1
        ULONG   (STDMETHODCALLTYPE* Release)(void*);                                    // 2
        HRESULT(STDMETHODCALLTYPE* GetParent)(void*, REFIID, void**);                   // 3
        HRESULT(STDMETHODCALLTYPE* SetPrivateData)(void*, GUID, UINT, const void*);     // 4
        HRESULT(STDMETHODCALLTYPE* SetPrivateDataInterface)(void*, GUID, IUnknown*);    // 5
        HRESULT(STDMETHODCALLTYPE* GetPrivateData)(void*, GUID, UINT*, void*);          // 6
        HRESULT(STDMETHODCALLTYPE* GetPrivateDataInterface)(void*, GUID, void**);       // 7
        HRESULT(STDMETHODCALLTYPE* GetDevice)(void*, REFIID, void**);                   // 8
        HRESULT(STDMETHODCALLTYPE* GetDesc)(void*, DXGI_OUTPUT_DESC*);                  // 9
        HRESULT(STDMETHODCALLTYPE* GetDesc1)(void*, DXGI_OUTPUT_DESC1*);                // 10
        HRESULT(STDMETHODCALLTYPE* AcquireNextFrame)(void*, UINT, DXGI_OUTDUPL_FRAME_INFO*, IDXGIResource**); // 11
        HRESULT(STDMETHODCALLTYPE* GetFrameTexture)(void*, IDXGIResource**);            // 12
        HRESULT(STDMETHODCALLTYPE* ReleaseFrameAcquireLock)(void*);                     // 13
        HRESULT(STDMETHODCALLTYPE* GetFrameStats)(void*, DXGI_CPU_ACCESS_COUNTERS*);    // 14
        HRESULT(STDMETHODCALLTYPE* GetFrameColorSpace1)(void*, DXGI_COLOR_SPACE_TYPE*); // 15
        HRESULT(STDMETHODCALLTYPE* GetOverlayColorSpace1)(void*, DXGI_COLOR_SPACE_TYPE*);// 16
    };
    static_assert(sizeof(VTableMirror) == 17 * sizeof(void*),
                  "la vtable espejo de IDXGIOutputDuplication debe tener 17 entradas");
    static_assert(offsetof(VTableMirror, AcquireNextFrame) == 11 * sizeof(void*),
                  "AcquireNextFrame debe ser el índice 11 (IUnknown 0-2 + IDXGIObject 3-7 + GetDevice 8 + GetDesc/1 9-10)");
    static_assert(offsetof(VTableMirror, GetDesc) == 9 * sizeof(void*),
                  "GetDesc debe ser el índice 9");
    static_assert(offsetof(VTableMirror, GetDevice) == 8 * sizeof(void*),
                  "GetDevice debe ser el índice 8");

    // Índices derivados en compilación (nunca literales a mano en el código).
    inline constexpr size_t IDX_ACQUIRE_NEXT_FRAME = offsetof(VTableMirror, AcquireNextFrame) / sizeof(void*);
    inline constexpr size_t IDX_GET_DESC = offsetof(VTableMirror, GetDesc) / sizeof(void*);
    inline constexpr size_t IDX_GET_DEVICE = offsetof(VTableMirror, GetDevice) / sizeof(void*);
    inline constexpr size_t IDX_ADDREF = offsetof(VTableMirror, AddRef) / sizeof(void*);
    inline constexpr size_t IDX_RELEASE = offsetof(VTableMirror, Release) / sizeof(void*);

    struct InstallResult
    {
        bool installed = false;
        RouteStatus status = RouteStatus::NotInstalled;
        DegradationCode code = DegradationCode::None;
        char detail[128] = {};
    };

    // Instala la capa (MinHook primario, vtable respaldo). shared puede ser
    // nullptr (núcleo autónomo sin EXE): en ese caso no hay señalización UI.
    InstallResult install(SharedState* shared);

    // Parada ordenada: bandera de cierre, unhook, espera de drenaje (timeout
    // 2 s por defecto; si expira registra DrainTimeout y continúa). Con
    // respaldo de vtable, restaura la entrada antes de la espera solo si
    // sigue apuntando al stub.
    void uninstall();

    bool is_installed();
    RouteStatus current_status();

    // Índice resuelto + versión de dxgi.dll para el log.
    uint32_t resolved_index();
    const char* dxgi_module_version();
} // namespace sf::core::dxgi_layer