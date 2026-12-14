-- Example mod script. Tools appear under "Mod tool" (Building column of the inventory):
-- RMB picks the tool, LMB uses it.

local meteors = {}   -- falling meteors: {x, y, z, vy}

function onInit()
  game.log("example mod started")

  -- Meteor: a burning rock falls from the sky onto the point you aim at
  game.registerTool("Meteor", "LMB - call a meteor onto the aimed point", function(x, y, z, hit)
    if not hit then return end
    table.insert(meteors, {x = x, y = y + 150, z = z, ty = y})
    game.sound("whoosh", x, y, z, 1.0, 0.6)
    game.message("Meteor incoming!")
  end)

  -- Wall: builds a brick wall in front of you, across your view
  game.registerTool("Wall", "LMB - build a 3 m brick wall where you aim", function(x, y, z, hit)
    if not hit then return end
    local ex, ey, ez, dx, dy, dz = game.look()
    local alongX = math.abs(dz) > math.abs(dx)
    if alongX then
      game.fillBox(x - 15, y, z - 1, x + 15, y + 30, z + 1, mat.brick)
    else
      game.fillBox(x - 1, y, z - 15, x + 1, y + 30, z + 15, mat.brick)
    end
  end)
end

function onTick(dt)
  for i = #meteors, 1, -1 do
    local m = meteors[i]
    m.y = m.y - 120 * dt
    game.effect("fire", m.x, m.y, m.z, 3)
    game.effect("smoke", m.x, m.y + 3, m.z, 2)
    if m.y <= m.ty then
      game.explode(m.x, m.ty, m.z, 13)
      game.ignite(m.x, m.ty, m.z, 10)
      table.remove(meteors, i)
    end
  end
end

function onExplosion(x, y, z, r)
  if r > 12 then game.log(string.format("big explosion at %.0f %.0f %.0f, radius %.1f", x, y, z, r)) end
end

function onReset()
  meteors = {}
end
