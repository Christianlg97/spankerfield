// ui.h — Menú ImGui del EXE (puente hacia ui.cpp).
#pragma once

namespace sf::exe
{
    class App;

    namespace ui
    {
        // Aplica la paleta y el estilo originales (fidelidad visual). Debe
        // llamarse tras crear el contexto ImGui y tras cada recreación
        // (cambio de DPI), por eso draw() lo reaplica de forma barata.
        void init_style();

        // Construye la UI de un fotograma (llamado entre NewFrame y Render).
        void draw(App& app);
    }
}