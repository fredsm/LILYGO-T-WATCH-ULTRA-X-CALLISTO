#!/usr/bin/env python3
"""Measure actual Lua 5.4 VM allocations on a Linux host, not watch performance."""
import argparse
import ctypes as c
import ctypes.util
import json
import time

P, S = c.c_void_p, c.c_size_t
ALLOC = c.CFUNCTYPE(P, P, P, S, S)
LIMIT = 128 * 1024
WORK = b"local s=0; for i=1,10000 do s=s+i end; return s"
OOM = b"local t={}; for i=1,1000000 do t[i]={i,i} end; return #t"


def probe(cycles):
    path = ctypes.util.find_library("lua5.4")
    if not path:
        raise RuntimeError("Lua 5.4 shared library not found")
    lua = c.CDLL(path)
    libc = c.CDLL(None)
    libc.realloc.argtypes, libc.realloc.restype = [P, S], P
    libc.free.argtypes, libc.free.restype = [P], None
    lua.lua_newstate.argtypes, lua.lua_newstate.restype = [ALLOC, P], P
    lua.lua_close.argtypes, lua.lua_close.restype = [P], None
    lua.luaL_loadstring.argtypes, lua.luaL_loadstring.restype = [P, c.c_char_p], c.c_int
    lua.lua_pcallk.argtypes, lua.lua_pcallk.restype = [P, c.c_int, c.c_int, c.c_int, c.c_ssize_t, P], c.c_int
    lua.lua_tointegerx.argtypes, lua.lua_tointegerx.restype = [P, c.c_int, c.POINTER(c.c_int)], c.c_int64
    lua.lua_settop.argtypes, lua.lua_settop.restype = [P, c.c_int], None

    used = peak = denied = 0
    blocks = {}
    @ALLOC
    def allocate(_, ptr, old, new):
        nonlocal used, peak, denied
        prior = blocks.get(ptr, 0) if ptr else 0
        if new == 0:
            if ptr:
                libc.free(ptr)
                blocks.pop(ptr, None)
                used -= prior
            return None
        if used - prior + new > LIMIT:
            denied += 1
            return None
        result = libc.realloc(ptr, new)
        if not result:
            return None
        if ptr:
            blocks.pop(ptr, None)
        blocks[result] = new
        used += new - prior
        peak = max(peak, used)
        return result

    samples = []
    empty_peak = 0
    for i in range(cycles):
        state = lua.lua_newstate(allocate, None)
        if not state:
            raise RuntimeError("VM init failed")
        try:
            empty_peak = max(empty_peak, used)
            begin = time.perf_counter_ns()
            if lua.luaL_loadstring(state, WORK) != 0 or lua.lua_pcallk(state, 0, 1, 0, 0, None) != 0:
                raise RuntimeError("work callback failed")
            valid = c.c_int()
            if lua.lua_tointegerx(state, -1, c.byref(valid)) != 50005000 or not valid.value:
                raise RuntimeError("wrong arithmetic result")
            samples.append((time.perf_counter_ns() - begin) / 1000)
            lua.lua_settop(state, 0)
            if i == 0:
                if lua.luaL_loadstring(state, OOM) != 0:
                    raise RuntimeError("OOM fixture compilation failed")
                if lua.lua_pcallk(state, 0, 1, 0, 0, None) != 4 or denied == 0:
                    raise RuntimeError("expected protected LUA_ERRMEM")
                lua.lua_settop(state, 0)
        finally:
            lua.lua_close(state)
        if used or blocks:
            raise RuntimeError("VM allocator leak")
    return {
        "platform": "Linux host (system Lua 5.4, zero opened standard libraries)",
        "cycles": cycles, "quota_bytes": LIMIT, "empty_vm_bytes": empty_peak,
        "peak_bytes_including_oom": peak, "denied_allocations": denied,
        "post_close_bytes": used, "mean_compile_and_run_us": round(sum(samples)/len(samples), 2),
        "max_compile_and_run_us": round(max(samples), 2),
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cycles", type=int, default=1000)
    args = parser.parse_args()
    if not 1 <= args.cycles <= 10000:
        parser.error("cycles must be 1–10000")
    print(json.dumps(probe(args.cycles), indent=2))
