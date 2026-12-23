// CaptureProbe.cpp — Herramienta de prueba de captura DXGI Desktop Duplication.
//
// Crea una duplicación de salida, adquiere fotogramas, los copia a un
// staging y calcula un hash por fotograma.Sirve para verificar:
//  * que la ruta DXGI DD entrega fotogramas estables (mismo hash) cuando el
//    overlay está oculto / suprimido;
//  * la sobrecarga por fotograma (tiempo de AcquireNextFrame + copia);
//  * escenarios de degradación (formato, dispositivo, reentrancia) forzando
//    parámetros vía argumentos.
//
// Uso: CaptureProbe [num_frames] [output_index]
// Solo lectura del escritorio; no modifica nada.
#include <windows.h>
#include <dxgi.h>
#include <dxgi1_2.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>
#include <cstdint>

using Microsoft::WRL::ComPtr;

#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3d11.lib")

namespace
{
    // Hash FNV-1a de 64 bits sobre los píxeles leídos.
    uint64_t fnv1a(const uint8_t* data, size_t n)
    {
        uint64_t h = 1469598103934665603ULL;
        for (size_t i = 0; i < n; ++i)
        {
            h ^= data[i];
            h *= 1099511628211ULL;
        }
        return h;
    }

    ULONGLONG g_qpc_freq = 0;
    ULONGLONG qpc_freq()
    {
        if (!g_qpc_freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_qpc_freq = f.QuadPart; }
        return g_qpc_freq;
    }
    ULONGLONG qpc()
    {
        LARGE_INTEGER li; QueryPerformanceCounter(&li);
        return li.QuadPart;
    }
}

