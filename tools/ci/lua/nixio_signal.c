/* Test stand-in for the one part of OpenWrt's nixio that the miner uses: nixio.signal(13, "ign" | "dfl").
 * It really changes the signal handling, so tests can check it. The Lua 5.1 prototypes avoid a header package. */
#include <signal.h>
#include <stddef.h>
typedef struct lua_State lua_State;
void lua_createtable(lua_State *, int, int);
void lua_pushinteger(lua_State *, ptrdiff_t);
void lua_pushboolean(lua_State *, int);
void lua_pushcclosure(lua_State *, int (*)(lua_State *), int);
void lua_setfield(lua_State *, int, const char *);
const char *lua_tolstring(lua_State *, int, size_t *);
ptrdiff_t lua_tointeger(lua_State *, int);

static int set_signal(lua_State *L)
{
    const char *how = lua_tolstring(L, 2, NULL);
    lua_pushboolean(L, how && signal((int)lua_tointeger(L, 1), how[0] == 'i' ? SIG_IGN : SIG_DFL) != SIG_ERR);
    return 1;
}
int luaopen_nixio(lua_State *L)
{
    lua_createtable(L, 0, 2);
    lua_createtable(L, 0, 1);
    lua_pushinteger(L, SIGPIPE);
    lua_setfield(L, -2, "SIGPIPE");
    lua_setfield(L, -2, "const");
    lua_pushcclosure(L, set_signal, 0);
    lua_setfield(L, -2, "signal");
    return 1;
}
