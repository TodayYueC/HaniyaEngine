-- A street made only by game code: a generated road with lane paint, traffic signals that cycle,
-- a guide line that moves every tick, and a glow effect the "glow" action switches on.

-- Axis-aligned box centred on the origin. Counter-clockwise faces point outwards.
local function box(name, hx, hy, hz)
    return {
        name = name,
        positions = {-hx, -hy, -hz, hx, -hy, -hz, hx, hy, -hz, -hx, hy, -hz,
                     -hx, -hy, hz, hx, -hy, hz, hx, hy, hz, -hx, hy, hz},
        indices = {5, 6, 7, 5, 7, 8, 2, 1, 4, 2, 4, 3, 6, 2, 3, 6, 3, 7,
                   1, 5, 8, 1, 8, 4, 8, 7, 3, 8, 3, 4, 1, 2, 6, 1, 6, 5},
    }
end

-- Asphalt from z = 0 to z = -length with a painted centre line as a second material slot.
local function road(length, width)
    local w, l, p = width / 2, length, 0.08
    return {
        name = "road",
        positions = {-w, 0, 0, w, 0, 0, w, 0, -l, -w, 0, -l,
                     -p, 0.01, 0, p, 0.01, 0, p, 0.01, -l, -p, 0.01, -l},
        indices = {1, 2, 3, 1, 3, 4, 5, 6, 7, 5, 7, 8},
        submeshes = {{first = 1, count = 6, slot = 1}, {first = 7, count = 6, slot = 2}},
    }
end

local plain, glow  -- Signal materials, made once on the first tick.

return {
    name = "street",
    register = function(api)
        api.component("street.Signal", {
            period = api.number{default = 4, min = 0.5},
            phase = api.number{},
            green = api.boolean{default = true},
        })
        api.component("street.Guide", {index = api.integer{}})

        api.system{
            name = "street.build", phase = "pregame",
            writes = {"core.Transform", "core.MeshInstance", "core.Light", "core.Lens", "street.Signal", "street.Guide"},
            run = function(ctx)
                if ctx.tick ~= 0 then return end
                local asphalt = ctx:material{name = "asphalt", base_color = {0.12, 0.12, 0.13}}
                local paint = ctx:material{name = "paint", base_color = {1, 0.85, 0.2}}
                plain = ctx:material{name = "signal", base_color = {1, 1, 1}}
                glow = ctx:material{name = "signal glow", base_color = {1, 1, 1}, shader = "glow", params = {0.8}}
                ctx:spawn{["core.Transform"] = {}, ["core.MeshInstance"] = {mesh = ctx:mesh(road(30, 6)), materials = {asphalt, paint}}}
                local post = ctx:mesh(box("signal", 0.3, 0.75, 0.3))
                for i, z in ipairs{-6, -14} do
                    for _, x in ipairs{-2.5, 2.5} do
                        local period = 3 + i
                        ctx:spawn{["core.Transform"] = {position = {x, 0.75, z}},  -- signal
                                  ["core.MeshInstance"] = {mesh = post, materials = {plain}},
                                  ["street.Signal"] = {period = period, phase = ctx:random() * period}}
                    end
                end
                local dash = ctx:mesh(box("guide", 0.25, 0.02, 0.4))
                local arrow = ctx:material{name = "guide", base_color = {0.2, 0.7, 1}, emissive = {0.1, 0.3, 0.5}}
                for i = 1, 12 do
                    ctx:spawn{["core.Transform"] = {position = {0, 0.03, -2 * i}},  -- guide
                              ["core.MeshInstance"] = {mesh = dash, materials = {arrow}},
                              ["street.Guide"] = {index = i}}
                end
                ctx:spawn{["core.Transform"] = {rotation = {-0.4794255, 0, 0, 0.8775826}}, ["core.Light"] = {intensity = 1.2}}
                ctx:spawn{["core.Transform"] = {position = {0, 2, 8}}, ["core.Lens"] = {fov = 1.0, far = 100}}
            end,
        }

        api.system{
            name = "street.signals", phase = "pregame", after = {"street.build"}, writes = {"street.Signal"},
            run = function(ctx)
                ctx:query({"street.Signal"}, function(b)
                    local s = b.Signal
                    for i = 1, b.n do
                        s.phase[i] = (s.phase[i] + ctx.dt) % s.period[i]
                        s.green[i] = s.phase[i] < s.period[i] / 2
                    end
                end)
            end,
        }

        -- The guide line sways along the road, one dash behind the other.
        api.system{
            name = "street.guide", phase = "postgame", reads = {"street.Guide"}, writes = {"core.Transform"},
            run = function(ctx)
                local t = ctx.tick * ctx.dt
                ctx:query({"street.Guide", "core.Transform"}, function(b)
                    for i = 1, b.n do
                        b.Transform.position.x[i] = 1.2 * math.sin(2 * t + 0.6 * b.Guide.index[i])
                    end
                end)
            end,
        }

        -- Signals show green or red by tint; "glow" switches them to the glow shader for good.
        api.system{
            name = "street.effects", phase = "postgame", reads = {"street.Signal"}, writes = {"core.MeshInstance"},
            run = function(ctx)
                local glowing = ctx:pressed("glow")
                ctx:query({"street.Signal"}, function(b)
                    for i = 1, b.n do
                        local tint = b.Signal.green[i] and {0.2, 1, 0.3, 1} or {1, 0.2, 0.15, 1}
                        if glowing then
                            ctx:set(b.entity[i], "core.MeshInstance", {tint = tint, materials = {glow}})
                        else
                            ctx:set(b.entity[i], "core.MeshInstance", {tint = tint})
                        end
                    end
                end)
            end,
        }
    end,
}
