#define _POSIX_C_SOURCE 200809L
#include <lua.h>
#include <time.h>

static int monotonic(lua_State *state)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now))
    {
        lua_pushliteral(state, "clock_gettime failed");
        return lua_error(state);
    }
    lua_pushnumber(state, (lua_Number)now.tv_sec + (lua_Number)now.tv_nsec / 1e9);
    return 1;
}

int luaopen_benchclock(lua_State *state)
{
    lua_pushcfunction(state, monotonic);
    return 1;
}
