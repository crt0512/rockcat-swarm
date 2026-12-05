// see kb_lua.h. what a script gets to work with is written down in docs/lua-effects.md

#include "kb_lua.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

#include <dlfcn.h>
#include <sys/stat.h>

namespace {

struct lua_State;
using lua_CFunction = int (*)(lua_State *);
using lua_Hook = void (*)(lua_State *, void *);

// the handful of calls needed, looked up by name. 5.1 (and luajit) and the later ones differ in a few of them
struct api {
    void *lib = nullptr;
    bool old = false; // 5.1 / luajit
    lua_State *(*newstate)() = nullptr;
    void (*openlibs)(lua_State *) = nullptr;
    void (*close)(lua_State *) = nullptr;
    int (*loadfilex)(lua_State *, const char *, const char *) = nullptr;
    int (*loadfile)(lua_State *, const char *) = nullptr;
    int (*pcallk)(lua_State *, int, int, int, long, void *) = nullptr;
    int (*pcall)(lua_State *, int, int, int) = nullptr;
    void (*settop)(lua_State *, int) = nullptr;
    int (*gettop)(lua_State *) = nullptr;
    void (*pushnumber)(lua_State *, double) = nullptr;
    void (*pushboolean)(lua_State *, int) = nullptr;
    void (*pushnil)(lua_State *) = nullptr;
    void (*pushcclosure)(lua_State *, lua_CFunction, int) = nullptr;
    void (*setglobal)(lua_State *, const char *) = nullptr;
    void (*getglobal)(lua_State *, const char *) = nullptr;
    void (*setfield)(lua_State *, int, const char *) = nullptr;
    void (*getfield)(lua_State *, int, const char *) = nullptr;
    void (*createtable)(lua_State *, int, int) = nullptr;
    void (*rawseti)(lua_State *, int, long long) = nullptr;
    double (*tonumberx)(lua_State *, int, int *) = nullptr;
    double (*tonumber)(lua_State *, int) = nullptr;
    int (*toboolean)(lua_State *, int) = nullptr;
    const char *(*tolstring)(lua_State *, int, size_t *) = nullptr;
    int (*type)(lua_State *, int) = nullptr;
    void (*sethook)(lua_State *, lua_Hook, int, int) = nullptr;
    int (*error)(lua_State *, const char *, ...) = nullptr;

    void set_global(lua_State *L, const char *name) const { old ? setfield(L, -10002, name) : setglobal(L, name); }
    void get_global(lua_State *L, const char *name) const { old ? getfield(L, -10002, name) : getglobal(L, name); }
    int call(lua_State *L, int args, int results) const { return old ? pcall(L, args, results, 0) : pcallk(L, args, results, 0, 0, nullptr); }
    double number(lua_State *L, int at) const { return old ? tonumber(L, at) : tonumberx(L, at, nullptr); }
};

const api *lua_api()
{
    static api a;
    static std::once_flag once;
    std::call_once(once, [] {
        static const char *const names[] = {"liblua5.4.so.0", "liblua.so.5.4", "liblua5.3.so.0", "liblua.so.5.3", "liblua5.2.so.0",
                                            "liblua.so.5.2",  "libluajit-5.1.so.2", "liblua5.1.so.0", "liblua.so.5.1"};
        for (const char *name : names) {
            void *lib = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (!lib)
                continue;
            api n;
            n.lib = lib;
            auto sym = [lib](const char *s) { return dlsym(lib, s); };
#define TAKE(member, name) n.member = reinterpret_cast<decltype(n.member)>(sym(name))
            TAKE(newstate, "luaL_newstate");
            TAKE(openlibs, "luaL_openlibs");
            TAKE(close, "lua_close");
            TAKE(loadfilex, "luaL_loadfilex");
            TAKE(loadfile, "luaL_loadfile");
            TAKE(pcallk, "lua_pcallk");
            TAKE(pcall, "lua_pcall");
            TAKE(settop, "lua_settop");
            TAKE(gettop, "lua_gettop");
            TAKE(pushnumber, "lua_pushnumber");
            TAKE(pushboolean, "lua_pushboolean");
            TAKE(pushnil, "lua_pushnil");
            TAKE(pushcclosure, "lua_pushcclosure");
            TAKE(setglobal, "lua_setglobal");
            TAKE(getglobal, "lua_getglobal");
            TAKE(setfield, "lua_setfield");
            TAKE(getfield, "lua_getfield");
            TAKE(createtable, "lua_createtable");
            TAKE(rawseti, "lua_rawseti");
            TAKE(tonumberx, "lua_tonumberx");
            TAKE(tonumber, "lua_tonumber");
            TAKE(toboolean, "lua_toboolean");
            TAKE(tolstring, "lua_tolstring");
            TAKE(type, "lua_type");
            TAKE(sethook, "lua_sethook");
            TAKE(error, "luaL_error");
#undef TAKE
            n.old = !n.pcallk;
            const bool common = n.newstate && n.openlibs && n.close && n.settop && n.gettop && n.pushnumber && n.pushboolean && n.pushnil &&
                                n.pushcclosure && n.setfield && n.getfield && n.createtable && n.rawseti && n.toboolean && n.tolstring &&
                                n.type && n.sethook && n.error;
            const bool fits = n.old ? (n.loadfile && n.pcall && n.tonumber) : (n.loadfilex && n.setglobal && n.getglobal && n.tonumberx);
            if (common && fits) {
                a = n;
                return;
            }
            dlclose(lib);
        }
    });
    return a.lib ? &a : nullptr;
}

constexpr int T_NIL = 0, T_FUNCTION = 6, MASK_COUNT = 8;
// a frame has 16 ms. a script that needs more than this for one is stuck, not slow
constexpr double TOO_LONG = 0.25;

} // namespace

