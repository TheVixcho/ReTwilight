# Ajustes de ReTwilight (beta)

Abre **Mods → ReTwilight → Ajustes de ReTwilight**.

## Gráficos

### Ray tracing (beta)

- **Iluminación con ray tracing**: Activa o desactiva todas las sombras y luces trazadas. Mira Núcleos RT más abajo.
- **Rayos/píxel** (1–16): Más rayos dan bordes de sombra más suaves y cuestan más GPU.

### Núcleos RT (beta)

- **Sombras de sol en** (Shaders, Núcleos RT): Núcleos RT usa el hardware de ray tracing mediante Vulkan (Linux, GPU con ray query). Las sombras llegan unos fotogramas tarde. Si no se puede, usa shaders. Las luces y el rebote siempre usan shaders.

### Experimental

- **Reflejos en el suelo (%)** (0–100): Refleja la escena en suelos planos de interiores, alfombras incluidas. 0 lo desactiva. Sin verificar.

## Sombras

### Sol y luna

- **Intensidad de sombra (%)** (0–100): Lo oscuras que son las sombras trazadas.
- **Suavidad** (0–20): Anchura del borde suave de las sombras.
- **Sombras de personajes**: Link, personajes y criaturas proyectan sombras trazadas. Cuesta CPU.

### Ajuste fino

- **Bias** (1–100): Súbelo si las superficies muestran manchas oscuras.
- **Distancia mínima** (0–300): Ignora obstáculos más cercanos que esto. Súbelo si el suelo se sombrea solo.

## Luces

### Luces dinámicas

- **Luces dinámicas (%)** (0–300): Antorchas y efectos iluminan la escena con sombras trazadas. 0 las desactiva.

### Luz indirecta

- **Rebote de luz (%)** (0–300): La luz rebota una vez en paredes y ropa. 0 lo desactiva.
- **Rayos de rebote** (1–24): Más rayos reducen el grano y cuestan más GPU.

## Pelo

### Calidad (beta)

- **Calidad del pelo** (Original, Solo física, Muy baja, Media, Alta): Original: el juego tal cual. Física: se mueve el pelo real. Muy baja añade 4 mechones delanteros, media 6 y alta 10.

### Movimiento

- **Física (%)** (0–300): Cuánto mueven la gravedad y la inercia el pelo. 0 lo deja rígido.
- **Viento (%)** (0–400): Brisa suave en los mechones, más débil en interiores.

### Mechones

- **Largo** (20–250): Largo de los mechones extra. 66 es el valor normal.
- **Rigidez** (0–60): Lo rápido que los mechones vuelven al peinado.

## Avanzado

### Idioma

- **Idioma** (Automático (juego), English, Español): Idioma del menú. Cierra y vuelve a abrir la ventana para aplicarlo.

### Diagnóstico

- **Vista de depuración** (Desactivada, Sombras, Colisión, Obstáculos, Luces, Rebote, Materiales): Muestra lo que ve el trazador. Déjalo desactivado al jugar.
