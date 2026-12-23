#include "shared_state.h"

namespace sf
{
    bool SharedStateMap::create_owner()
    {
        close();

        m_mapping = CreateFileMappingW(
            INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
            0, static_cast<DWORD>(sizeof(SharedState)), SHARED_MAP_NAME);
        if (!m_mapping)
            return false;

        // Segundo instancia: si ya existía, adoptamos la del proceso vivo.
        void* view = MapViewOfFile(m_mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedState));
        if (!view)
        {
            CloseHandle(m_mapping);
            m_mapping = nullptr;
            return false;
        }

        m_state = static_cast<SharedState*>(view);

        if (m_state->magic != SHARED_MAGIC || m_state->version != SHARED_VERSION)
        {
            // Sección nueva o de versión incompatible: inicializar.
            new (m_state) SharedState{};
            m_state->magic = SHARED_MAGIC;
            m_state->version = SHARED_VERSION;
        }

        m_wake = CreateEventW(nullptr, TRUE, FALSE, SHARED_WAKE_NAME);
        return m_wake != nullptr;
    }

    bool SharedStateMap::open_existing(std::wstring* err)
    {
        close();

        // El EXE puede tardar unos instantes en crear la sección.
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            m_mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SHARED_MAP_NAME);
            if (m_mapping)
                break;
            Sleep(200);
        }
        if (!m_mapping)
        {
            if (err) *err = L"OpenFileMapping falló: el EXE no creó la sección";
            return false;
        }

        void* view = MapViewOfFile(m_mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedState));
        if (!view)
        {
            if (err) *err = L"MapViewOfFile falló";
            CloseHandle(m_mapping);
            m_mapping = nullptr;
            return false;
        }

        m_state = static_cast<SharedState*>(view);
        if (m_state->magic != SHARED_MAGIC || m_state->version != SHARED_VERSION)
        {
            if (err) *err = L"sección con magic/version inesperados";
            close();
            return false;
        }

        m_wake = OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, SHARED_WAKE_NAME);
        // Sin evento no es fatale: el núcleo puede trabajar sin awakening.
        return true;
    }

    void SharedStateMap::close()
    {
        if (m_state)
        {
            UnmapViewOfFile(m_state);
            m_state = nullptr;
        }
        if (m_mapping)
        {
            CloseHandle(m_mapping);
            m_mapping = nullptr;
        }
        if (m_wake)
        {
            CloseHandle(m_wake);
            m_wake = nullptr;
        }
    }

    void SharedStateMap::signal_wake() const
    {
        if (m_wake)
            SetEvent(m_wake);
    }
} // namespace sf