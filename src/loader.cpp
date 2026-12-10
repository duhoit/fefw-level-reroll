// Standalone loader for reroll_plugin.nro (Fire Emblem: Fortune's Weave 1.1.0).
//
// Replaces FEFW_RuntimePatcher. Instead of code in main's text padding (which
// the 60 FPS / BirdStar / TheaterStar mods also use), this module is loaded by
// rtld as subsdk9 and redirects three entries of main's GOT
// (nn::hid::GetNpadState for Handheld / JoyDual / FullKey). Main's code is not
// changed at all. Each poll records the pressed buttons; once per frame the
// plugin's frame callback runs, exactly as under the RuntimePatcher.
//
// The plugin is linked in unchanged (see plugin.s). It gets the subset of the
// RuntimePatcher plugin API v2 it uses:
//   +0x00 u32 version (2)   +0x04 u32 size   +0x08 main base
//   +0x10 log(fmt, ...)     +0x20 add_frame_callback(fn, user)
//   +0x48 is_readable(addr, size)   +0x50 register_mid_hook(name, fn, user)
//   +0x60 get_buttons()
// Mid hooks report "not available"; the plugin then scans the game's process
// list itself. That is also what it did under the RuntimePatcher on Lichii.
#include <cstdarg>
#include <cstddef>
#include <cstdint>

using u8 = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s64 = int64_t;

extern "C" char __plugin_base[];

// GCC may emit calls to these even when freestanding; this module imports nothing.
extern "C" void* memset(void* d, int c, size_t n) {
    auto* p = static_cast<unsigned char*>(d);
    while (n--) *p++ = static_cast<unsigned char>(c);
    return d;
}
extern "C" void* memcpy(void* d, const void* s, size_t n) {
    auto* p = static_cast<unsigned char*>(d);
    auto* q = static_cast<const unsigned char*>(s);
    while (n--) *p++ = *q++;
    return d;
}

namespace {

// ---- game layout (update 1.1.0, build DB93B0125F4850601D61C3EDDE012F8EB2ECFE77) ----
constexpr u64 kPlt[3] = {0x1a426c0, 0x1a426d0, 0x1a426e0};  // GetNpadState Handheld, JoyDual, FullKey
constexpr const char* kPltName[3] = {"Handheld", "JoyDual", "FullKey"};
constexpr u64 kCheckOff = 0x188bd30;     // known instruction in main: mov w0, #0xa
constexpr u32 kCheckInsn = 0x52800140;
constexpr u64 kPluginMainOff = 0x90;     // fefw_plugin_main in the NRO
constexpr u32 kPluginMainInsn = 0xb40000e0;  // cbz x0, ...
constexpr u64 kFrameTicks = 19200000 / 120;   // 8.3 ms: one dispatch per game frame

// ---- svc ----
struct MemInfo {
    u64 addr, size;
    u32 type, attr, perm, ipc, dev, pad;
};

u32 QueryMemory(MemInfo* mi, u64 addr) {
    register u64 x0 asm("x0") = reinterpret_cast<u64>(mi);
    register u64 x1 asm("x1");
    register u64 x2 asm("x2") = addr;
    asm volatile("svc 0x6" : "+r"(x0), "=r"(x1), "+r"(x2)::"x3", "x4", "x5", "x6", "x7", "memory");
    return static_cast<u32>(x0);
}

u64 SystemTick() {
    register u64 x0 asm("x0");
    asm volatile("svc 0x1e" : "=r"(x0)::"x1", "x2", "x3", "x4", "x5", "x6", "x7", "memory");
    return x0;
}

void DebugOut(const char* s, u64 len) {
    register const char* x0 asm("x0") = s;
    register u64 x1 asm("x1") = len;
    asm volatile("svc 0x27" : "+r"(x0), "+r"(x1)::"x2", "x3", "x4", "x5", "x6", "x7", "memory");
}

// ---- minimal printf (covers every format the plugin uses) ----
struct Out {
    char* p;
    char* end;
    void Put(char c) {
        if (p < end) *p++ = c;
    }
};

void PutNum(Out& o, u64 v, bool neg, unsigned base, bool upper, int width, bool zero, bool left,
            char sign) {
    char tmp[24];
    int n = 0;
    const char* dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        tmp[n++] = dig[v % base];
        v /= base;
    } while (v);
    char s = neg ? '-' : sign;
    int len = n + (s ? 1 : 0);
    if (!left && !zero)
        for (; len < width; ++len) o.Put(' ');
    if (s) o.Put(s);
    if (!left && zero)
        for (; len < width; ++len) o.Put('0');
    while (n) o.Put(tmp[--n]);
    for (; len < width; ++len) o.Put(' ');
}

