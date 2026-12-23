// offsets_map.h — Capa única de acceso a offsets para EXE y núcleo.
//
// Política (vinculante):
//  * Los valores salen de bf4_offsets_generated.h (generado de NewOffsetsBF4.txt).
//  * Nada se asume verificado: cada offset se marca con su estado de verificación
//    y el consumidor DECIDE si puede leer/escribir. Un offset NO_VERIFIED:
//      - lectura: permitida solo con protección (IsBadReadPtr-equivalente con
//        ReadProcessMemory / Structured Exception Handling) y mostrando aviso;
//      - escritura: PROHIBIDA hasta verificación manual (ver README).
//  * Las direcciones absolutas 0x14xxxxxxx son RVA = valor - IMAGE_BASE.
//    Los valores pequeños (< 0x10000) son desplazamientos de campo dentro de
//    estructuras y se usan como tales.
#pragma once

#include <cstdint>
#include <bf4_offsets_generated.h>

namespace sf
{
    enum class OffsetVerify : uint8_t
    {
        Unverified = 0, // del TXT, sin comprobar contra el juego en ejecución
        VerifiedRead = 1,  // lectura coherente confirmada en sesión actual
        VerifiedWrite = 2, // escritura con relectura confirmada en sesión actual
        Broken = 3,    // la relectura no confirmó; función deshabilitada
    };

    struct OffsetUse
    {
        const char*     name;      // nombre de origen en el TXT
        uint64_t        value;     // valor crudo del TXT
        bool            is_field;  // true: desplazamiento de campo; false: dirección estática
        OffsetVerify    verify;    // estado en la sesión actual
        const char*     note;      // hipótesis/uso, nunca significado inventado
    };

