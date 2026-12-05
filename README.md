# DeathReplay for LeviLauncher

CoD-style killcam: replays the last ~6s from the killer's view with slow-mo on the
final hit, a Skip button, optional clip saving, and a 15s ring buffer underneath.

- `src/replay.h`  : tested core logic (buffer, interpolation, killcam, save/load)
- `src/main.cpp`  : mod entry + hook callbacks; the "GAME BINDINGS" are placeholders

## To finish
1. Install hooks via the LeviLauncher Preloader Hook API (client tick, local-player
   hurt, local-player death, camera/view matrix, render).
2. Fill in `collectNearbyActors`, `actorName`, `causeToString`.
3. Build with the Android NDK (see CMakeLists.txt), check manifest format against
   an existing Levi mod, add the .so in LeviLauncher.
4. Find signatures in libminecraftpe.so for your Minecraft version (1.21.80+).