void VFormat(Out& o, const char* f, va_list ap) {
    for (; *f; ++f) {
        if (*f != '%') {
            o.Put(*f);
            continue;
        }
        ++f;
        bool left = false, zero = false;
        char sign = 0;
        for (;; ++f) {
            if (*f == '-') left = true;
            else if (*f == '0') zero = true;
            else if (*f == '+') sign = '+';
            else if (*f == ' ') { if (!sign) sign = ' '; }
            else if (*f == '#') {}
            else break;
        }
        int width = 0;
        if (*f == '*') {
            width = va_arg(ap, int);
            ++f;
        } else {
            while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        }
        int prec = -1;
        if (*f == '.') {
            ++f;
            prec = 0;
            if (*f == '*') {
                prec = va_arg(ap, int);
                ++f;
            } else {
                while (*f >= '0' && *f <= '9') prec = prec * 10 + (*f++ - '0');
            }
        }
        int lng = 0;  // 0 int, 1 long/long long/size_t
        while (*f == 'l' || *f == 'h' || *f == 'z' || *f == 'j' || *f == 't') {
            if (*f != 'h') lng = 1;
            ++f;
        }
        switch (*f) {
            case 'd':
            case 'i': {
                s64 v = lng ? va_arg(ap, s64) : va_arg(ap, int);
                PutNum(o, v < 0 ? 0 - static_cast<u64>(v) : static_cast<u64>(v), v < 0, 10, false,
                       width, zero, left, sign);
                break;
            }
            case 'u':
            case 'x':
            case 'X':
            case 'o': {
                u64 v = lng ? va_arg(ap, u64) : va_arg(ap, unsigned);
                unsigned base = *f == 'u' ? 10 : *f == 'o' ? 8 : 16;
                PutNum(o, v, false, base, *f == 'X', width, zero, left, 0);
                break;
            }
            case 'p': {
                u64 v = reinterpret_cast<u64>(va_arg(ap, void*));
                o.Put('0');
                o.Put('x');
                PutNum(o, v, false, 16, false, width > 2 ? width - 2 : 0, zero, left, 0);
                break;
            }
            case 's': {
                const char* s = va_arg(ap, const char*);
                if (!s) s = "(null)";
                int n = 0;
                while (s[n] && (prec < 0 || n < prec)) ++n;
                if (!left)
                    for (int i = n; i < width; ++i) o.Put(' ');
                for (int i = 0; i < n; ++i) o.Put(s[i]);
                if (left)
                    for (int i = n; i < width; ++i) o.Put(' ');
                break;
            }
            case 'c':
                o.Put(static_cast<char>(va_arg(ap, int)));
                break;
            case '%':
                o.Put('%');
                break;
            case 0:
                return;
            default:
                o.Put('%');
                o.Put(*f);
                break;
        }
    }
}

void Log(const char* prefix, const char* fmt, va_list ap) {
    char buf[768];
    Out o{buf, buf + sizeof(buf) - 1};
    for (const char* p = prefix; *p; ++p) o.Put(*p);
    VFormat(o, fmt, ap);
    *o.p = 0;
    DebugOut(buf, static_cast<u64>(o.p - buf));
}

