-- Glide on ice. Accelerate for twelve ticks and coast to a stop on release.
local vx, vy = 0, 0
local function approach(value, target, amount)
    return value + math.max(-amount, math.min(amount, target - value))
end

return function(tick, dt, right, forward, collected)
    local length = math.max(1, math.sqrt(right * right + forward * forward))
    vx = approach(vx, 240 * right / length, 1200 * dt)
    vy = approach(vy, -240 * forward / length, 1200 * dt)
    velocity("player", vx, vy, 0)
    local x, y = position("player")
    metric("speed", math.sqrt(vx * vx + vy * vy))
    metric("distanceToExit", math.sqrt((800-x)^2 + (150-y)^2))
    if collected == 3 then
        local pulse = math.floor(190 + 50 * math.sin(tick * dt * 6))
        tint("goal", 100, pulse, 220)
    end
    -- Movement is handled above, so suppress the stock player controller.
    return 0, 0
end