struct kb_lua {
    const api *a = nullptr;
    lua_State *L = nullptr;
    std::string path;
    time_t changed = 0;
    int leds = 0;
    bool audio = false, has_key = false, dead = false;
    // whats true while the script runs
    double *rgb = nullptr;
    const double *bands = nullptr;
    int band_count = 0;
    double loud = 0;
    std::chrono::steady_clock::time_point began;
};

namespace {

// the script that is running on this thread right now, for the functions it calls back
thread_local kb_lua *running = nullptr;

time_t changed_at(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? st.st_mtime : 0;
}

double part(double v)
{
    return v != v ? 0 : v < 0 ? 0 : v > 1 ? 1 : v;
}

// set(key, r, g, b)
int fn_set(lua_State *L)
{
    kb_lua *s = running;
    const int i = static_cast<int>(s->a->number(L, 1));
    if (s->rgb && i >= 1 && i <= s->leds) {
        double *p = s->rgb + 3 * (i - 1);
        p[0] = part(s->a->number(L, 2));
        p[1] = part(s->a->number(L, 3));
        p[2] = part(s->a->number(L, 4));
    }
    return 0;
}

// r, g, b = get(key): what the key has right now. at the start of a frame thats the colour of the profile
int fn_get(lua_State *L)
{
    kb_lua *s = running;
    const int i = static_cast<int>(s->a->number(L, 1));
    const bool there = s->rgb && i >= 1 && i <= s->leds;
    for (int c = 0; c < 3; ++c)
        s->a->pushnumber(L, there ? s->rgb[3 * (i - 1) + c] : 0);
    return 3;
}

// r, g, b = hsv(h, s, v), all 0 to 1, h goes around
int fn_hsv(lua_State *L)
{
    const api *a = running->a;
    double h = a->number(L, 1), sat = part(a->gettop(L) >= 2 ? a->number(L, 2) : 1), v = part(a->gettop(L) >= 3 ? a->number(L, 3) : 1);
    h = (h - std::floor(h)) * 6;
    const double x = 1 - std::fabs(std::fmod(h, 2.0) - 1);
    double c[3] = {0, 0, 0};
    switch (static_cast<int>(h)) {
    case 0: c[0] = 1, c[1] = x; break;
    case 1: c[0] = x, c[1] = 1; break;
    case 2: c[1] = 1, c[2] = x; break;
    case 3: c[1] = x, c[2] = 1; break;
    case 4: c[0] = x, c[2] = 1; break;
    default: c[0] = 1, c[2] = x; break;
    }
    for (double one : c)
        a->pushnumber(L, v * (1 - sat + sat * one));
    return 3;
}

// audio(band): how loud that band is, 0 to 1. audio() without a number: how loud it is altogether
int fn_audio(lua_State *L)
{
    kb_lua *s = running;
    if (s->a->gettop(L) < 1) {
        s->a->pushnumber(L, s->loud);
        return 1;
    }
    const int i = static_cast<int>(s->a->number(L, 1));
    s->a->pushnumber(L, s->bands && i >= 1 && i <= s->band_count ? s->bands[i - 1] : 0);
    return 1;
}

void watchdog(lua_State *L, void *)
{
    kb_lua *s = running;
    if (s && std::chrono::duration<double>(std::chrono::steady_clock::now() - s->began).count() > TOO_LONG)
        s->a->error(L, "the script took too long (more than a quarter of a second for one call)");
}

std::string top_text(kb_lua *s)
{
    const char *text = s->a->tolstring(s->L, -1, nullptr);
    std::string out = text ? text : "unknown lua error";
    s->a->settop(s->L, 0);
    return out;
}

// runs whats on the stack with this many arguments. false = it failed, error has why
bool run(kb_lua *s, int args, std::string *error)
{
    kb_lua *outer = running;
    running = s;
    s->began = std::chrono::steady_clock::now();
    const int r = s->a->call(s->L, args, 0);
    running = outer;
    if (r == 0)
        return true;
    if (error)
        *error = top_text(s);
    else
        s->a->settop(s->L, 0);
    return false;
}

} // namespace

