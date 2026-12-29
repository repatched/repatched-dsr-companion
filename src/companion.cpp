#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>
#include <xinput.h>
#include <string>
#include <cstdio>
#include <utility>
#include "log.h"

namespace {
constexpr int   kHotkey      = VK_F5;
constexpr int   kResetKey    = VK_F6;
constexpr DWORD kResetDelay  = 1000;  // long enough parked for the map event to wipe AI state
constexpr int   kMaxMisses   = 2;     // warps that never land before giving up on a knight
constexpr size_t kEntityIdOff = 0x2B0;              // observed in game on 1.03
constexpr float kLeash       = 15.0f;
constexpr float kSwapRange   = 60.0f; // F6 only swaps to knights whose home is this close
constexpr DWORD kLeashGap    = 4000;  // between leash warps, unless he is twice the leash away

// Layout from JKAnderson/DSR-Gadget (DSROffsets.cs)
const char* kWorldChrAob =
    "48 8B 05 ? ? ? ? 48 8B 48 68 48 85 C9 0F 84 ? ? ? ? 48 39 5E 10 0F 84 ? ? ? ? 48";
uintptr_t kMapData = 0x48, kFlags1 = 0x284, kHp = 0x3D8, kMaxHp = 0x3DC, kFlags2 = 0x514;

constexpr uint32_t NoGravity = 0x4000, NoMapHit = 0x10;
constexpr uint32_t NoDead = 0x20, NoDamage = 0x40, NoHit = 0x80, NoAttack = 0x100, NoMove = 0x200;

uintptr_t gBase, gEnd, gWorldChrSlot;

// Reads and writes go through the kernel so a stale pointer fails instead of crashing.
bool ReadMem(uintptr_t a, void* out, size_t n) {
    SIZE_T got = 0;
    return a > 0x10000 && ReadProcessMemory(GetCurrentProcess(), (LPCVOID)a, out, n, &got) && got == n;
}
template <class T> bool Read(uintptr_t a, T& v) { return ReadMem(a, &v, sizeof v); }
template <class T> void Write(uintptr_t a, T v) {
    if (!WriteProcessMemory(GetCurrentProcess(), (LPVOID)a, &v, sizeof v, nullptr))
        Log("write failed at %p (err %lu)", (void*)a, GetLastError());
}
struct Chr { uintptr_t ins, map; float x, y, z, angle; };

bool GetChr(uintptr_t ins, Chr& c) {
    uintptr_t vt = 0, pos = 0;
    c.ins = ins;
    if (!Read(ins, vt) || vt < gBase || vt >= gEnd) return false;
    if (!Read(ins + kMapData, c.map) || !Read(c.map + 0x28, pos)) return false;
    if (!Read(pos + 0x4, c.angle) || !Read(pos + 0x10, c.x) || !Read(pos + 0x14, c.y) || !Read(pos + 0x18, c.z))
        return false;
    return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z);
}

bool IsChr(uintptr_t ins, Chr& c) {
    int hp = 0, max = 0;
    return Read(ins + kMaxHp, max) && max > 0 && max < 1000000 &&
           Read(ins + kHp, hp) && hp >= 0 && hp < 1000000 && GetChr(ins, c);
}

// AABB980..AABB989 on maps 10..18, as placed by repatched_minimal_msb.py
bool IsKnightId(int id) {
    return id >= 1000980 && id <= 1810989 && id % 1000 >= 980 && id % 1000 <= 989;
}

bool IsKnight(uintptr_t ins, Chr& c) {
    int id = 0;
    return Read(ins + kEntityIdOff, id) &&
           IsKnightId(id) && IsChr(ins, c);
}

