-- boot/tests/models.py, MAME runs: the loader's status long (ApplScratch $A78-$A83, see models.py) read at
-- every frame and logged with the emulated time to marks.txt; a snapshot 1.5 s after each change of
-- the status and every 15 s, each listed in shots.txt (number, time, status).
local outdir = os.getenv("MODELS_OUT")
local f = io.open(outdir .. "/marks.txt", "w")
local fs = io.open(outdir .. "/shots.txt", "w")
local last, cur, pending, nextshot, n, sp = nil, "", nil, 15, 0, nil
-- logical addresses (readv_*: through the CPU's address translation, as the ROM's MMU tables map them on
-- the 68030 Macs), physical when the build has no readv
local function rd(a)
  local ok, v = pcall(function() return sp:readv_u32(a) end)
  if ok and v ~= nil then return v end
  return sp:read_u32(a)
end
local function shot(t)
  manager.machine.video:snapshot()
  fs:write(string.format("%d %.2f %s\n", n, t, cur)); fs:flush()
  n = n + 1
end
emu.register_frame_done(function()
  local t = manager.machine.time.seconds
  if sp == nil then sp = manager.machine.devices[":maincpu"].spaces["program"] end
  local s = string.format("%08x %08x %08x", rd(0xa78), rd(0xa7c), rd(0xa80))
  if s ~= last then
    f:write(string.format("%.2f %s\n", t, s)); f:flush()
    last = s; cur = string.sub(s, 1, 8); pending = t + 1.5
  end
  if pending ~= nil and t >= pending then pending = nil; shot(t) end
  if t >= nextshot then nextshot = nextshot + 15; shot(t) end
end)