    // Clasificación de los 57 offsets del TXT. Criterio:
    //  * is_field = true cuando el valor es pequeño (desplazamiento de campo).
    //  * note = hipótesis deducida por contexto del source original; si no se
    //    puede deducir, "opaco" (no se inventa significado).
    inline OffsetUse g_offsets[] = {
        { "BaseDebugRenderer::BaseDebugRenderer", bf4_offsets::OFF_BaseDebugRenderer_BaseDebugRenderer, false, OffsetVerify::Unverified, "función ctor; opaco" },
        { "DebugRenderer::CreateCommand",         bf4_offsets::OFF_DebugRenderer_CreateCommand,         false, OffsetVerify::Unverified, "función; no usada aún" },
        { "DebugRenderer::DrawLine",              bf4_offsets::OFF_DebugRenderer_DrawLine,              false, OffsetVerify::Unverified, "dibujo de depuración del juego" },
        { "DebugRenderer::DrawLineRect2D",        bf4_offsets::OFF_DebugRenderer_DrawLineRect2D,        false, OffsetVerify::Unverified, "dibujo 2D; opaco" },
        { "DebugRenderer::DrawRect2D",            bf4_offsets::OFF_DebugRenderer_DrawRect2D,            false, OffsetVerify::Unverified, "dibujo 2D; opaco" },
        { "DebugRenderer::DrawText",              bf4_offsets::OFF_DebugRenderer_DrawText,              false, OffsetVerify::Unverified, "texto de depuración" },
        { "DebugRenderSettings::DebugRenderSettings", bf4_offsets::OFF_DebugRenderSettings_DebugRenderSettings, false, OffsetVerify::Unverified, "ctor; opaco" },
        { "DxDebugRenderer::DxDebugRenderer",     bf4_offsets::OFF_DxDebugRenderer_DxDebugRenderer,     false, OffsetVerify::Unverified, "ctor; opaco" },
        { "EntitySize",                           bf4_offsets::OFF_EntitySize,                          false, OffsetVerify::Unverified, " tamaño de entidad (estático); hipótesis" },
        { "nearSpawnEntityList",                  bf4_offsets::OFF_nearSpawnEntityList,                 false, OffsetVerify::Unverified, "lista de entidades cercanas; hipótesis" },
        { "ANGLES",                bf4_offsets::OFF_OFFSET_ANGLES,                false, OffsetVerify::Unverified, "puntero estático de ángulos (source original: VehicleTurret)" },
        { "ANTVTABLE",             bf4_offsets::OFF_OFFSET_ANTVTABLE,             false, OffsetVerify::Unverified, "opaco; no usado" },
        { "AUTOSPOT",              bf4_offsets::OFF_OFFSET_AUTOSPOT,              false, OffsetVerify::Unverified, "spot automático; hipótesis por nombre" },
        { "BORDERINPUTNODE",       bf4_offsets::OFF_OFFSET_BORDERINPUTNODE,       false, OffsetVerify::Unverified, "nodo de entrada; el original enganchaba PreFrameUpdate aquí" },
        { "CLIENTBULLETENTITY",    bf4_offsets::OFF_OFFSET_CLIENTBULLETENTITY,    false, OffsetVerify::Unverified, "entidad de bala; hipótesis" },
        { "CLIENTGAMECONTEXT",     bf4_offsets::OFF_OFFSET_CLIENTGAMECONTEXT,     false, OffsetVerify::Unverified, "contexto de juego (original: OFFSET_GAMECONTEXT)" },
        { "CLIENTSHOOTINGSPACE",   bf4_offsets::OFF_OFFSET_CLIENTSHOOTINGSPACE,   false, OffsetVerify::Unverified, "espacio de tiro (original: FIRING_WEAPON)" },
        { "CLIENTSTATICMODELENTITY", bf4_offsets::OFF_OFFSET_CLIENTSTATICMODELENTITY, false, OffsetVerify::Unverified, "entidad estática; hipótesis" },
        { "CONSOLECOMMANDS",       bf4_offsets::OFF_OFFSET_CONSOLECOMMANDS,       false, OffsetVerify::Unverified, "comandos de consola" },
        { "CONSTRICTCLS",          bf4_offsets::OFF_OFFSET_CONSTRICTCLS,          false, OffsetVerify::Unverified, "opaco; no usado" },
        { "CONTROLLABLEUPDATER",   bf4_offsets::OFF_OFFSET_CONTROLLABLEUPDATER,   false, OffsetVerify::Unverified, "actualizador de controlables; hipótesis" },
        { "DESTRUCTCLS",           bf4_offsets::OFF_OFFSET_DESTRUCTCLS,           false, OffsetVerify::Unverified, "opaco; no usado" },
        { "DISPATCHMESSAGE",       bf4_offsets::OFF_OFFSET_DISPATCHMESSAGE,       false, OffsetVerify::Unverified, "despacho de mensajes; hipótesis" },
        { "DISPATCHRET",           bf4_offsets::OFF_OFFSET_DISPATCHRET,           false, OffsetVerify::Unverified, "opaco; no usado" },
        { "DXDISPLAYSETTINGS",     bf4_offsets::OFF_OFFSET_DXDISPLAYSETTINGS,     false, OffsetVerify::Unverified, "ajustes de display DX" },
        { "DXRENDERER",            bf4_offsets::OFF_OFFSET_DXRENDERER,            false, OffsetVerify::Unverified, "renderer DX (swapchain/device para clean frames)" },
        { "EXPLOSIVES",            bf4_offsets::OFF_OFFSET_EXPLOSIVES,            false, OffsetVerify::Unverified, "explosivos; hipótesis" },
        { "FLAG",                  bf4_offsets::OFF_OFFSET_FLAG,                  false, OffsetVerify::Unverified, "flag de captura/AA del módulo de screenshots (delicado: sin escritura a ciegas)" },
        { "GAMERENDERER",          bf4_offsets::OFF_OFFSET_GAMERENDERER,          false, OffsetVerify::Unverified, "game renderer (RenderView/ViewProjection)" },
        { "GETVEHICLESVT",         bf4_offsets::OFF_OFFSET_GETVEHICLESVT,         false, OffsetVerify::Unverified, "función get vehicle; opaco" },
        { "INPUT",                 bf4_offsets::OFF_OFFSET_INPUT,                 false, OffsetVerify::Unverified, "entrada (mismo valor que BORDERINPUTNODE)" },
        { "LOCALPLAYER",           bf4_offsets::OFF_OFFSET_LOCALPLAYER,           true,  OffsetVerify::Unverified, "campo: jugador local dentro de ClientGameContext (0x540)" },
        { "LOCKINPUT",             bf4_offsets::OFF_OFFSET_LOCKINPUT,             false, OffsetVerify::Unverified, "lock de input; hipótesis" },
        { "MAIN",                  bf4_offsets::OFF_OFFSET_MAIN,                  false, OffsetVerify::Unverified, "puntero Main estático" },
        { "NOSPREAD",              bf4_offsets::OFF_OFFSET_NOSPREAD,              false, OffsetVerify::Unverified, "sin dispersión; función/flag; hipótesis" },
        { "OBJECTS",               bf4_offsets::OFF_OFFSET_OBJECTS,               false, OffsetVerify::Unverified, "lista de objetos del mundo" },
        { "OBJECTSIZE",            bf4_offsets::OFF_OFFSET_OBJECTSIZE,            false, OffsetVerify::Unverified, "mismo valor que EntitySize" },
        { "PLAYERMANAGER",         bf4_offsets::OFF_OFFSET_PLAYERMANAGER,         true,  OffsetVerify::Unverified, "campo: player manager (0x60)" },
        { "PLAYERS_ARRAY",         bf4_offsets::OFF_OFFSET_PLAYERS_ARRAY,         true,  OffsetVerify::Unverified, "campo: array de jugadores (0x548)" },
        { "POSE_ACTIVE_WORLD",     bf4_offsets::OFF_OFFSET_POSE_ACTIVE_WORLD,     true,  OffsetVerify::Unverified, "campo: pose activa en mundo (0x28)" },
        { "POSE_VALID",            bf4_offsets::OFF_OFFSET_POSE_VALID,            true,  OffsetVerify::Unverified, "campo: pose válida (0x40)" },
        { "POSITION",              bf4_offsets::OFF_OFFSET_POSITION,              true,  OffsetVerify::Unverified, "campo: posición (0x30)" },
        { "RAG_POSE",              bf4_offsets::OFF_OFFSET_RAG_POSE,              true,  OffsetVerify::Unverified, "campo: pose ragdoll (0x88)" },
        { "RENDERERROR",           bf4_offsets::OFF_OFFSET_RENDERERROR,           false, OffsetVerify::Unverified, "estado de error de render; hipótesis" },
        { "RENDERVIEW",            bf4_offsets::OFF_OFFSET_RENDERVIEW,            true,  OffsetVerify::Unverified, "campo: render view (0x60)" },
        { "SOLDIER",               bf4_offsets::OFF_OFFSET_SOLDIER,               true,  OffsetVerify::Unverified, "campo: soldier dentro de player (0x14D0)" },
        { "SOLDIER_JD62",          bf4_offsets::OFF_OFFSET_SOLDIER_JD62,          false, OffsetVerify::Unverified, "opaco; JD62 = nombre de mapa; no usado" },
        { "SOLDIER_PRED",          bf4_offsets::OFF_OFFSET_SOLDIER_PRED,          true,  OffsetVerify::Unverified, "campo: predicción del soldier (0x490)" },
        { "SOLDIER_RAGDOLL",       bf4_offsets::OFF_OFFSET_SOLDIER_RAGDOLL,       true,  OffsetVerify::Unverified, "campo: ragdoll del soldier (0x580)" },
        { "SSMODULE",              bf4_offsets::OFF_OFFSET_SSMODULE,              false, OffsetVerify::Unverified, "módulo de screenshots (flag AA en +0x14 según source original)" },
        { "SYNCBFSETTING",         bf4_offsets::OFF_OFFSET_SYNCBFSETTING,         false, OffsetVerify::Unverified, "ajustes sincronizados (original: SYNCEDBFSETTINGS)" },
        { "TEAMID",                bf4_offsets::OFF_OFFSET_TEAMID,                true,  OffsetVerify::Unverified, "campo: id de equipo (0x13CC)" },
        { "VEHICLECLIENTWEAPON",   bf4_offsets::OFF_OFFSET_VEHICLECLIENTWEAPON,   false, OffsetVerify::Unverified, "arma de vehículo; hipótesis" },
        { "VIEWPROJ",              bf4_offsets::OFF_OFFSET_VIEWPROJ,              true,  OffsetVerify::Unverified, "campo: ViewProjection (0x420)" },
        { "WEAPON",                bf4_offsets::OFF_OFFSET_WEAPON,                false, OffsetVerify::Unverified, "puntero estático de arma" },
        { "WORLDRENDERSETTINGS",   bf4_offsets::OFF_OFFSET_WORLDRENDERSETTINGS,   false, OffsetVerify::Unverified, "ajustes de render de mundo" },
        { "PbSdk",                 bf4_offsets::OFF_PbSdk,                        false, OffsetVerify::Unverified, "sdk de PunkBuster; hipótesis" },
    };
    inline constexpr uint32_t OFFSET_USE_COUNT = sizeof(g_offsets) / sizeof(g_offsets[0]);
    static_assert(OFFSET_USE_COUNT == 57, "el TXT declara 57 offsets; la tabla debe coincidir");

    // IMAGE_BASE del TXT (constante) — para convertir direcciones absolutas en RVA.
    inline constexpr uint64_t IMAGE_BASE = bf4_offsets::CONST_IMAGE_BASE; // 0x140000000

    inline bool offset_is_static_address(const OffsetUse& o) { return !o.is_field; }
    inline uint64_t offset_rva(const OffsetUse& o) { return o.is_field ? o.value : (o.value - IMAGE_BASE); }

    // Búsqueda por nombre de origen.
    inline const OffsetUse* find_offset(const char* name)
    {
        for (const auto& o : g_offsets)
            if (std::strcmp(o.name, name) == 0)
                return &o;
        return nullptr;
    }
} // namespace sf