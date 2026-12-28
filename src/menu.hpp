// Generated menu: ReTwilight settings window, in English and Spanish.
// Included by mod.cpp after the config handles.
#pragma once

namespace menu {

// Europe discs report 3 for Spanish.
inline bool spanish() {
    const int64_t choice = get_int(g_cvarLanguage, 0);
    return choice == 2 || (choice == 0 && dComIfGs_getPalLanguage() == 3);
}

inline void control(UiElementHandle pane, UiControlKind kind, const char* label, const char* help,
    ConfigVarHandle var, int64_t min = 0, int64_t max = 0, const char* const* options = nullptr,
    size_t optionCount = 0) {
    UiControlDesc desc = UI_CONTROL_DESC_INIT;
    desc.kind = kind;
    desc.label = label;
    desc.help_rml = help;
    desc.binding = UI_BINDING_CONFIG_VAR;
    desc.config_var = var;
    desc.min = min;
    desc.max = max;
    desc.options = options;
    desc.option_count = optionCount;
    svc_ui->pane_add_control(mod_ctx, pane, &desc, nullptr);
}

inline ModResult tab_0(ModContext*, UiWindowHandle, UiElementHandle left, UiElementHandle, void*, ModError*) {
    const bool es = spanish();
    svc_ui->pane_add_section(mod_ctx, left, es ? "RAY TRACING (BETA)" : "Ray tracing (beta)");
    control(left, UI_CONTROL_TOGGLE, es ? "ILUMINACIÓN CON RAY TRACING" : "Ray traced lighting",
        es ? "Activa o desactiva todas las sombras y luces trazadas. Mira Núcleos RT más abajo." : "Turns all traced shadows and lights on or off. See RT cores below.",
        g_cvarEnabled);
    control(left, UI_CONTROL_NUMBER, es ? "RAYOS/PÍXEL" : "Rays per pixel",
        es ? "Más rayos dan bordes de sombra más suaves y cuestan más GPU." : "More rays give smoother shadow edges and cost more GPU.",
        g_cvarSamples, 1, 16);
    svc_ui->pane_add_section(mod_ctx, left, es ? "NÚCLEOS RT (BETA)" : "RT cores (beta)");
    {
        static const char* const en[] = {"Shaders", "RT cores"};
        static const char* const sp[] = {"Shaders", "Núcleos RT"};
        control(left, UI_CONTROL_SELECT, es ? "SOMBRAS DE SOL EN" : "Sun shadows run on",
            es ? "Núcleos RT usa el hardware de ray tracing mediante Vulkan (Linux, GPU con ray query). Las sombras llegan unos fotogramas tarde. Si no se puede, usa shaders. Las luces y el rebote siempre usan shaders." : "RT cores uses the ray tracing hardware through Vulkan (Linux, ray query GPUs). Shadows arrive a few frames late. Falls back to shaders if unavailable. Lights and bounce always use shaders.",
            g_cvarTracer, 0, 0, es ? sp : en, 2);
    }
    svc_ui->pane_add_section(mod_ctx, left, es ? "EXPERIMENTAL" : "Experimental");
    control(left, UI_CONTROL_NUMBER, es ? "REFLEJOS EN EL SUELO (%)" : "Floor reflections (%)",
        es ? "Refleja la escena en suelos planos de interiores, alfombras incluidas. 0 lo desactiva. Sin verificar." : "Reflects the scene on flat indoor floors, carpets included. 0 turns it off. Not verified.",
        g_cvarReflections, 0, 100);
    return MOD_OK;
}

inline ModResult tab_1(ModContext*, UiWindowHandle, UiElementHandle left, UiElementHandle, void*, ModError*) {
    const bool es = spanish();
    svc_ui->pane_add_section(mod_ctx, left, es ? "SOL Y LUNA" : "Sun and moon");
    control(left, UI_CONTROL_NUMBER, es ? "INTENSIDAD DE SOMBRA (%)" : "Shadow strength (%)",
        es ? "Lo oscuras que son las sombras trazadas." : "How dark traced shadows are.",
        g_cvarStrength, 0, 100);
    control(left, UI_CONTROL_NUMBER, es ? "SUAVIDAD" : "Softness",
        es ? "Anchura del borde suave de las sombras." : "Width of the soft edge of shadows.",
        g_cvarSoftness, 0, 20);
    control(left, UI_CONTROL_TOGGLE, es ? "SOMBRAS DE PERSONAJES" : "Character shadows",
        es ? "Link, personajes y criaturas proyectan sombras trazadas. Cuesta CPU." : "Link, characters and creatures cast traced shadows. Costs CPU.",
        g_cvarCharacters);
    svc_ui->pane_add_section(mod_ctx, left, es ? "AJUSTE FINO" : "Fine tuning");
    control(left, UI_CONTROL_NUMBER, es ? "BIAS" : "Bias",
        es ? "Súbelo si las superficies muestran manchas oscuras." : "Raise it if surfaces show dark speckles.",
        g_cvarBias, 1, 100);
    control(left, UI_CONTROL_NUMBER, es ? "DISTANCIA MÍNIMA" : "Minimum distance",
        es ? "Ignora obstáculos más cercanos que esto. Súbelo si el suelo se sombrea solo." : "Ignores occluders closer than this. Raise it if the ground shadows itself.",
        g_cvarMinDistance, 0, 300);
    return MOD_OK;
}

inline ModResult tab_2(ModContext*, UiWindowHandle, UiElementHandle left, UiElementHandle, void*, ModError*) {
    const bool es = spanish();
    svc_ui->pane_add_section(mod_ctx, left, es ? "LUCES DINÁMICAS" : "Dynamic lights");
    control(left, UI_CONTROL_NUMBER, es ? "LUCES DINÁMICAS (%)" : "Dynamic lights (%)",
        es ? "Antorchas y efectos iluminan la escena con sombras trazadas. 0 las desactiva." : "Torches and effects light the scene with traced shadows. 0 turns them off.",
        g_cvarLights, 0, 300);
    svc_ui->pane_add_section(mod_ctx, left, es ? "LUZ INDIRECTA" : "Indirect light");
    control(left, UI_CONTROL_NUMBER, es ? "REBOTE DE LUZ (%)" : "Light bounce (%)",
        es ? "La luz rebota una vez en paredes y ropa. 0 lo desactiva." : "Light bounces once onto walls and clothes. 0 turns it off.",
        g_cvarBounce, 0, 300);
    control(left, UI_CONTROL_NUMBER, es ? "RAYOS DE REBOTE" : "Bounce rays",
        es ? "Más rayos reducen el grano y cuestan más GPU." : "More rays mean less grain and more GPU cost.",
        g_cvarBounceRays, 1, 24);
    return MOD_OK;
}

inline ModResult tab_3(ModContext*, UiWindowHandle, UiElementHandle left, UiElementHandle, void*, ModError*) {
    const bool es = spanish();
    svc_ui->pane_add_section(mod_ctx, left, es ? "CALIDAD (BETA)" : "Quality (beta)");
    {
        static const char* const en[] = {"Original", "Physics only", "Very low", "Medium", "High"};
        static const char* const sp[] = {"Original", "Solo física", "Muy baja", "Media", "Alta"};
        control(left, UI_CONTROL_SELECT, es ? "CALIDAD DEL PELO" : "Hair quality",
            es ? "Original: el juego tal cual. Física: se mueve el pelo real. Muy baja añade 4 mechones delanteros, media 6 y alta 10." : "Original: the game as it is. Physics: the real hair moves. Very low adds 4 front locks, medium 6 and high 10.",
            g_cvarHairQuality, 0, 0, es ? sp : en, 5);
    }
    svc_ui->pane_add_section(mod_ctx, left, es ? "MOVIMIENTO" : "Movement");
    control(left, UI_CONTROL_NUMBER, es ? "FÍSICA (%)" : "Physics (%)",
        es ? "Cuánto mueven la gravedad y la inercia el pelo. 0 lo deja rígido." : "How far gravity and inertia move the hair. 0 keeps it rigid.",
        g_cvarHairBounce, 0, 300);
    control(left, UI_CONTROL_NUMBER, es ? "VIENTO (%)" : "Wind (%)",
        es ? "Brisa suave en los mechones, más débil en interiores." : "Gentle breeze on the locks, weaker indoors.",
        g_cvarHairWind, 0, 400);
    svc_ui->pane_add_section(mod_ctx, left, es ? "MECHONES" : "Locks");
    control(left, UI_CONTROL_NUMBER, es ? "LARGO" : "Length",
        es ? "Largo de los mechones extra. 66 es el valor normal." : "Length of the extra locks. 66 is the normal value.",
        g_cvarHairLength, 20, 250);
    control(left, UI_CONTROL_NUMBER, es ? "RIGIDEZ" : "Stiffness",
        es ? "Lo rápido que los mechones vuelven al peinado." : "How quickly the locks return to the hairstyle.",
        g_cvarHairStiffness, 0, 60);
    return MOD_OK;
}

inline ModResult tab_4(ModContext*, UiWindowHandle, UiElementHandle left, UiElementHandle, void*, ModError*) {
    const bool es = spanish();
    svc_ui->pane_add_section(mod_ctx, left, es ? "IDIOMA" : "Language");
    {
        static const char* const en[] = {"Automatic (game)", "English", "Español"};
        static const char* const sp[] = {"Automático (juego)", "English", "Español"};
        control(left, UI_CONTROL_SELECT, es ? "IDIOMA" : "Language",
            es ? "Idioma del menú. Cierra y vuelve a abrir la ventana para aplicarlo." : "Menu language. Close and reopen this window to apply.",
            g_cvarLanguage, 0, 0, es ? sp : en, 3);
    }
    svc_ui->pane_add_section(mod_ctx, left, es ? "DIAGNÓSTICO" : "Diagnostics");
    {
        static const char* const en[] = {"Off", "Shadows", "Collision", "Occluders", "Lights", "Bounce", "Materials"};
        static const char* const sp[] = {"Desactivada", "Sombras", "Colisión", "Obstáculos", "Luces", "Rebote", "Materiales"};
        control(left, UI_CONTROL_SELECT, es ? "VISTA DE DEPURACIÓN" : "Debug view",
            es ? "Muestra lo que ve el trazador. Déjalo desactivado al jugar." : "Shows what the tracer sees. Leave it off while playing.",
            g_cvarDebug, 0, 0, es ? sp : en, 7);
    }
    return MOD_OK;
}

inline void open(ModContext*, void*) {
    const bool es = spanish();
    UiTabDesc tabs[5];
    for (UiTabDesc& tab : tabs) {
        tab = UI_TAB_DESC_INIT;
    }
    tabs[0].title = es ? "GRÁFICOS" : "Graphics";
    tabs[0].build = tab_0;
    tabs[1].title = es ? "SOMBRAS" : "Shadows";
    tabs[1].build = tab_1;
    tabs[2].title = es ? "LUCES" : "Lights";
    tabs[2].build = tab_2;
    tabs[3].title = es ? "PELO" : "Hair";
    tabs[3].build = tab_3;
    tabs[4].title = es ? "AVANZADO" : "Advanced";
    tabs[4].build = tab_4;
    UiWindowDesc window = UI_WINDOW_DESC_INIT;
    window.tabs = tabs;
    window.tab_count = 5;
    UiWindowHandle handle = 0;
    svc_ui->window_push(mod_ctx, &window, &handle);
}

// The entry in the game's Mods window.
inline ModResult panel(ModContext*, UiElementHandle pane, void*, ModError*) {
    const bool es = spanish();
    svc_ui->pane_add_section(mod_ctx, pane, "ReTwilight (beta)");
    svc_ui->pane_add_text(mod_ctx, pane,
        es ? "Ray tracing y pelo en beta: guarda tu partida antes." :
             "Ray tracing and hair are in beta: save your game first.",
        nullptr);
    UiControlDesc button = UI_CONTROL_DESC_INIT;
    button.kind = UI_CONTROL_BUTTON;
    button.label = es ? "Ajustes de ReTwilight" : "ReTwilight settings";
    button.on_pressed = open;
    svc_ui->pane_add_control(mod_ctx, pane, &button, nullptr);
    return MOD_OK;
}

}  // namespace menu
