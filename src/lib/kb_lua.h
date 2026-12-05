// lighting effects somebody wrote in lua. the lua library is looked for when the first script gets loaded (5.4 down to
// 5.1 and luajit, whichever is installed), rockcat itself does not need it to build or to run
#pragma once

#include <string>

struct kb_lua;

// loads and runs the file once. nullptr when there is no lua on this computer, no such file or the script has a
// mistake in it, error says which. x and y are the middle of every key (0 to 1, below 0 = no key there)
kb_lua *kb_lua_open(const std::string &path, int leds, const double *x, const double *y, double aspect, std::string *error);
void kb_lua_close(kb_lua *lua);
// the script said use_audio = true
bool kb_lua_wants_audio(const kb_lua *lua);
// the file changed since it was loaded
bool kb_lua_stale(const kb_lua *lua);
void kb_lua_key(kb_lua *lua, int led, bool down, double t);
// rgb: 3 numbers per key, 0 to 1. comes in with the colours of the profile, goes out with what the script made of
// them. audio: bands numbers of 0 to 1 (nullptr = nobody listens). false = the script failed, error says how, and it
// is not called again
bool kb_lua_render(kb_lua *lua, double t, double dt, const double *audio, int bands, double loud, double *rgb, std::string *error);
