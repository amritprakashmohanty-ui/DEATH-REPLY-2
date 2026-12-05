// DeathReplay core: ring buffer, interpolation, playback, CoD-style killcam, save/load.
// Pure C++17, no game dependencies. Safe to unit test on a desktop.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace dr {

constexpr int   TICKS_PER_SEC = 20;
constexpr int   MAX_SECONDS   = 15;
constexpr int   CAPACITY      = TICKS_PER_SEC * MAX_SECONDS;
constexpr float EYE_HEIGHT    = 1.62f;

// ---------- Data ----------
struct ActorSnap {
    uint64_t id = 0;
    float x = 0, y = 0, z = 0;
    float yaw = 0, pitch = 0;
    float health = 0;
    uint8_t pose = 0;
    bool isProjectile = false;
    bool isPlayer = false;
};

struct Frame {
    uint32_t tick = 0;
    std::vector<ActorSnap> actors;
};

struct HitEvent {
    uint32_t tick = 0;
    uint64_t attackerId = 0;
    float amount = 0;
    int cause = 0;       // game damage-cause enum value
    bool fatal = false;
};

// ---------- Math helpers ----------
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

inline float lerpAngle(float a, float b, float t) {  // degrees, shortest path
    float d = std::fmod(b - a + 540.f, 360.f) - 180.f;
    return a + d * t;
}

inline ActorSnap lerpActor(const ActorSnap& a, const ActorSnap& b, float t) {
    ActorSnap r = b;
    r.x = lerp(a.x, b.x, t);
    r.y = lerp(a.y, b.y, t);
    r.z = lerp(a.z, b.z, t);
    r.yaw = lerpAngle(a.yaw, b.yaw, t);
    r.pitch = lerp(a.pitch, b.pitch, t);
    r.health = lerp(a.health, b.health, t);
    return r;
}

// ---------- Ring buffer ----------
class ReplayBuffer {
    std::array<Frame, CAPACITY> frames_;
    std::vector<HitEvent> hits_;
    int head_ = 0, count_ = 0;
    bool frozen_ = false;
public:
    void push(Frame f) {
        if (frozen_) return;
        frames_[head_] = std::move(f);
        head_ = (head_ + 1) % CAPACITY;
        if (count_ < CAPACITY) count_++;
        // drop hits older than the oldest frame
        if (count_ > 0) {
            uint32_t oldest = at(0).tick;
            hits_.erase(std::remove_if(hits_.begin(), hits_.end(),
                [&](const HitEvent& h) { return h.tick < oldest; }), hits_.end());
        }
    }
    void logHit(const HitEvent& h) { if (!frozen_) hits_.push_back(h); }
    void freeze() { frozen_ = true; }
    void clear() { head_ = count_ = 0; hits_.clear(); frozen_ = false; }

    int  size() const { return count_; }
    bool frozen() const { return frozen_; }
    const Frame& at(int i) const { return frames_[(head_ - count_ + i + CAPACITY * 2) % CAPACITY]; }
    const std::vector<HitEvent>& hits() const { return hits_; }
    float durationSeconds() const { return count_ / float(TICKS_PER_SEC); }
};

// Interpolated world state at a fractional frame index.
inline std::vector<ActorSnap> sampleActors(const ReplayBuffer& buf, float pos) {
    std::vector<ActorSnap> out;
    if (buf.size() == 0) return out;
    pos = std::clamp(pos, 0.f, float(buf.size() - 1));
    int i0 = int(std::floor(pos));
    int i1 = std::min(i0 + 1, buf.size() - 1);
    float t = pos - i0;
    const Frame& a = buf.at(i0);
    const Frame& b = buf.at(i1);
    for (const auto& bs : b.actors) {
        const ActorSnap* as = nullptr;
        for (const auto& s : a.actors) if (s.id == bs.id) { as = &s; break; }
        out.push_back(as ? lerpActor(*as, bs, t) : bs);
    }
    return out;
}

