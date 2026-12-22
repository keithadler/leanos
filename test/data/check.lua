-- Lua on leanos: the language, floating point, strings, coroutines, files, and memory.
local ok, bad = 0, 0
local function check(what, yes) if yes then ok = ok + 1 else bad = bad + 1; print("FAILED: " .. what) end end
check("version", _VERSION == "Lua 5.4")
check("integers", 7 // 2 == 3 and 2^53 == 9007199254740992 and math.maxinteger + 1 == math.mininteger)
check("sin, log", math.abs(math.sin(math.pi / 6) - 0.5) < 1e-15 and math.abs(math.log(100, 10) - 2) < 1e-15)
check("format", string.format("%5.2f|%x|%q", 3.14159, 255, "a\n") == ' 3.14|ff|"a\\\n"')
check("patterns", ("key = value"):match("(%w+)%s*=%s*(%w+)") == "key" and ("aXbX"):gsub("X", "-") == "a-b-")
local t = {}
for i = 1, 5000 do t[i] = (i * 7919) % 5003 end
table.sort(t)
local sorted = true
for i = 2, #t do sorted = sorted and t[i - 1] <= t[i] end
check("sort", sorted)
local gen = coroutine.wrap(function() for i = 1, 3 do coroutine.yield(i * i) end end)
check("coroutines", gen() == 1 and gen() == 4 and gen() == 9)
check("errors", not pcall(error, "x") and select(2, pcall(function() local n; return n.x end)):find("nil value"))
local function deep(n) return n == 0 and 0 or 1 + deep(n - 1) end
check("deep calls", deep(5000) == 5000 and not pcall(function() local function f() return 1 + f() end; return f() end))
check("nested C calls", not pcall(string.rep("(", 300) .. "1"))
local out = assert(io.open("lines.txt", "w"))
for i = 1, 2000 do out:write("line ", i, "\n") end
out:close()
local n, last = 0, nil
for line in io.lines("lines.txt") do n = n + 1; last = line end
check("files", n == 2000 and last == "line 2000")
check("another's file", io.open("/apps/kilo/x.txt", "w") == nil)
for i = 1, 200 do local s = string.rep("x", 100000) end
check("garbage collection", collectgarbage("count") < 1200)
check("out of memory is an error", not pcall(string.rep, "x", 1 << 24))
print(("lua: %d checks passed, %d failed"):format(ok, bad))
out = assert(io.open("result.txt", "w"))
out:write(ok, " passed, ", bad, " failed\n")
out:close()