void LdrLog(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Log("[REROLL-LDR] ", fmt, ap);
    va_end(ap);
}

// ---- RuntimePatcher API v2 subset ----
using FrameFn = void (*)(void* user, u64 frame);
struct Callback {
    FrameFn fn;
    void* user;
};

struct RpApi {
    u32 version;
    u32 size;
    u64 main_base;
    void* fn[30];  // +0x10 ... +0xF8
};
static_assert(offsetof(RpApi, fn) == 0x10);

RpApi g_api;
Callback g_cb[8];
int g_cbCount;

using GetStateFn = void (*)(void* state, const u32* id);
GetStateFn g_orig[3];

bool g_ready;          // hooks installed
bool g_pluginStarted;
bool g_inCallback;
u64 g_acc;             // buttons seen since the last dispatch
u64 g_buttons;         // buttons the plugin sees this frame
u64 g_lastTick;
u64 g_frame;

void ApiLog(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Log("[FEFW] ", fmt, ap);
    va_end(ap);
}

int ApiAddFrameCallback(FrameFn fn, void* user) {
    if (!fn || g_cbCount >= 8) return 0;
    g_cb[g_cbCount++] = {fn, user};
    return 1;
}

bool ApiIsReadable(u64 addr, u64 size) {
    if (!addr) return false;
    u64 end = addr + (size ? size : 1);
    if (end < addr) return false;
    for (u64 a = addr; a < end;) {
        MemInfo mi{};
        if (QueryMemory(&mi, a) != 0) return false;
        if (mi.type == 0 || (mi.perm & 1) == 0) return false;
        u64 next = mi.addr + mi.size;
        if (next <= a) return false;
        a = next;
    }
    return true;
}

int ApiRegisterMidHook(const char*, void*, void*) { return 0; }  // not available -> plugin scans

u64 ApiGetButtons() { return g_buttons; }

u64 ApiStub() { return 0; }

void StartPlugin() {
    g_pluginStarted = true;
    auto* entry = __plugin_base + kPluginMainOff;
    if (*reinterpret_cast<u32*>(entry) != kPluginMainInsn) {
        LdrLog("plugin entry check failed, plugin not started");
        return;
    }
    int rc = reinterpret_cast<int (*)(RpApi*)>(entry)(&g_api);
    LdrLog("plugin reroll_plugin started, fefw_plugin_main -> %d", rc);
}

constexpr u64 kButtonR = 1u << 7;
constexpr u64 kButtonZL = 1u << 8;

void OnPoll(void* state) {
    if (!state) return;
    u64& buttons = *reinterpret_cast<u64*>(static_cast<u8*>(state) + 8);
    u64 real = buttons;
    // The level-up screen closes on R, so the game must not see R while ZL is
    // held: ZL + R rerolls and the screen stays open for the next reroll.
    if (real & kButtonZL) buttons = real & ~kButtonR;
    if (g_inCallback) return;
    g_acc |= real;
    u64 now = SystemTick();
    if (now - g_lastTick < kFrameTicks) return;
    g_inCallback = true;
    if (!g_pluginStarted) StartPlugin();
    g_buttons = g_acc;
    g_acc = 0;
    g_lastTick = now;
    ++g_frame;
    for (int i = 0; i < g_cbCount; ++i) g_cb[i].fn(g_cb[i].user, g_frame);
    g_inCallback = false;
}

// ---- level-up quote: wait for A afterwards ----
// The level-up sequence (vtable kLvlVtable) runs a proc script: label 3 loops
// Update, which in state 5 jumps to label 4 if the unit has a quote, else to
// label 6 (close) on A. Label 4 shows the quote bubble and falls through to
// label 5 and on to close, so with auto-advance on the screen closes by itself.
// Label 5's wait call (vtable slot 0x188, only this class's vtable) is
// replaced: clear the quote and jump back to label 3, which waits for A.
constexpr u64 kLvlVtable = 0x20f7320;
constexpr u64 kLvlSlot = kLvlVtable + 0x188;
constexpr u64 kLvlSlotDefault = 0x139df70;  // base "wait" helper
constexpr u64 kLvlUpdateCheck = 0x177c1e0;  // mov w8, #4 (goto quote label) in Update
constexpr u32 kLvlUpdateInsn = 0x52800088;

