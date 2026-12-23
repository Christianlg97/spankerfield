// core_log.cpp
#include "core_log.h"
#include <windows.h>
#include <shlobj.h>

namespace sf::core
{
    void init_logger()
    {
        if (logger())
            return;

        wchar_t path[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path)))
        {
            std::wstring dir = std::wstring(path) + L"\\Spankerfield\\logs";
            CreateDirectoryW(dir.c_str(), nullptr);
            std::wstring file = dir + L"\\core.log";

            try
            {
                auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                    std::string(file.begin(), file.end()), 1024 * 1024, 3);
                auto lg = std::make_shared<spdlog::logger>("core", std::move(sink));
                lg->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
                lg->set_level(spdlog::level::info);
                lg->flush_on(spdlog::level::warn);
                spdlog::register_logger(lg);
                // Retener para siempre (el núcleo vive tanto como bf4.exe).
                logger() = lg.get();
            }
            catch (...)
            {
                // Sin log no es fatal: el núcleo funciona.
            }
        }
    }

    void shutdown_logger()
    {
        if (logger())
        {
            (*logger())->flush();
            spdlog::drop("core");
            logger() = nullptr;
        }
    }
}