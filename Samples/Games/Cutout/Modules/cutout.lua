-- One profile shared by a flat badge and a hollow solid.
local rings = {
    {-2,-2, 2,-2, 2,1, 1,2, -1,2, -2,1},
    {-0.8,-0.8, 0.8,-0.8, 0.8,0.8, -0.8,0.8}
}
return {
    name = "cutout",
    register = function(api)
        api.generator{key="badge", op="polygon", rings=rings}
        api.generator{key="housing", op="extrude", rings=rings, params={depth=0.7}}
        api.system{
            name="cutout.build", phase="pregame",
            writes={"core.Transform","core.MeshInstance","core.Lens","core.Canvas","core.Light"},
            run=function(ctx)
                if ctx.tick ~= 0 then return end
                local badge = ctx:generated("badge")
                local housing = ctx:generated("housing")
                ctx:spawn({
                    ["core.Transform"]={position={-3,0,0}},
                    ["core.MeshInstance"]={mesh=badge.mesh, materials=badge.materials, tint={0.09,0.7,0.85}},
                    ["core.Canvas"]={layer=1}
                }, "badge")
                ctx:spawn({
                    ["core.Transform"]={position={3,0,0}, rotation={0,math.sin(0.18),0,math.cos(0.18)}},
                    ["core.MeshInstance"]={mesh=housing.mesh, materials=housing.materials, tint={1,0.5,0.09}}
                }, "housing")
                ctx:spawn{["core.Transform"]={}, ["core.Light"]={kind="directional", intensity=1.5}}
                ctx:spawn{["core.Transform"]={position={0,0,10}}, ["core.Lens"]={orthographic=true,height=9}}
            end
        }
    end
}
