-- Code-coverage probe for Zeus 2 games in MAME (killersheaven).
-- Records the opcode fetches the main CPU makes in the code areas (a read tap that keeps
-- only reads at the current PC; boot checksums read every word, so plain reads say nothing).
-- Output, every 1000 frames and at the end:
--   coverage.bin  one byte per word for each range below, in order: 1 = fetched at least once
--   coverage.txt  the ranges, first frame each range was touched, and counts
-- Settings from environment variables:
--   ZCOV_OUT     output folder (must exist; keep it next to the game files, never in a repo)
--   ZCOV_RANGES  word-address ranges, "lo-hi,lo-hi" in hex (default: RAM code and the ROM code)
--   ZCOV_FRAMES  write the files after this many frames and exit MAME (default 6000);
--                MAME's stop notifier does not run reliably with -seconds_to_run
local out = os.getenv("ZCOV_OUT") or "."
local spec = os.getenv("ZCOV_RANGES") or "029000-03FFFF,A40000-A4FFFF"
local stop_at = tonumber(os.getenv("ZCOV_FRAMES") or "6000")
local written = false

local ranges = {}
for lo, hi in spec:gmatch("(%x+)-(%x+)") do
    ranges[#ranges + 1] = { lo = tonumber(lo, 16), hi = tonumber(hi, 16), seen = {} }
end

local frame = 0
-- Subscriptions and taps must stay referenced: MAME drops them when Lua collects the object,
-- and locals of this chunk become garbage once it has run. Keep them in a global table.
_G.zeus2cov_keep = _G.zeus2cov_keep or {}
local keep = _G.zeus2cov_keep

local finish, write_files

local function start()
    local cpu = manager.machine.devices[":maincpu"]
    local space = cpu.spaces["program"]
    local pc = cpu.state["PC"]
    for i, r in ipairs(ranges) do
        local seen = r.seen
        keep[#keep + 1] = space:install_read_tap(r.lo, r.hi, "zeus2cov" .. i, function(offset, data, mask)
            -- the C3x fetches the opcode at PC before advancing it, so a read at PC is a fetch;
            -- reads elsewhere (checksums, tables, inline arguments) are data and not counted
            if offset == pc.value then seen[offset] = true end
            return nil
        end)
    end
    keep[#keep + 1] = emu.add_machine_frame_notifier(function()
        frame = frame + 1
        if frame % 1000 == 0 then
            print(string.format("zeus2cov: frame %d", frame))
            io.stdout:flush()
            local okp, errp = pcall(write_files)          -- partial results, in case the run ends early
            if not okp then print("zeus2cov: partial write failed: " .. tostring(errp)) end
        end
        if frame == stop_at then
            local ok2, err2 = pcall(finish)
            print(ok2 and ("zeus2cov: written at frame " .. frame) or ("zeus2cov: write failed: " .. tostring(err2)))
            manager.machine:exit()
        end
    end)
end

write_files = function()
    local bin = io.open(out .. "/coverage.bin", "wb")
    local txt = io.open(out .. "/coverage.txt", "w")
    txt:write(string.format("# frames run: %d\n# range words_read\n", frame))
    for _, r in ipairs(ranges) do
        local parts, n = {}, 0
        for a = r.lo, r.hi do
            local v = r.seen[a] and 1 or 0
            n = n + v
            parts[#parts + 1] = string.char(v)
            if #parts == 4096 then bin:write(table.concat(parts)); parts = {} end
        end
        bin:write(table.concat(parts))
        txt:write(string.format("%06X-%06X %d\n", r.lo, r.hi, n))
    end
    bin:close()
    txt:close()
end

finish = function()
    if written then return end
    written = true
    write_files()
end

-- An autoboot script runs after the machine has started, so set up at once.
local ok, err = pcall(start)
print(ok and ("zeus2cov: recording to " .. out) or ("zeus2cov: start failed: " .. tostring(err)))
keep[#keep + 1] = emu.add_machine_stop_notifier(function()
    local ok2, err2 = pcall(finish)
    print(ok2 and "zeus2cov: written" or ("zeus2cov: write failed: " .. tostring(err2)))
end)
