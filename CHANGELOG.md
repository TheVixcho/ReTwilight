# Notas de parche / Patch notes

## ReTwilight 0.1.0 (beta)

Primera versión pública. / First public release.

- Todo desactivado por defecto: se activa desde los ajustes. / Everything is off by default; enable it in the settings.

### Iluminación con ray tracing (beta) / Ray traced lighting (beta)
- Sombras de sol y luna con ray tracing, incluidas las de los personajes. / Ray traced sun and moon shadows, characters included.
- Luces dinámicas con sombras trazadas y un rebote de luz. / Dynamic lights with traced shadows and one light bounce.
- Reflejos experimentales, desactivados por defecto. / Experimental reflections, off by default.
- Modo núcleos RT (beta, desactivado) para las sombras de sol y luna, vía Vulkan. / RT cores mode (beta, off) for sun and moon shadows, through Vulkan.

### Pelo de Link (beta) / Link's hair (beta)
- Gravedad e inercia en el pelo original (sin gorro). / Gravity and inertia on the original hair (cap off).
- Mechones adicionales: 4 delanteros, 6 o 10 según la calidad. / Extra locks: 4 front ones, 6 or 10 by quality.
- Brisa suave, más débil en interiores. / Gentle breeze, weaker indoors.
- Calidad / Quality: 0 original, 1 solo física / physics only, 2 muy baja / very low, 3 media / medium, 4 alta / high.

### Problemas conocidos / Known issues
- Solo hay versión para Linux x86_64. / Linux x86_64 only for now.
- El pelaje del lobo está sin probar y podría cerrar el juego. / Wolf fur is untested and may crash the game.
- La armadura Zora no tiene mechones. / No strands with the Zora armor.
- Por defecto se traza en shaders; con núcleos RT las sombras llegan unos fotogramas tarde. / Shaders by default; with RT cores shadows arrive a few frames late.
- La luz rebotada tiene grano. / Bounce light is grainy.
- El rendimiento no está medido. / GPU performance has not been measured.

- Menú propio por pestañas, con ayuda en cada opción, en inglés y español. / Tabbed settings window with help for every option, in English and Spanish.
