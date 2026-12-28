# Notas de parche / Patch notes

## ReTwilight 0.1.0 (beta)

Primera versión pública. / First public release.

- Todo desactivado por defecto: se activa desde los ajustes. / Everything is off by default; enable it in the settings.

### Iluminación con ray tracing (beta) / Ray traced lighting (beta)
- Sombras de sol y luna con ray tracing, incluidas las de los personajes. / Ray traced sun and moon shadows, characters included.
- Luces dinámicas con sombras trazadas y un rebote de luz. / Dynamic lights with traced shadows and one light bounce.
- Reflejos experimentales solo en espejos. / Experimental reflections, on mirrors only.
- Oclusión ambiental con ray tracing. / Ray traced ambient occlusion.
- Las ventanas con haz de luz iluminan el interior. / Windows with light shafts light the room.
- Sombras suaves. / Soft shadows.
- En interiores se traza la geometría visible. / Indoors the visible geometry is traced.
- Modo núcleos RT (beta, desactivado) para las sombras de sol y luna, vía Vulkan. / RT cores mode (beta, off) for sun and moon shadows, through Vulkan.

### Pelo de Link (beta) / Link's hair (beta)
- Gravedad e inercia en el pelo original (sin gorro). / Gravity and inertia on the original hair (cap off).
- Mechones adicionales: 4 delanteros, 6 o 10 según la calidad. / Extra locks: 4 front ones, 6 or 10 by quality.
- Brisa suave, más débil en interiores. / Gentle breeze, weaker indoors.
- Pelaje del lobo con física: lomo, melena y cola, con altura de melena ajustable. / Wolf fur with physics: back, mane and tail, with adjustable mane height.
- Calidad / Quality: 0 original, 1 solo física / physics only, 2 muy baja / very low, 3 media / medium, 4 alta / high.

### Problemas conocidos / Known issues
- Solo probado en juego en Linux x86_64. / Only tested in game on Linux x86_64.
- La melena del lobo aún puede verse como plumas. / The wolf's mane can still look like feathers.
- La armadura Zora no tiene mechones. / No strands with the Zora armor.
- Por defecto se traza en shaders; con núcleos RT las sombras llegan unos fotogramas tarde. / Shaders by default; with RT cores shadows arrive a few frames late.
- La luz rebotada tiene grano. / Bounce light is grainy.
- El rendimiento no está medido. / GPU performance has not been measured.

- Menú propio por pestañas, con ayuda en cada opción, en inglés y español. / Tabbed settings window with help for every option, in English and Spanish.