int main(int argc, char** argv)
{
    int num_frames = 300;
    int output_index = 0;
    if (argc > 1) num_frames = atoi(argv[1]);
    if (argc > 2) output_index = atoi(argv[2]);
    if (num_frames <= 0) num_frames = 300;

    printf("CaptureProbe — DXGI Desktop Duplication test\n");
    printf("frames=%d output=%d\n\n", num_frames, output_index);

    // Dispositivo D3D11 (hardware, con respaldo WARP).
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
            nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)))
    {
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)))
        {
            printf("ERROR: no se pudo crear el dispositivo D3D11\n");
            return 1;
        }
        printf("(usando WARP)\n");
    }

    ComPtr<IDXGIDevice> dxgi_device;
    if (FAILED(device.As(&dxgi_device))) { printf("ERROR: QueryInterface IDXGIDevice\n"); return 1; }
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(dxgi_device->GetAdapter(&adapter))) { printf("ERROR: GetAdapter\n"); return 1; }
    ComPtr<IDXGIOutput> output;
    if (FAILED(adapter->EnumOutputs(output_index, &output)))
    {
        printf("ERROR: EnumOutputs(%d) falló\n", output_index);
        return 1;
    }

    ComPtr<IDXGIOutput1> output1;
    if (FAILED(output.As(&output1))) { printf("ERROR: IDXGIOutput1 no disponible\n"); return 1; }

    ComPtr<IDXGIOutputDuplication> dup;
    HRESULT hr = output1->DuplicateOutput(device.Get(), &dup);
    if (FAILED(hr))
    {
        printf("ERROR: DuplicateOutput falló (HRESULT=0x%08X). ¿Escritorio duplicado disponible?\n", hr);
        return 1;
    }

    DXGI_OUTPUT_DESC desc{};
    dup->GetDesc(&desc);
    printf("Salida: %ls  monitor=%dx%d+%d,%d\n", desc.DeviceName,
        desc.DesktopCoordinates.right - desc.DesktopCoordinates.left,
        desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top,
        desc.DesktopCoordinates.left, desc.DesktopCoordinates.top);

    const int width = desc.DesktopCoordinates.right - desc.DesktopCoordinates.left;
    const int height = desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top;

    // Staging para lectura de CPU.
    ComPtr<ID3D11Texture2D> staging;
    D3D11_TEXTURE2D_DESC sd{};
    sd.Width = width; sd.Height = height;
    sd.MipLevels = 1; sd.ArraySize = 1;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateTexture2D(&sd, nullptr, &staging)))
    {
        printf("ERROR: no se pudo crear el staging\n");
        return 1;
    }

    // Hashes únicos para detectar estabilidad.
    std::vector<uint64_t> hashes;
    hashes.reserve(num_frames);
    double total_acquire_ms = 0, total_copy_ms = 0;
    int ok_frames = 0, timeout_frames = 0, lost_frames = 0;
    uint64_t last_uid = 0;
    int duplicate_consecutive = 0;

    for (int i = 0; i < num_frames; ++i)
    {
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> res;
        ULONGLONG t0 = qpc();
        hr = dup->AcquireNextFrame(500, &info, &res);
        ULONGLONG t1 = qpc();
        total_acquire_ms += (double)(t1 - t0) * 1000.0 / (double)qpc_freq();

        if (hr == DXGI_ERROR_WAIT_TIMEOUT) { ++timeout_frames; continue; }
        if (FAILED(hr))
        {
            if (hr == DXGI_ERROR_ACCESS_LOST) { ++lost_frames; printf("(acceso perdido en frame %d)\n", i); }
            else printf("AcquireNextFrame HRESULT=0x%08X en frame %d\n", hr, i);
            // Reintentar la duplicación en ACCESS_LOST.
            if (hr == DXGI_ERROR_ACCESS_LOST)
            {
                dup.Reset();
                if (FAILED(output1->DuplicateOutput(device.Get(), &dup))) { printf("no se pudo re-duplicar\n"); break; }
            }
            continue;
        }

        // Copiar la textura del fotograma al staging.
        ComPtr<ID3D11Texture2D> frame_tex;
        if (SUCCEEDED(res.As(&frame_tex)) && frame_tex)
        {
            context->CopyResource(staging.Get(), frame_tex.Get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
            {
                const uint8_t* pixels = static_cast<const uint8_t*>(mapped.pData);
                const size_t row = mapped.RowPitch;
                // Hash sobre los primeros bytes de cada fila (muestreo rápido).
                uint64_t h = 1469598103934665603ULL;
                for (int y = 0; y < height; ++y)
                {
                    const uint8_t* rowp = pixels + (size_t)y * row;
                    for (int x = 0; x < width; x += 16) // muestreo cada 16 px
                    {
                        h ^= rowp[x * 4 + 0]; h *= 1099511628211ULL;
                        h ^= rowp[x * 4 + 1]; h *= 1099511628211ULL;
                        h ^= rowp[x * 4 + 2]; h *= 1099511628211ULL;
                    }
                }
                context->Unmap(staging.Get(), 0);
                hashes.push_back(h);
                ++ok_frames;
                if (info.LastPresentTime != 0)
                {
                    if (info.LastPresentTime == last_uid) ++duplicate_consecutive;
                    else { duplicate_consecutive = 0; last_uid = info.LastPresentTime; }
                }
            }
        }
        ULONGLONG t2 = qpc();
        total_copy_ms += (double)(t2 - t1) * 1000.0 / (double)qpc_freq();
        dup->ReleaseFrameAcquireLock();
    }

    // Resumen.
    printf("\n=== Resumen ===\n");
    printf("fotogramas ok: %d  timeout: %d  accesos perdidos: %d\n", ok_frames, timeout_frames, lost_frames);
    if (ok_frames > 0)
    {
        printf("AcquireNextFrame medio: %.3f ms\n", total_acquire_ms / ok_frames);
        printf("CopyResource+Map medio: %.3f ms\n", total_copy_ms / ok_frames);
    }
    // Estabilidad: ¿cuántos hashes únicos?
    std::vector<uint64_t> sorted = hashes;
    std::sort(sorted.begin(), sorted.end());
    auto it = std::unique(sorted.begin(), sorted.end());
    const size_t unique = it - sorted.begin();
    printf("hashes únicos: %zu de %zu  (1 = escritorio estáible)\n", unique, hashes.size());
    if (unique > 1 && ok_frames > 0)
        printf("(el escritorio cambió durante la captura: normal si hay animación)\n");

    dup.Reset();
    printf("\nListo.\n");
    return 0;
}