bool ScanAob() {
    std::vector<int> pat;
    for (const char* p = kWorldChrAob; *p;) {
        if (*p == ' ') { ++p; continue; }
        if (*p == '?') { pat.push_back(-1); ++p; continue; }
        pat.push_back((int)strtol(p, nullptr, 16)); p += 2;
    }
    const uint8_t* b = (const uint8_t*)gBase;
    for (uintptr_t i = 0; i + pat.size() < gEnd - gBase;) {
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery(b + i, &m, sizeof m)) break;
        uintptr_t stop = std::min<uintptr_t>((uintptr_t)m.BaseAddress + m.RegionSize - gBase, gEnd - gBase);
        if (m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            for (; i + pat.size() <= stop; ++i) {
                size_t k = 0;
                while (k < pat.size() && (pat[k] < 0 || b[i + k] == pat[k])) ++k;
                if (k == pat.size()) {
                    int32_t rel; std::memcpy(&rel, b + i + 3, 4);
                    gWorldChrSlot = gBase + i + 7 + rel;
                    Log("AOB WorldChrMan: match=%p slot=%p", (void*)(gBase + i), (void*)gWorldChrSlot);
                    return true;
                }
            }
        }
        i = stop;
    }
    Log("AOB WorldChrMan: NOT FOUND (will retry)");
    return false;
}

// Every object in memory shaped like a ChrIns (module vtable, sane HP, readable position).
std::vector<uintptr_t> FindChrs() {
    std::vector<uintptr_t> found;
    // Own allocation, so the scan can skip it (it holds copies of real characters).
    const size_t kChunk = 1 << 20, kTail = 0x1000;
    static uint8_t* buf = (uint8_t*)VirtualAlloc(nullptr, kChunk, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) return found;
    MEMORY_BASIC_INFORMATION m;
    for (uintptr_t a = 0x10000; VirtualQuery((LPCVOID)a, &m, sizeof m); a = (uintptr_t)m.BaseAddress + m.RegionSize) {
        if (m.BaseAddress == buf || m.State != MEM_COMMIT || m.Type != MEM_PRIVATE || m.Protect != PAGE_READWRITE) continue;
        uintptr_t end = (uintptr_t)m.BaseAddress + m.RegionSize;
        for (uintptr_t at = (uintptr_t)m.BaseAddress; at < end; at += kChunk - kTail) {
            size_t n = std::min<size_t>(kChunk, end - at);
            if (!ReadMem(at, buf, n)) continue;
            for (size_t o = 0; o < kChunk - kTail && o + kMaxHp + 4 <= n; o += 8) {
                uintptr_t vt, fn = 0; int hp, max;
                std::memcpy(&vt, buf + o, 8);
                if (vt < gBase || vt >= gEnd) continue;
                std::memcpy(&hp, buf + o + kHp, 4); std::memcpy(&max, buf + o + kMaxHp, 4);
                if (max <= 0 || max >= 1000000 || hp < 0 || hp >= 1000000) continue;
                Chr c;
                if (Read(vt, fn) && fn >= gBase && fn < gEnd && GetChr(at + o, c)) found.push_back(at + o);
            }
        }
    }
    return found;
}