// ---------- Free playback (pause / slow-mo / rewind) ----------
struct Playback {
    float pos = 0;        // fractional frame index
    float speed = 1.f;    // 1 normal, 0.25 slow-mo, negative = rewind
    bool  paused = false;

    void update(float dt, int frameCount) {
        if (paused || frameCount == 0) return;
        pos += speed * dt * TICKS_PER_SEC;
        pos = std::clamp(pos, 0.f, float(frameCount - 1));
    }
    bool atEnd(int frameCount) const { return pos >= frameCount - 1; }
};

// ---------- Camera ----------
struct CamPose { float x = 0, y = 0, z = 0, yaw = 0, pitch = 0; };

// Killer's first-person camera. Falls back to a third-person orbit around the
// victim if the killer was not recorded (out of range / unloaded).
inline CamPose killerCamera(const ReplayBuffer& buf, float pos, uint64_t killerId, uint64_t victimId) {
    auto actors = sampleActors(buf, pos);
    for (auto& a : actors)
        if (a.id == killerId) return { a.x, a.y + EYE_HEIGHT, a.z, a.yaw, a.pitch };
    for (auto& a : actors)
        if (a.id == victimId) {
            float rad = (a.yaw + 180.f) * 3.14159265f / 180.f;
            return { a.x - std::sin(rad) * 3.f, a.y + 2.5f, a.z + std::cos(rad) * 3.f, a.yaw + 180.f, 20.f };
        }
    return {};
}

// ---------- CoD-style killcam ----------
enum class KillcamPhase { Idle, Playing, HitFreeze, FadeOut };

struct KillcamConfig {
    float seconds       = 6.f;   // length of the replay window
    float slowmoLeadIn  = 1.f;   // seconds before the kill where slow-mo ramps in
    float slowmoMin     = 0.25f; // speed at the moment of the kill
    float freezeTime    = 0.6f;  // hold on the killing blow
    float freezeSpeed   = 0.08f;
    float fadeTime      = 0.5f;
};

class Killcam {
public:
    KillcamConfig cfg;
    KillcamPhase phase = KillcamPhase::Idle;
    Playback pb;
    uint64_t killerId = 0, victimId = 0;
    std::string killerName, causeName;

    void begin(const ReplayBuffer& buf, uint64_t killer, uint64_t victim,
               std::string killerNm, std::string causeNm) {
        if (buf.size() == 0) return;
        killerId = killer; victimId = victim;
        killerName = std::move(killerNm); causeName = std::move(causeNm);
        float startFrame = std::max(0.f, float(buf.size() - 1) - cfg.seconds * TICKS_PER_SEC);
        pb = Playback{ startFrame, 1.f, false };
        timer_ = 0;
        phase = KillcamPhase::Playing;
    }

    // Touch "Skip" button or respawn tap.
    void skip() { if (phase != KillcamPhase::Idle) { phase = KillcamPhase::FadeOut; timer_ = 0; } }

    void update(float dt, const ReplayBuffer& buf) {
        const int n = buf.size();
        switch (phase) {
        case KillcamPhase::Idle: return;
        case KillcamPhase::Playing: {
            float framesLeft = (n - 1) - pb.pos;
            float secsLeft = framesLeft / TICKS_PER_SEC;
            float speed = 1.f;
            if (secsLeft < cfg.slowmoLeadIn)  // ease 1.0 -> slowmoMin
                speed = cfg.slowmoMin + (1.f - cfg.slowmoMin) * (secsLeft / cfg.slowmoLeadIn);
            pb.speed = speed;
            pb.update(dt, n);
            if (pb.atEnd(n)) { phase = KillcamPhase::HitFreeze; timer_ = 0; }
            break;
        }
        case KillcamPhase::HitFreeze:
            timer_ += dt;
            if (timer_ >= cfg.freezeTime) { phase = KillcamPhase::FadeOut; timer_ = 0; }
            break;
        case KillcamPhase::FadeOut:
            timer_ += dt;
            if (timer_ >= cfg.fadeTime) { phase = KillcamPhase::Idle; finished_ = true; }
            break;
        }
    }

