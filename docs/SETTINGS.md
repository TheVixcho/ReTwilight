# ReTwilight settings (beta)

Open **Mods → ReTwilight → ReTwilight settings**.

## Graphics

### Ray tracing (beta)

- **Ray traced lighting**: Turns all traced shadows and lights on or off. See RT cores below.
- **Rays per pixel** (1–16): More rays give smoother shadow edges and cost more GPU.

### RT cores (beta)

- **Sun shadows run on** (Shaders, RT cores): RT cores uses the ray tracing hardware through Vulkan (Linux, ray query GPUs). Shadows arrive a few frames late. Falls back to shaders if unavailable. Lights and bounce always use shaders.

### Experimental

- **Floor reflections (%)** (0–100): Reflects the scene on flat indoor floors, carpets included. 0 turns it off. Not verified.

## Shadows

### Sun and moon

- **Shadow strength (%)** (0–100): How dark traced shadows are.
- **Softness** (0–20): Width of the soft edge of shadows.
- **Character shadows**: Link, characters and creatures cast traced shadows. Costs CPU.

### Fine tuning

- **Bias** (1–100): Raise it if surfaces show dark speckles.
- **Minimum distance** (0–300): Ignores occluders closer than this. Raise it if the ground shadows itself.

## Lights

### Dynamic lights

- **Dynamic lights (%)** (0–300): Torches and effects light the scene with traced shadows. 0 turns them off.

### Indirect light

- **Light bounce (%)** (0–300): Light bounces once onto walls and clothes. 0 turns it off.
- **Bounce rays** (1–24): More rays mean less grain and more GPU cost.

## Hair

### Quality (beta)

- **Hair quality** (Original, Physics only, Very low, Medium, High): Original: the game as it is. Physics: the real hair moves. Very low adds 4 front locks, medium 6 and high 10.

### Movement

- **Physics (%)** (0–300): How far gravity and inertia move the hair. 0 keeps it rigid.
- **Wind (%)** (0–400): Gentle breeze on the locks, weaker indoors.

### Locks

- **Length** (20–250): Length of the extra locks. 66 is the normal value.
- **Stiffness** (0–60): How quickly the locks return to the hairstyle.

## Advanced

### Language

- **Language** (Automatic (game), English, Español): Menu language. Close and reopen this window to apply.

### Diagnostics

- **Debug view** (Off, Shadows, Collision, Occluders, Lights, Bounce, Materials): Shows what the tracer sees. Leave it off while playing.
