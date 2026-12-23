// core_log.h — Log del núcleo a archivo propio (nunca stdout del juego).
#pragma once

#include <spdlog/spdlog.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <memory>
#include <string>

namespace sf::core
{
    // Inicializa el logger rotado del núcleo. Ruta: %LOCALAPPDATA%\Spankerfield\logs\core.log
    void init_logger();
    void shutdown_logger();

    inline spdlog::logger* logger()
    {
        static spdlog::logger* s_logger = nullptr;
        return s_logger;
    }
}

#define CORE_LOG_INFO(...)  do { if (auto* l = ::sf::core::logger()) l->info(__VA_ARGS__); } while (0)
#define CORE_LOG_WARN(...)  do { if (auto* l = ::sf::core::logger()) l->warn(__VA_ARGS__); } while (0)
#define CORE_LOG_ERROR(...) do { if (auto* l = ::sf::core::logger()) l->error(__VA_ARGS__); } while (0)