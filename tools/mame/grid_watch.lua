-- The Grid in MAME with scripted input, logging memory words after every frame (killersheaven).
-- The other half of the host's --script and --watch, to compare speed and movement with MAME.
--   GRID_OUT     output folder (must exist)
--   GRID_SCRIPT  input script, the host's --script format
--   GRID_WATCH   words to log, hex addresses with commas
--   GRID_FRAMES  frames to run
-- watch.txt: frame, passes of the main loop in this frame (writes to 0x5001), then the words.
local out = os.getenv("GRID_OUT")
local limit = tonumber(os.getenv("GRID_FRAMES") or "11400")
local keep = {}
_G.grid_watch_keep = keep
local ports = manager.machine.ioport.ports
local space = manager.machine.devices[":maincpu"].spaces["program"]
local function field(port, mask)
    for _, f in pairs(ports[port].fields) do if f.mask == mask then return f end end
    error("no field " .. port .. " " .. mask)
end
local F = {
    coin = field(":SYSTEM", 0x0001), start = field(":SYSTEM", 0x0004),
    trigger = field(":IN1", 0x10), thumb = field(":IN1", 0x20), supermove = field(":IN1", 0x40),
}
for name, bit in pairs({ ["1"] = 0x1, ["4"] = 0x2, ["7"] = 0x4, star = 0x8, ["2"] = 0x10, ["5"] = 0x20, ["8"] = 0x40, ["0"] = 0x80,
    ["3"] = 0x100, ["6"] = 0x200, ["9"] = 0x400, hash = 0x800 }) do F[name] = field(":KEYPAD", bit) end
local SX, SY, TX, TY = field(":49WAYX", 0xff), field(":49WAYY", 0xff), field(":TRACKX", 0xff), field(":TRACKY", 0xff)
local steps = {}
for line in io.lines(os.getenv("GRID_SCRIPT")) do
    local w = {}
    for x in line:gsub("#.*", ""):gmatch("%S+") do w[#w + 1] = x end
    if w[2] == "stick" or w[2] == "track" then
        steps[#steps + 1] = { at = tonumber(w[1]), kind = w[2], x = tonumber(w[3]), y = tonumber(w[4]), n = tonumber(w[5]) }
    elseif w[2] then
        steps[#steps + 1] = { at = tonumber(w[1]), kind = w[2], n = tonumber(w[3]) }
    end
end
local watch = {}
for a in (os.getenv("GRID_WATCH") or ""):gmatch("%x+") do watch[#watch + 1] = tonumber(a, 16) end
local log = io.open(out .. "/watch.txt", "w")
local frame, passes, tx, ty, held = 0, 0, 0, 0, {}
-- 7 positions, 0x00-0x6f, falling to the right and rising upwards
local function step49(v) return math.max(-3, math.min(3, math.floor(v * 3 + 0.5))) end
local function input()
    local x, y, on = 0, 0, {}
    for _, s in ipairs(steps) do
        if frame >= s.at and frame < s.at + s.n then
            if s.kind == "stick" then x, y = s.x, s.y
            elseif s.kind == "track" then tx = (tx + s.x) & 0xff; ty = (ty - s.y) & 0xff
            else on[s.kind] = true end
        end
    end
    for name, f in pairs(F) do
        if on[name] and not held[name] then f:set_value(1) elseif held[name] and not on[name] then f:clear_value() end
    end
    held = on
    SX:set_value((3 - step49(x)) * 16 + 8)
    SY:set_value((3 + step49(y)) * 16 + 8)
    TX:set_value(tx)
    TY:set_value(ty)
end
keep[1] = space:install_write_tap(0x5001, 0x5001, "gridstep", function() passes = passes + 1 end)
keep[2] = emu.add_machine_frame_notifier(function()
    frame = frame + 1
    local t = { frame, passes }
    for _, a in ipairs(watch) do t[#t + 1] = string.format("%08X", space:read_u32(a)) end
    log:write(table.concat(t, " "), "\n")
    passes = 0
    if frame >= limit then log:close(); manager.machine:exit() else input() end
end)
input()