    CamPose camera(const ReplayBuffer& buf) const { return killerCamera(buf, pb.pos, killerId, victimId); }

    // 0..1 black overlay for the fade at the end.
    float fadeAlpha() const {
        return phase == KillcamPhase::FadeOut ? std::min(1.f, timer_ / cfg.fadeTime) : 0.f;
    }
    // Seconds remaining shown in the banner countdown.
    float secondsRemaining(const ReplayBuffer& buf) const {
        return std::max(0.f, ((buf.size() - 1) - pb.pos) / TICKS_PER_SEC);
    }
    bool active() const { return phase != KillcamPhase::Idle; }
    // True once, after the killcam ends; game should then show the respawn screen.
    bool consumeFinished() { bool f = finished_; finished_ = false; return f; }

private:
    float timer_ = 0;
    bool finished_ = false;
};

// ---------- Save / load (versioned binary) ----------
constexpr uint32_t FILE_MAGIC   = 0x4C505244;  // "DRPL"
constexpr uint32_t FILE_VERSION = 1;

template <class T> inline void wr(std::ofstream& o, const T& v) { o.write(reinterpret_cast<const char*>(&v), sizeof(T)); }
template <class T> inline bool rd(std::ifstream& i, T& v) { return bool(i.read(reinterpret_cast<char*>(&v), sizeof(T))); }

inline bool saveReplay(const ReplayBuffer& buf, const std::string& path,
                       uint64_t killerId, uint64_t victimId,
                       const std::string& killerName, const std::string& causeName) {
    std::ofstream o(path, std::ios::binary);
    if (!o) return false;
    wr(o, FILE_MAGIC); wr(o, FILE_VERSION);
    wr(o, killerId); wr(o, victimId);
    for (const std::string* s : { &killerName, &causeName }) {
        uint16_t len = uint16_t(std::min<size_t>(s->size(), 255));
        wr(o, len); o.write(s->data(), len);
    }
    uint32_t nf = buf.size();
    wr(o, nf);
    for (int i = 0; i < buf.size(); i++) {
        const Frame& f = buf.at(i);
        wr(o, f.tick);
        uint32_t na = f.actors.size();
        wr(o, na);
        for (auto& a : f.actors) wr(o, a);
    }
    uint32_t nh = buf.hits().size();
    wr(o, nh);
    for (auto& h : buf.hits()) wr(o, h);
    return bool(o);
}

struct LoadedReplay {
    std::vector<Frame> frames;
    std::vector<HitEvent> hits;
    uint64_t killerId = 0, victimId = 0;
    std::string killerName, causeName;
};

inline bool loadReplay(const std::string& path, LoadedReplay& out) {
    std::ifstream i(path, std::ios::binary);
    if (!i) return false;
    uint32_t magic = 0, ver = 0;
    if (!rd(i, magic) || !rd(i, ver) || magic != FILE_MAGIC || ver != FILE_VERSION) return false;
    if (!rd(i, out.killerId) || !rd(i, out.victimId)) return false;
    for (std::string* s : { &out.killerName, &out.causeName }) {
        uint16_t len; if (!rd(i, len)) return false;
        s->resize(len); if (!i.read(s->data(), len)) return false;
    }
    uint32_t nf; if (!rd(i, nf) || nf > CAPACITY * 4) return false;
    out.frames.resize(nf);
    for (auto& f : out.frames) {
        uint32_t na; if (!rd(i, f.tick) || !rd(i, na) || na > 100000) return false;
        f.actors.resize(na);
        for (auto& a : f.actors) if (!rd(i, a)) return false;
    }
    uint32_t nh; if (!rd(i, nh) || nh > 100000) return false;
    out.hits.resize(nh);
    for (auto& h : out.hits) if (!rd(i, h)) return false;
    return true;
}

} // namespace dr
