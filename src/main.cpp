// DeathReplay entry point for LeviLauncher (preload-native).
//
// !! The functions in the "GAME BINDINGS" section are PLACEHOLDERS. !!
// Replace them with the real LeviLauncher Preloader API calls (hook install,
// input, mod menu) and with signatures you find in libminecraftpe.so for the
// Minecraft version you target (1.21.80+). See the LeviLaunchroid docs:
// https://github.com/LiteLDev/LeviLaunchroid

#include "replay.h"
#include <chrono>

using namespace dr;

static ReplayBuffer g_buf;
static Killcam      g_kill;
static uint64_t     g_localId = 0;
static uint64_t     g_lastAttacker = 0;
static std::string  g_lastAttackerName = "Unknown";
static std::string  g_lastCauseName    = "Unknown";
static uint32_t     g_tick = 0;

// ===================== GAME BINDINGS (placeholders) =====================
// Fill the frame with the local player and nearby actors from the client level.
static void collectNearbyActors(Frame& out) { (void)out; /* TODO: iterate actors within ~48 blocks */ }
static std::string actorName(uint64_t id)   { (void)id; return "Player"; /* TODO */ }
static std::string causeToString(int cause) { return "Cause " + std::to_string(cause); /* TODO map enum */ }
static void setCameraOverride(const CamPose& p, bool on) { (void)p; (void)on; /* TODO hook camera/view matrix */ }
static void showRespawnScreen()             { /* TODO call the game's normal death-screen path */ }
static void drawKillcamUi(const Killcam& k, const ReplayBuffer& b) { (void)k; (void)b; /* TODO banner, Skip button, fade */ }
static void installHooks()                  { /* TODO: hook tick, hurt, death, camera, render via Hook API */ }
// ========================================================================

// Called every client tick (20 Hz) by the tick hook.
void onClientTick() {
    g_tick++;
    if (g_kill.active()) return;           // do not record during the killcam
    Frame f; f.tick = g_tick;
    collectNearbyActors(f);
    g_buf.push(std::move(f));
}

// Called by the hurt/damage hook for the LOCAL player.
void onLocalPlayerHurt(uint64_t attackerId, float amount, int cause, bool fatal) {
    if (g_kill.active()) return;
    g_buf.logHit({ g_tick, attackerId, amount, cause, fatal });
    g_lastAttacker = attackerId;
    g_lastAttackerName = actorName(attackerId);
    g_lastCauseName = causeToString(cause);
}

// Called by the death hook, BEFORE the death screen appears.
// Return true to delay the death screen so the killcam can play.
bool onLocalPlayerDeath() {
    g_buf.freeze();
    g_kill.begin(g_buf, g_lastAttacker, g_localId, g_lastAttackerName, g_lastCauseName);
    return g_kill.active();
}

// Called every rendered frame with delta time in seconds.
void onRenderFrame(float dt) {
    if (!g_kill.active()) return;
    g_kill.update(dt, g_buf);
    setCameraOverride(g_kill.camera(g_buf), true);
    drawKillcamUi(g_kill, g_buf);
    if (g_kill.consumeFinished()) {
        setCameraOverride({}, false);
        g_buf.clear();
        showRespawnScreen();
    }
}

// Touch "Skip" button.
void onSkipPressed() { g_kill.skip(); }

// Touch "Save clip" button.
void onSaveClipPressed() {
    saveReplay(g_buf, "/sdcard/games/DeathReplay/last.drpl",
               g_kill.killerId, g_kill.victimId, g_kill.killerName, g_kill.causeName);
}

// Preloader entry point: check the Levi docs for the exact required symbol name.
extern "C" __attribute__((visibility("default"))) void mod_init() {
    installHooks();
}
