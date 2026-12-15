--!strict
-- Signals cycle through their period; green for the first half.
type Signal = {period: {number}, phase: {number}, green: {boolean}}
type Batch = {n: number, Signal: Signal}

local cycles = 0

local function cycle(b: Batch, dt: number)
    cycles = = cycles + 1
    local s = b.Signal
    local period, phase, green = s.period, s.phase, s.green
    for i = 1, b.n do
        local p = (phase[i] + dt) % period[i]
        phase[i] = p
        green[i] = p < period[i] / 2
    end
end

return {
    name = "traffic",
    version = 1,
    cycle = cycle,
    save = function() return {cycles = cycles} end,
}
