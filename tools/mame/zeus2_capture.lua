-- Zeus 2 reference-run capture for MAME (killersheaven).
-- Logs every main-CPU write to the Zeus 2 register block (0x880000-0x88007F, word addresses)
-- with the frame number, plus FIFO-word counts per frame, a RAM dump and frame snapshots.
-- zeus_writes.bin: one 9-byte record per write, little-endian <u32 frame, u8 reg, u32 data>.
-- Settings come from environment variables so the script stays generic:
--   ZCAP_OUT     output folder (must exist; keep it next to the game files, never in a repo)
--   ZCAP_DUMP_AT frame at which to dump RAM (default 600)
--   ZCAP_SNAP    snapshot every N frames (default 120, 0 = off)
--   ZCAP_LOG     0 = no register log (snapshots / RAM dump only)
local out = os.getenv("ZCAP_OUT") or "."
local dump_at = tonumber(os.getenv("ZCAP_DUMP_AT") or "600")
local snap_every = tonumber(os.getenv("ZCAP_SNAP") or "120")
local do_log = os.getenv("ZCAP_LOG") ~= "0"

local log, summary, buf, nbuf
local frame = 0
local fifo_this_frame, writes_this_frame = 0, 0
-- Subscriptions and taps must stay referenced: MAME drops them when Lua collects the object,
-- and locals of this chunk become garbage once it has run. Keep them in a global table.
_G.zeus2cap_keep = _G.zeus2cap_keep or {}
local keep = _G.zeus2cap_keep

local function screen()
    for _, s in pairs(manager.machine.screens) do return s end
end

local function start()
    local cpu = manager.machine.devices[":maincpu"]
    local space = cpu.spaces["program"]
    log = io.open(out .. "/zeus_writes.bin", "wb")
    buf, nbuf = {}, 0
    summary = io.open(out .. "/frames.txt", "w")
    summary:write("# frame fifo_words reg_writes\n")
    if do_log then keep[#keep + 1] = space:install_write_tap(0x880000, 0x88007f, "zeus2cap", function(offset, data, mask)
        local reg = offset - 0x880000
        nbuf = nbuf + 1
        buf[nbuf] = string.pack("<I4BI4", frame, reg, data)
        writes_this_frame = writes_this_frame + 1
        if reg == 0x08 then fifo_this_frame = fifo_this_frame + 1 end
        return nil
    end) end
    keep[#keep + 1] = emu.add_machine_frame_notifier(function()
        if nbuf > 0 then log:write(table.concat(buf, "", 1, nbuf)); buf, nbuf = {}, 0 end
        summary:write(string.format("%d %d %d\n", frame, fifo_this_frame, writes_this_frame))
        fifo_this_frame, writes_this_frame = 0, 0
        if frame == dump_at then
            local f = io.open(out .. "/ram_000000_03ffff.bin", "wb")
            for a = 0x000000, 0x03ffff do f:write(string.pack("<I4", space:read_u32(a))) end
            f:close()
            summary:write(string.format("# RAM dumped at frame %d\n", frame))
        end
        if snap_every > 0 and frame % snap_every == 0 then
            local s = screen()
            if s then s:snapshot(string.format("frame_%06d.png", frame)) end
        end
        frame = frame + 1
    end)
end

local function finish()
    if log then
        if nbuf > 0 then log:write(table.concat(buf, "", 1, nbuf)) end
        log:close()
    end
    if summary then summary:close() end
end

-- An autoboot script runs after the machine has started, so set up at once.
local ok, err = pcall(start)
print(ok and ("zeus2cap: capturing to " .. out) or ("zeus2cap: start failed: " .. tostring(err)))
keep[#keep + 1] = emu.add_machine_stop_notifier(finish)