void LevelUpAfterQuote(u8* self) {
    // libc++ std::string at +0x348: bit0 of byte 0 marks the long form.
    u8* quote = self + 0x348;
    if (quote[0] & 1) {
        *reinterpret_cast<u64*>(quote + 8) = 0;
        **reinterpret_cast<char**>(quote + 0x10) = 0;
    } else {
        quote[0] = 0;
        quote[1] = 0;
    }
    // Same jump as Update's: entries are 0x40 bytes, type 2 = label (id at +0x20), 0 = end.
    for (u8* e = *reinterpret_cast<u8**>(self + 8); e && *e; e += 0x40) {
        if (*e == 2 && *reinterpret_cast<u32*>(e + 0x20) == 3) {
            *reinterpret_cast<u8**>(self + 0x10) = e;
            *reinterpret_cast<uint16_t*>(self + 0x88) &= ~0x80;
            return;
        }
    }
}

void InstallQuoteWait(u64 main) {
    u64 slot = main + kLvlSlot;
    MemInfo mi{};
    if (*reinterpret_cast<u32*>(main + kLvlUpdateCheck) != kLvlUpdateInsn ||
        QueryMemory(&mi, slot) != 0 || (mi.perm & 3) != 3 ||
        *reinterpret_cast<u64*>(slot) != main + kLvlSlotDefault) {
        LdrLog("level-up quote wait not installed (unexpected code or slot 0x%llx perm=%u)",
               kLvlSlot, mi.perm);
        return;
    }
    *reinterpret_cast<u64*>(slot) = reinterpret_cast<u64>(&LevelUpAfterQuote);
    LdrLog("level-up quote wait installed (screen closes only on A)");
}

template <int I>
void HookGetState(void* state, const u32* id) {
    g_orig[I](state, id);
    OnPoll(state);
}

constexpr GetStateFn kHooks[3] = {HookGetState<0>, HookGetState<1>, HookGetState<2>};

// Finds main by its known instruction; rtld loads rtld, main, subsdk*, sdk as
// static code regions.
u64 FindMain() {
    u64 addr = 0;
    for (int guard = 0; guard < 4096; ++guard) {
        MemInfo mi{};
        if (QueryMemory(&mi, addr) != 0) break;
        if (mi.type == 3 && mi.perm == 5 && mi.size > kCheckOff + 4 &&
            *reinterpret_cast<u32*>(mi.addr + kCheckOff) == kCheckInsn)
            return mi.addr;
        u64 next = mi.addr + mi.size;
        if (next <= addr) break;
        addr = next;
    }
    return 0;
}

// Decodes "adrp x16, page; ldr x17, [x16, #off]" of a PLT stub; returns the
// GOT slot address or 0.
u64 PltGotSlot(u64 pc) {
    u32 i0 = *reinterpret_cast<u32*>(pc);
    u32 i1 = *reinterpret_cast<u32*>(pc + 4);
    if ((i0 & 0x9f00001f) != 0x90000010 || (i1 & 0xffc003ff) != 0xf9400211) return 0;
    s64 imm = static_cast<s64>((((i0 >> 5) & 0x7ffff) << 2) | ((i0 >> 29) & 3));
    imm = (imm << 43) >> 43;  // sign-extend 21 bits
    u64 page = (pc & ~0xfffull) + static_cast<u64>(imm << 12);
    return page + ((i1 >> 10) & 0xfff) * 8;
}