kb_lua *kb_lua_open(const std::string &path, int leds, const double *x, const double *y, double aspect, std::string *error)
{
    auto fail = [&](const std::string &why) {
        if (error)
            *error = why;
        return nullptr;
    };
    if (path.empty())
        return fail("no script picked");
    const api *a = lua_api();
    if (!a)
        return fail("lua is not installed (looked for liblua 5.4, 5.3, 5.2, 5.1 and luajit)");
    kb_lua *s = new kb_lua;
    s->a = a;
    s->path = path;
    s->changed = changed_at(path);
    s->leds = leds;
    s->L = a->newstate();
    if (!s->L) {
        delete s;
        return fail("lua would not start");
    }
    lua_State *L = s->L;
    a->openlibs(L);
    // a lighting effect has no business with files, programs or other libraries. the script may come from anywhere
    for (const char *gone : {"os", "io", "package", "require", "dofile", "loadfile", "debug", "collectgarbage"}) {
        a->pushnil(L);
        a->set_global(L, gone);
    }
    const std::pair<const char *, lua_CFunction> given[] = {{"set", fn_set}, {"get", fn_get}, {"hsv", fn_hsv}, {"audio", fn_audio}};
    for (const auto &g : given) {
        a->pushcclosure(L, g.second, 0);
        a->set_global(L, g.first);
    }
    // leds, aspect, and keys[i] = {x = .., y = ..} for every key there is (nil where there is none)
    a->pushnumber(L, leds);
    a->set_global(L, "leds");
    a->pushnumber(L, aspect);
    a->set_global(L, "aspect");
    a->createtable(L, leds, 0);
    for (int i = 0; i < leds; ++i) {
        if (x[i] < 0)
            continue;
        a->createtable(L, 0, 2);
        a->pushnumber(L, x[i]);
        a->setfield(L, -2, "x");
        a->pushnumber(L, y[i]);
        a->setfield(L, -2, "y");
        a->rawseti(L, -2, i + 1);
    }
    a->set_global(L, "keys");
    a->sethook(L, watchdog, MASK_COUNT, 100000);
    std::string why;
    const int loaded = a->old ? a->loadfile(L, path.c_str()) : a->loadfilex(L, path.c_str(), nullptr);
    if (loaded != 0) {
        why = top_text(s);
    } else if (run(s, 0, &why)) {
        a->get_global(L, "render");
        if (a->type(L, -1) != T_FUNCTION)
            why = "the script has no function render(t, dt)";
        a->settop(L, 0);
    }
    if (!why.empty()) {
        a->close(L);
        delete s;
        return fail(why);
    }
    a->get_global(L, "key");
    s->has_key = a->type(L, -1) == T_FUNCTION;
    a->get_global(L, "use_audio");
    s->audio = a->toboolean(L, -1) != 0;
    a->settop(L, 0);
    return s;
}

void kb_lua_close(kb_lua *lua)
{
    if (!lua)
        return;
    lua->a->close(lua->L);
    delete lua;
}

bool kb_lua_wants_audio(const kb_lua *lua)
{
    return lua && lua->audio;
}

bool kb_lua_stale(const kb_lua *lua)
{
    return lua && changed_at(lua->path) != lua->changed;
}

void kb_lua_key(kb_lua *lua, int led, bool down, double t)
{
    if (!lua || lua->dead || !lua->has_key)
        return;
    const api *a = lua->a;
    a->get_global(lua->L, "key");
    a->pushnumber(lua->L, led + 1);
    a->pushboolean(lua->L, down);
    a->pushnumber(lua->L, t);
    // a mistake in key() shows up with the next frame, render says so
    lua->rgb = nullptr;
    run(lua, 3, nullptr);
}

bool kb_lua_render(kb_lua *lua, double t, double dt, const double *audio, int bands, double loud, double *rgb, std::string *error)
{
    if (!lua || lua->dead)
        return false;
    const api *a = lua->a;
    lua->rgb = rgb;
    lua->bands = audio;
    lua->band_count = bands;
    lua->loud = loud;
    a->get_global(lua->L, "render");
    a->pushnumber(lua->L, t);
    a->pushnumber(lua->L, dt);
    const bool fine = run(lua, 2, error);
    lua->rgb = nullptr;
    lua->bands = nullptr;
    if (!fine)
        lua->dead = true;
    return fine;
}