// Logs the first few access violations anywhere in the process, then lets the game handle them.
LONG CALLBACK OnFault(EXCEPTION_POINTERS* e) {
    static LONG count = 0;
    EXCEPTION_RECORD* r = e->ExceptionRecord;
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && InterlockedIncrement(&count) <= 8)
        Log("ACCESS VIOLATION at %p (game+0x%llX) %s address %p, thread %lu", r->ExceptionAddress,
            (unsigned long long)((uintptr_t)r->ExceptionAddress - gBase),
            r->ExceptionInformation[0] ? "writing" : "reading", (void*)r->ExceptionInformation[1], GetCurrentThreadId());
    return EXCEPTION_CONTINUE_SEARCH;
}
bool GameFocused() {
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

void Warp(const Chr& k, float x, float y, float z, float angle) {
    Write(k.map + 0x110, x); Write(k.map + 0x114, y); Write(k.map + 0x118, z);
    Write(k.map + 0x124, angle);
    Write<uint8_t>(k.map + 0x108, 1);
}
void SetBits(uintptr_t a, uint32_t set, uint32_t clear) {
    uint32_t v;
    if (Read(a, v)) { uint32_t n = (v | set) & ~clear; if (n != v) Write(a, n); }
}
int Hp(uintptr_t ins) { int hp = 0; Read(ins + kHp, hp); return hp; }

// Written by the launcher/patcher as repatched_config.txt.
bool gInfiniteHp = true;
int gCustomHp = 0;   // 0 = leave the game's value

void LoadConfig() {
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string path = exe;
    path = path.substr(0, path.find_last_of("\\/") + 1) + "repatched_config.txt";
    if (FILE* f = std::fopen(path.c_str(), "r")) {
        char line[64];
        while (std::fgets(line, sizeof line, f)) {
            int v;
            if (std::sscanf(line, "infinite_hp=%d", &v) == 1) gInfiniteHp = v != 0;
            if (std::sscanf(line, "hp=%d", &v) == 1) gCustomHp = v < 0 ? 0 : v > 999999 ? 999999 : v;
        }
        std::fclose(f);
    }
    Log("config: infinite_hp=%d hp=%d", gInfiniteHp, gCustomHp);
}

// "protect" = can't die and stays topped up. Never revives a dead character.
void KeepAlive(const Chr& k, bool protect) {
    int max = 0, hp = Hp(k.ins);
    if (hp <= 0 || !Read(k.ins + kMaxHp, max)) return;
    if (gCustomHp && max != gCustomHp) {
        hp = max = gCustomHp;
        Write(k.ins + kHp, hp); Write(k.ins + kMaxHp, max);
    }
    SetBits(k.ins + kFlags2, protect ? NoDead : 0, protect ? 0 : NoDead);
    if (protect && hp != max) Write(k.ins + kHp, max);
}
constexpr float kLift = 0.5f, kFallDrop = 8.0f;
void Summon(const Chr& k, const Chr& p, float lift = kLift) {
    SetBits(k.ins + kFlags1, NoGravity, 0);   // hold him until the warp has landed
    SetBits(k.map + 0x104, 0, NoMapHit);       // floor collision on before he arrives
    SetBits(k.ins + kFlags2, 0, NoHit | NoAttack | NoMove);
    Warp(k, p.x, p.y + lift, p.z, p.angle);   // same X/Z as the player: known solid ground
}
// Despawn: inactive and held far below the player.
void Park(const Chr& k, const Chr& p) {
    SetBits(k.ins + kFlags2, NoHit | NoAttack | NoMove, 0);
    SetBits(k.ins + kFlags1, NoGravity, 0);
    SetBits(k.map + 0x104, NoMapHit, 0);
    Warp(k, p.x, p.y - 500.0f, p.z, p.angle);
}
bool NeedsPark(const Chr& k, const Chr& p) {   // fresh, reloaded, or the player has descended
    uint32_t f = 0;
    return !Read(k.ins + kFlags2, f) || !(f & NoAttack) || p.y - k.y < 250.0f;
}
float Dist(const Chr& a, const Chr& b) {
    float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z);
}
int EntityId(uintptr_t ins) { int id = 0; Read(ins + kEntityIdOff, id); return id; }

struct Knight {
    uintptr_t ins;
    int map;                 // entity_id / 10000, e.g. 101 for m10_01
    DWORD seen;              // when first found
    DWORD parkedAt = 0;
    int id = 0;
    float hx = 0, hy = 0, hz = 0;   // MSB position; activation seems to follow it
    bool failed = false;            // stayed inactive: retry once the player has moved on
    float fx = 0, fy = 0, fz = 0;   // where the player was when it failed
    DWORD failedAt = 0;
    int misses = 0;                 // consecutive warps that never landed
};
// Which map the player is in: the one with the nearest vanilla character/object (exported by the patcher).
struct Point { int map; float x, y, z; };
std::vector<Point> gPoints;

std::vector<Point> gHomes;   // "map" holds the entity ID here

std::vector<Point> LoadFile(const char* name) {
    std::vector<Point> out;
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string path = exe;
    path = path.substr(0, path.find_last_of("\\/") + 1) + name;
    if (FILE* f = std::fopen(path.c_str(), "r")) {
        Point q;
        while (std::fscanf(f, "%d %f %f %f", &q.map, &q.x, &q.y, &q.z) == 4) out.push_back(q);
        std::fclose(f);
    }
    return out;
}

