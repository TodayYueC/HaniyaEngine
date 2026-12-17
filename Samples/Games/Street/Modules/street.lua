-- A street made only by game code: a generated road with lane paint, traffic signals that cycle,
-- a guide line that moves every tick, and a glow effect the "glow" action switches on.

local plain, glow  -- Signal materials, made once on the first tick.

return {
    name = "street",
    register = function(api)
        api.generator{key="surface", op="ribbon", params={length=30, width=6, segments=1}}
        api.generator{key="stripe", op="ribbon", params={length=30, width=0.16, height=0.01, segments=1}}
        api.generator{key="road", op="combine", inputs={"surface", "stripe"}}
        api.generator{key="post", op="box", params={width=0.6, height=1.5, depth=0.6}}
        api.generator{key="dash", op="box", params={width=0.5, height=0.04, depth=0.8}}
        api.generator{key="signal", op="smooth", inputs={"post"}}
        api.generator{key="guide", op="smooth", inputs={"dash"}}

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
                ctx:spawn{["core.Transform"] = {}, ["core.MeshInstance"] = {mesh = ctx:generated("road").mesh, materials = {asphalt, paint}}}
                local post = ctx:generated("signal").mesh
                for i, z in ipairs{-6, -14} do
                    for _, x in ipairs{-2.5, 2.5} do
                        local period = 3 + i
                        ctx:spawn{["core.Transform"] = {position = {x, 0.75, z}},  -- signal
                                  ["core.MeshInstance"] = {mesh = post, materials = {plain}},
                                  ["street.Signal"] = {period = period, phase = ctx:random() * period}}
                    end
                end
                local dash = ctx:generated("guide").mesh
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