// ---- ELF dynamic info of loaded modules (to resolve lazily bound imports) ----
struct Sym {
    u32 name;
    u8 info, other;
    uint16_t shndx;
    u64 value, size;
};
struct Rela {
    u64 offset, info;
    s64 addend;
};
struct Module {
    u64 base = 0;
    const Sym* symtab = nullptr;
    const char* strtab = nullptr;
    const u32* hash = nullptr;
    const u32* gnuhash = nullptr;
    const Rela* jmprel = nullptr;
    u64 jmprelSize = 0;
};

bool StrEq(const char* a, const char* b) {
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

bool Contains(const char* s, const char* sub) {
    for (; *s; ++s) {
        const char *a = s, *b = sub;
        while (*a && *b && *a == *b) ++a, ++b;
        if (!*b) return true;
    }
    return false;
}

bool ParseModule(u64 base, Module& m) {
    if (!ApiIsReadable(base, 8)) return false;
    u64 mod0 = base + *reinterpret_cast<u32*>(base + 4);
    if (!ApiIsReadable(mod0, 8) || *reinterpret_cast<u32*>(mod0) != 0x30444f4d) return false;  // "MOD0"
    u64 dyn = mod0 + static_cast<s64>(*reinterpret_cast<int32_t*>(mod0 + 4));
    m = Module{};
    m.base = base;
    auto ptr = [base](u64 v) { return v >= base ? v : base + v; };
    for (auto* d = reinterpret_cast<const s64*>(dyn); d[0] != 0; d += 2) {
        u64 v = static_cast<u64>(d[1]);
        switch (d[0]) {
            case 4: m.hash = reinterpret_cast<const u32*>(ptr(v)); break;
            case 5: m.strtab = reinterpret_cast<const char*>(ptr(v)); break;
            case 6: m.symtab = reinterpret_cast<const Sym*>(ptr(v)); break;
            case 23: m.jmprel = reinterpret_cast<const Rela*>(ptr(v)); break;
            case 2: m.jmprelSize = v; break;
            case 0x6ffffef5: m.gnuhash = reinterpret_cast<const u32*>(ptr(v)); break;
        }
    }
    return m.symtab && m.strtab;
}

u32 SymbolCount(const Module& m) {
    if (m.hash) return m.hash[1];
    if (!m.gnuhash) return 0;
    u32 nbuckets = m.gnuhash[0], symoffset = m.gnuhash[1], bloomSize = m.gnuhash[2];
    const u32* buckets = m.gnuhash + 4 + bloomSize * 2;
    const u32* chain = buckets + nbuckets;
    u32 last = 0;
    for (u32 i = 0; i < nbuckets; ++i)
        if (buckets[i] > last) last = buckets[i];
    if (last < symoffset) return symoffset;
    while ((chain[last - symoffset] & 1) == 0) ++last;
    return last + 1;
}

u64 FindDefined(const Module& m, const char* name) {
    u32 n = SymbolCount(m);
    for (u32 i = 1; i < n; ++i) {
        const Sym& s = m.symtab[i];
        if (s.shndx != 0 && s.value != 0 && StrEq(m.strtab + s.name, name)) return m.base + s.value;
    }
    return 0;
}

// Name of the symbol main imports through the GOT slot at main+off.
const char* ImportNameForSlot(const Module& main, u64 off) {
    if (!main.jmprel) return nullptr;
    for (u64 i = 0; i < main.jmprelSize / sizeof(Rela); ++i)
        if (main.jmprel[i].offset == off) return main.strtab + main.symtab[main.jmprel[i].info >> 32].name;
    return nullptr;
}

// Looks the symbol up in every other code module (subsdk*, sdk).
u64 ResolveElsewhere(u64 mainBase, const char* name) {
    u64 self = reinterpret_cast<u64>(&__plugin_base) & ~0xfffull;
    u64 addr = 0;
    for (int guard = 0; guard < 4096; ++guard) {
        MemInfo mi{};
        if (QueryMemory(&mi, addr) != 0) break;
        bool ours = self >= mi.addr && self < mi.addr + mi.size;
        Module m;
        if (mi.type == 3 && mi.perm == 5 && mi.addr != mainBase && !ours && ParseModule(mi.addr, m)) {
            u64 v = FindDefined(m, name);
            if (v) return v;
        }
        u64 next = mi.addr + mi.size;
        if (next <= addr) break;
        addr = next;
    }
    return 0;
}

}  // namespace