void LoadPoints() {
    gPoints = LoadFile("repatched_map_points.txt");
    gHomes = LoadFile("repatched_knights.txt");
    Log("knight positions: %u", (unsigned)gHomes.size());
    Log("map points: %u%s", (unsigned)gPoints.size(), gPoints.empty() ? "  (RUN THE PATCHER: no companion without them)" : "");
}

// Only maps with a loaded knight compete, so unloaded maps that overlap in space are ignored.
int MapAt(const Chr& p, const std::vector<Knight>& knights, int current) {
    int best = 0; float bestD = 1e30f, currentD = 1e30f;
    for (const Point& q : gPoints) {
        if (std::none_of(knights.begin(), knights.end(), [&](const Knight& n) { return n.map == q.map; })) continue;
        float dx = q.x - p.x, dy = q.y - p.y, dz = q.z - p.z;
        float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d < bestD) { bestD = d; best = q.map; }
        if (q.map == current && d < currentD) currentD = d;
    }
    return currentD - bestD < 3.0f ? current : best;   // don't flicker on a border
}
constexpr uint32_t kInactiveBit = 0x400;  // seen set on a frozen knight
constexpr DWORD kInactiveLimit = 2000;    // it also flickers on just before loading screens
// Step-behind: only when the player pushes into him and gets nowhere.
constexpr float kBlockDist = 1.0f, kBlockDy = 1.0f, kBlockMoved = 0.3f;
constexpr float kFaceCos   = 0.0f;    // anywhere in the front half (within 90 degrees)
constexpr float kStepBack  = 1.5f, kStepLift = 0.05f;
constexpr DWORD kBlockTime = 600, kStepCooldown = 2000, kCombatQuiet = 1500;
struct Spot { float x, y, z; };

using XInputFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
XInputFn gXInput = nullptr;
std::wstring GameDir() {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring s = exe;
    return s.substr(0, s.find_last_of(L"\\/") + 1);
}

// Controller input comes only from Windows' own XInput in System32, by full path, so a mod's
// xinput DLL in the game folder is never loaded or called by us.
void LoadXInput() {
    if (GetFileAttributesW((GameDir() + L"repatched_no_xinput.txt").c_str()) != INVALID_FILE_ATTRIBUTES) {
        Log("XInput disabled by repatched_no_xinput.txt");
        return;
    }
    wchar_t sys[MAX_PATH] = {};
    if (!GetSystemDirectoryW(sys, MAX_PATH)) return;
    for (const wchar_t* dll : {L"\\xinput1_4.dll", L"\\xinput9_1_0.dll"}) {
        HMODULE m = LoadLibraryW((std::wstring(sys) + dll).c_str());
        if (!m) continue;
        gXInput = reinterpret_cast<XInputFn>(reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")));
        if (gXInput) { Log("XInput: System32%ls", dll); return; }
    }
    Log("XInput not found: controller input will not be seen");
}
void ReadInput(bool& moving, bool& fighting) {
    auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    moving = down('W') || down('A') || down('S') || down('D');
    fighting = down(VK_LBUTTON) || down(VK_RBUTTON);
    for (DWORD i = 0; gXInput && i < 4; ++i) {
        XINPUT_STATE st = {};
        if (gXInput(i, &st) != ERROR_SUCCESS) continue;
        float x = st.Gamepad.sThumbLX, y = st.Gamepad.sThumbLY;
        moving = moving || x * x + y * y > 16000.0f * 16000.0f;
        fighting = fighting || (st.Gamepad.wButtons & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) ||
                   st.Gamepad.bRightTrigger > 60 || st.Gamepad.bLeftTrigger > 60;
    }
    if (!GameFocused()) moving = fighting = false;
}

// Learns how the game's yaw maps to world direction by watching the player walk.
// Locks once the samples clearly agree, and never changes again while the game runs.
struct Facing {
    float s[2] = {}, c[2] = {}, weight = 0, offset = 0;
    bool locked = false, mirrored = false;
    void Learn(float yaw, float dx, float dz) {
        if (locked) return;
        float heading = std::atan2(dx, dz);
        for (int m = 0; m < 2; ++m) {   // m = 1: mirrored rotation sense
            float off = heading - (m ? -yaw : yaw);
            s[m] = s[m] * 0.95f + std::sin(off);
            c[m] = c[m] * 0.95f + std::cos(off);
        }
        weight = weight * 0.95f + 1.0f;
        int m = std::hypot(s[1], c[1]) > std::hypot(s[0], c[0]) ? 1 : 0;
        if (weight >= 6.0f && std::hypot(s[m], c[m]) >= 0.9f * weight) {
            locked = true; mirrored = m == 1; offset = std::atan2(s[m], c[m]);
            Log("yaw convention locked: mirrored=%d offset=%.3f rad", mirrored, offset);
        }
    }
    bool Direction(float yaw, float& x, float& z) const {
        if (!locked) return false;
        float a = (mirrored ? -yaw : yaw) + offset;
        x = std::sin(a); z = std::cos(a);
        return true;
    }
};
constexpr DWORD kSettle = 3000;
constexpr DWORD kHoldAfterArrival = 100, kHoldTimeout = 1000;
}  // namespace