extern "C" __attribute__((visibility("default"))) void reroll_loader_init() {
    static bool done;
    if (done) return;
    done = true;

    LdrLog("Level-Up Reroll standalone loader (no RuntimePatcher) starting");
    u64 main = FindMain();
    if (!main) {
        LdrLog("main not found or not game version 1.1.0 - nothing done");
        return;
    }
    Module mainMod;
    if (!ParseModule(main, mainMod)) {
        LdrLog("main's dynamic section not readable - nothing done");
        return;
    }
    u64 slots[3];
    for (int i = 0; i < 3; ++i) {
        u64 pc = main + kPlt[i];
        if ((*reinterpret_cast<u32*>(pc) >> 26) == 0x5) {
            LdrLog("PLT %s is already hooked (FEFW_RuntimePatcher still enabled?) - nothing done",
                   kPltName[i]);
            return;
        }
        u64 slot = PltGotSlot(pc);
        MemInfo mi{};
        if (!slot || QueryMemory(&mi, slot) != 0 || (mi.perm & 3) != 3) {
            LdrLog("GOT slot for %s not found or not writable (slot=0x%llx perm=%u) - nothing done",
                   kPltName[i], slot, mi.perm);
            return;
        }
        // main binds imports lazily: the slot may still point at main's PLT
        // resolver, so look the real function up by the imported name.
        const char* name = ImportNameForSlot(mainMod, slot - main);
        if (!name || !Contains(name, "GetNpadState") || !Contains(name, kPltName[i])) {
            LdrLog("GOT slot 0x%llx imports '%s', expected GetNpadState %s - nothing done",
                   slot - main, name ? name : "?", kPltName[i]);
            return;
        }
        u64 target = ResolveElsewhere(main, name);
        LdrLog("%s: %s -> 0x%llx", kPltName[i], name, target);
        if (!ApiIsReadable(target, 4)) {
            LdrLog("GetNpadState %s target 0x%llx not readable - nothing done", kPltName[i], target);
            return;
        }
        slots[i] = slot;
        g_orig[i] = reinterpret_cast<GetStateFn>(target);
    }

    g_api.version = 2;
    g_api.size = sizeof(RpApi);
    g_api.main_base = main;
    for (auto& f : g_api.fn) f = reinterpret_cast<void*>(&ApiStub);
    g_api.fn[(0x10 - 0x10) / 8] = reinterpret_cast<void*>(&ApiLog);
    g_api.fn[(0x20 - 0x10) / 8] = reinterpret_cast<void*>(&ApiAddFrameCallback);
    g_api.fn[(0x48 - 0x10) / 8] = reinterpret_cast<void*>(&ApiIsReadable);
    g_api.fn[(0x50 - 0x10) / 8] = reinterpret_cast<void*>(&ApiRegisterMidHook);
    g_api.fn[(0x60 - 0x10) / 8] = reinterpret_cast<void*>(&ApiGetButtons);

    for (int i = 0; i < 3; ++i) *reinterpret_cast<u64*>(slots[i]) = reinterpret_cast<u64>(kHooks[i]);
    g_ready = true;
    InstallQuoteWait(main);
    LdrLog("main @ 0x%llx, GetNpadState hooks set (GOT 0x%llx/0x%llx/0x%llx); plugin starts on first frame",
           main, slots[0] - main, slots[1] - main, slots[2] - main);
}

// Fallback in case rtld runs .init_array instead of DT_INIT (the guard makes a
// second call harmless).
__attribute__((section(".init_array"), used)) static void (*const s_init)() = reroll_loader_init;