void CompanionThread() {
    gBase = (uintptr_t)GetModuleHandleA(nullptr);
    auto nt = (IMAGE_NT_HEADERS*)(gBase + ((IMAGE_DOS_HEADER*)gBase)->e_lfanew);
    DWORD size = nt->OptionalHeader.SizeOfImage;
    gEnd = gBase + size;
    // 1.01 / 1.01.1 / 1.01.2 use the base layout; 1.03 and unknown builds are shifted
    bool old = size == 0x4869400 || size == 0x496BE00 || size == 0x37CB400;
    if (!old) { kMapData += 0x20; kFlags1 += 0x20; kHp += 0x10; kMaxHp += 0x10; kFlags2 += 0x10; }
    Log("---- repatched_companion start: base=%p imageSize=0x%lX layout=%s", (void*)gBase, size, old ? "pre-1.03" : "1.03");

    AddVectoredExceptionHandler(0, OnFault);
    while (!ScanAob()) Sleep(3000);
    Log("full build: F5 = summon / despawn, F6 = hard reset, auto step-behind when body-blocked");
    LoadPoints();
    LoadConfig();
    int currentMap = 0;
    DWORD inactiveSince = 0;
    LoadXInput();
    Facing facing;
    std::vector<Spot> trail;            // where the player has walked: known solid ground
    DWORD blockedSince = 0, lastStep = 0, lastFight = 0, lastNote = 0;
    Spot blockedAt{};
    DWORD holdFor = kHoldAfterArrival, holdLimit = kHoldTimeout;

    std::vector<Knight> knights;
    uintptr_t active = 0, lastPlayer = 0;
    bool summoned = false, wasDown = false, needWarp = false;
    DWORD lastScan = 0, lastWarp = 0;
    uintptr_t held = 0;                 // knight waiting for gravity to be restored
    DWORD heldAt = 0, arrivedAt = 0;
    float tx = 0, ty = 0, tz = 0;       // where he was sent
    bool resetWasDown = false, healNext = false;
    DWORD resetAt = 0;
    uintptr_t avoid = 0;                // F6 swaps away from this knight if another is usable

    for (;; Sleep(50)) {
        bool down = (GetAsyncKeyState(kHotkey) & 0x8000) && GameFocused();
        bool pressed = down && !wasDown;
        wasDown = down;
        bool resetDown = (GetAsyncKeyState(kResetKey) & 0x8000) && GameFocused();
        bool resetPressed = resetDown && !resetWasDown;
        resetWasDown = resetDown;

        uintptr_t world = 0, player = 0; Chr p, k;
        bool loaded = Read(gWorldChrSlot, world) && Read(world + 0x68, player) && GetChr(player, p) && Hp(player) > 0;
        DWORD now = GetTickCount();
        if (pressed) {
            Log("F5 (loaded=%d)", loaded);
            if (loaded) { summoned = !summoned; needWarp = summoned; lastScan = 0; Log("summoned=%d", summoned); }
            if (loaded && summoned) {
                for (Knight& n : knights) n.failed = false;   // a fresh summon tries the nearest again
                if (!knights.empty() && std::none_of(knights.begin(), knights.end(), [](const Knight& n) { return Hp(n.ins) > 0; }))
                    Log("every loaded knight has HP=0: rest at a bonfire to revive them");
            }
        }
        // Restore gravity about 100 ms after he reaches the target (or after a timeout).
        if (held) {
            if (held != active || !IsKnight(held, k)) held = 0;
            else {
                if (!arrivedAt && std::hypot(k.x - tx, k.z - tz) < 1.5f && std::fabs(k.y - ty) < 1.0f) arrivedAt = now;
                if ((arrivedAt && now - arrivedAt >= holdFor) || now - heldAt > holdLimit) {
                    // Gravity stays off if he never arrived and is still far below: he would only fall.
                    if (arrivedAt || ty - k.y <= kFallDrop) SetBits(held + kFlags1, 0, NoGravity);
                    uint32_t f1 = 0; Read(held + kFlags1, f1);
                    uint32_t mf = 0; Read(k.map + 0x104, mf);
                    Log("warp %s pos=%.2f %.2f %.2f flags1=0x%08X mapflags=0x%08X", arrivedAt ? "arrived" : "TIMEOUT", k.x, k.y, k.z, f1, mf);
                    for (Knight& n : knights) {
                        if (n.ins != held) continue;
                        if (arrivedAt) n.misses = 0;
                        else if (holdLimit == kHoldTimeout && ++n.misses >= kMaxMisses) {   // not for step-behind
                            Log("entity=%d is frozen (%d warps never landed): parking him", n.id, n.misses);
                            n.failed = true; n.failedAt = now; n.fx = p.x; n.fy = p.y; n.fz = p.z; n.misses = 0;
                            active = 0; inactiveSince = 0;
                        }
                    }
                    held = 0;
                }
            }
        }

        // Loading screen, death or menu: forget every pointer. "summoned" is kept.
        if (!loaded) { knights.clear(); trail.clear(); active = lastPlayer = avoid = 0; held = 0; continue; }
        if (player != lastPlayer) { knights.clear(); trail.clear(); active = avoid = 0; held = 0; lastPlayer = player; lastScan = 0; Log("new PlayerIns %p", (void*)player); }

        bool moving = false, fighting = false;
        ReadInput(moving, fighting);
        if (fighting) lastFight = now;
        if (trail.empty()) trail.push_back({p.x, p.y, p.z});
        float walked = std::hypot(p.x - trail.back().x, p.z - trail.back().z);
        if (walked >= 0.4f) {   // wiggling in place must not push out good spots
            if (moving && walked < 1.5f && now - lastFight > kCombatQuiet) facing.Learn(p.angle, p.x - trail.back().x, p.z - trail.back().z);
            trail.push_back({p.x, p.y, p.z});
            if (trail.size() > 40) trail.erase(trail.begin());
        }

        // Drop knights whose map unloaded.
        knights.erase(std::remove_if(knights.begin(), knights.end(), [&](const Knight& n) {
            Chr c;
            if (IsKnight(n.ins, c)) return false;
            Log("knight %p unloaded", (void*)n.ins);
            return true;
        }), knights.end());

        if (lastScan == 0 || now - lastScan > 3000) {
            for (uintptr_t i : FindChrs()) {
                if (i == player || !IsKnight(i, k)) continue;
                if (std::none_of(knights.begin(), knights.end(), [&](const Knight& n) { return n.ins == i; })) {
                    Knight n{i, EntityId(i) / 10000, GetTickCount()};
                    n.id = EntityId(i);
                    n.hx = k.x; n.hy = k.y; n.hz = k.z;   // fallback if the file lacks it
                    for (const Point& h : gHomes)
                        if (h.map == n.id) { n.hx = h.x; n.hy = h.y; n.hz = h.z; }
                    knights.push_back(n);
                    Log("knight %p entity=%d HP=%d loaded", (void*)i, n.id, Hp(i));
                }
            }
            lastScan = now = GetTickCount();
        }

        int map = MapAt(p, knights, currentMap);
        if (map != currentMap) {
            currentMap = map;
            Log("player map = %d (player %.1f %.1f %.1f)", map, p.x, p.y, p.z);
        }

        for (Knight& n : knights)
            if (n.failed && (now - n.failedAt > 15000 ||   // may only have been slow to wake
                             std::hypot(p.x - n.fx, p.z - n.fz) + std::fabs(p.y - n.fy) > 25.0f)) n.failed = false;
        auto usable = [&](const Knight& n) {   // never a neighbour map's knight
            return n.map == currentMap && !n.failed && now - n.seen >= kSettle && Hp(n.ins) > 0;
        };
        auto it = std::find_if(knights.begin(), knights.end(), [&](const Knight& n) { return n.ins == active; });
        // A mortal companion who falls ends the summon; bonfires bring him back.
        if (!gInfiniteHp && it != knights.end() && Hp(active) <= 0) {
            Log("companion died: rest at a bonfire, then press F5");
            summoned = false; active = 0;
        }
        if (active && (it == knights.end() || it->map != currentMap || Hp(active) <= 0 || !summoned)) active = 0;

        if (resetPressed) {
            Log("F6 hard reset (summoned=%d)", summoned);
            if (summoned) {
                for (Knight& n : knights) { n.failed = false; n.misses = 0; }
                if (active && IsKnight(active, k)) Park(k, p);
                avoid = active; active = 0; held = 0;
                needWarp = false; healNext = true; resetAt = now;
                inactiveSince = blockedSince = lastWarp = 0;
                lastScan = 0;                   // rescan on the next tick
            }
        }

        if (summoned && !active && now - resetAt >= kResetDelay) {
            float best = 1e30f;   // the one whose home is nearest the player
            for (const Knight& n : knights) {
                float x = n.hx - p.x, y = n.hy - p.y, z = n.hz - p.z, d = std::sqrt(x * x + y * y + z * z);
                if (n.ins != avoid && (!avoid || d < kSwapRange) && usable(n) && d < best) { best = d; active = n.ins; }
            }
            if (!active && avoid)   // nobody else can wake here: the same one, with his AI reset
                for (const Knight& n : knights)
                    if (n.ins == avoid && usable(n)) {
                        float x = n.hx - p.x, y = n.hy - p.y, z = n.hz - p.z;
                        active = n.ins; best = std::sqrt(x * x + y * y + z * z); avoid = 0;
                        Log("no other knight available, reusing entity=%d", n.id);
                    }
            if (active) {
                needWarp = true; inactiveSince = 0;   // avoid stays until F6, reload or fallback
                int max = 0;
                if (healNext && Read(active + kMaxHp, max)) Write(active + kHp, max);
                healNext = false;
                Log("companion = %p entity=%d home %.0f m away", (void*)active, EntityId(active), best);
            }
        }

        for (Knight& n : knights) {
            if (!IsKnight(n.ins, k) || Hp(n.ins) <= 0 || now - n.seen < 1000) continue;
            KeepAlive(k, gInfiniteHp || n.ins != active);   // parked knights are always safe
            if (n.ins == active) {
                uint32_t f1 = 0; Read(n.ins + kFlags1, f1);
                if (!(f1 & kInactiveBit) || needWarp) inactiveSince = 0;   // repeated warps must not reset this
                else if (!inactiveSince) inactiveSince = now;
                else if (now - inactiveSince > kInactiveLimit) {
                    Log("entity=%d INACTIVE flags1=0x%08X, trying another on map %d", n.id, f1, currentMap);
                    n.failed = true; n.failedAt = now; n.fx = p.x; n.fy = p.y; n.fz = p.z;
                    active = 0; inactiveSince = 0;   // parked on the next tick
                    continue;
                }
                bool fell = p.y - k.y > kFallDrop;
                bool tooFar = Dist(k, p) > kLeash;
                bool leashReady = now - lastWarp > kLeashGap || Dist(k, p) > 2 * kLeash;
                if (needWarp || (!held && (fell || (tooFar && leashReady)) && now - lastWarp > 1500)) {
                    Log("warp %p (%s) from y=%.2f to %.2f %.2f %.2f", (void*)n.ins,
                        needWarp ? "summon" : fell ? "fell" : "leash", k.y, p.x, p.y + kLift, p.z);
                    Summon(k, p); needWarp = false; lastWarp = now;
                    held = n.ins; heldAt = now; arrivedAt = 0;
                    holdFor = kHoldAfterArrival; holdLimit = kHoldTimeout;
                    tx = p.x; ty = p.y + kLift; tz = p.z;
                    blockedSince = 0;
                } else {
                    float dx = k.x - p.x, dz = k.z - p.z, gap = std::hypot(dx, dz), fx = 0, fz = 0;
                    bool close = gap < kBlockDist && std::fabs(k.y - p.y) < kBlockDy;
                    bool known = facing.Direction(p.angle, fx, fz);
                    bool towards = !known || (gap > 0.01f && (fx * dx + fz * dz) / gap > kFaceCos);   // unknown never blocks
                    bool pushing = !held && close && towards && moving && now - lastFight > kCombatQuiet;
                    if (moving && gap < 1.5f && now - lastNote > 2000) {   // for tuning
                        Log("near: gap=%.2f dy=%.2f facing=%s playerAttacking=%d", gap, k.y - p.y,
                            !known ? "unknown(allowed)" : towards ? "yes" : "no", now - lastFight <= kCombatQuiet);
                        lastNote = now;
                    }
                    if (!pushing) blockedSince = 0;
                    else if (!blockedSince || std::hypot(p.x - blockedAt.x, p.z - blockedAt.z) >= kBlockMoved) {
                        blockedSince = now; blockedAt = {p.x, p.y, p.z};   // still making progress: restart
                    } else if (now - blockedSince >= kBlockTime && now - lastStep > kStepCooldown) {
                        // Every trail point was walked on, so it is solid floor. First choice: behind the
                        // player. Fallback: any walked point clear of the knight, preferably clear of us too.
                        const Spot* pick = nullptr;
                        for (int pass = 0; pass < 3 && !pick; ++pass)
                            for (auto t = trail.rbegin(); t != trail.rend(); ++t) {
                                float bx = t->x - p.x, bz = t->z - p.z, fromPlayer = std::hypot(bx, bz);
                                if (fromPlayer > 6.0f || std::fabs(t->y - p.y) > kBlockDy) continue;
                                bool ok = pass == 0 ? fromPlayer >= kStepBack && fx * bx + fz * bz <= 0
                                                    : std::hypot(t->x - k.x, t->z - k.z) >= 1.0f &&
                                                          (pass == 2 || fromPlayer >= 0.8f);
                                if (ok) { pick = &*t; break; }
                            }
                        bool stepped = pick != nullptr;
                        if (pick) {
                            Chr to = p; to.x = pick->x; to.y = pick->y; to.z = pick->z;
                            Summon(k, to, kStepLift);
                            held = n.ins; heldAt = now; arrivedAt = 0;
                            holdFor = 0; holdLimit = 300;   // gravity back as soon as he is there
                            tx = to.x; ty = to.y + kStepLift; tz = to.z;
                            lastStep = now; blockedSince = 0;
                            Log("step behind to %.2f %.2f %.2f", to.x, to.y, to.z);
                        }
                        if (!stepped) { Log("blocked, but no walked spot behind to use"); blockedSince = 0; }
                    }
                }
            } else if (NeedsPark(k, p) && now - n.parkedAt > 1000) {
                Park(k, p);
                if (!n.parkedAt) Log("parked %p entity=%d", (void*)n.ins, EntityId(n.ins));
                n.parkedAt = now;
            }
        }
    }
}
