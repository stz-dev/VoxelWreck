-- Enemies mod: shows every kind of enemy and the spawn rules (see mods\README.txt, part 5).
-- The tool "Spawn enemy" (Mod tool, RMB switches tools) puts the chosen type where you aim:
-- LMB spawns, and the next RMB on that tool goes on to the next mod tool.

local kills = 0
local names = {"Stalker", "Brute", "Gunner", "Drone", "Kamikaze", "Mender"}
local pick = 1

function onInit()
  -- chasers: at night they come for the player
  game.defineEnemy("Stalker", {
    kind = "chaser", hp = 60, speed = 30, damage = 9, attackRate = 0.9, color = {120, 30, 35},
    spawn = {where = "near_player", minDist = 90, maxDist = 170, max = 3, interval = 20, night = true},
  })
  -- a big one that walks through walls, after a lot of destruction
  game.defineEnemy("Brute", {
    kind = "chaser", hp = 400, speed = 18, damage = 28, range = 8, attackRate = 1.6, size = 1.7,
    color = {80, 55, 45}, breakWalls = true, fireproof = true,
    spawn = {where = "street", minDist = 100, maxDist = 200, max = 1, interval = 60, afterDestroyed = 30000},
  })
  -- shooters on the roofs after the first two minutes
  game.defineEnemy("Gunner", {
    kind = "shooter", hp = 50, speed = 20, damage = 5, range = 100, attackRate = 0.9, accuracy = 0.5,
    color = {55, 65, 100},
    spawn = {where = "roof", minDist = 60, maxDist = 150, max = 2, interval = 30, afterTime = 120},
  })
  -- a small flying drone that shoots from above
  game.defineEnemy("Drone", {
    kind = "shooter", hp = 30, speed = 26, damage = 3, range = 80, attackRate = 0.5, accuracy = 0.35,
    size = 0.6, flying = true, color = {70, 75, 80}, explodeOnDeath = 3,
    spawn = {where = "anywhere", minDist = 120, maxDist = 400, max = 2, interval = 45, afterTime = 240, chance = 0.6},
  })
  -- runs at you and blows up; only in the rain
  game.defineEnemy("Kamikaze", {
    kind = "bomber", hp = 25, speed = 38, range = 3, explodeOnDeath = 7, color = {170, 150, 40},
    spawn = {where = "street", minDist = 80, maxDist = 160, max = 2, interval = 25, rain = true},
  })
  -- comes where things were destroyed and builds them back
  game.defineEnemy("Mender", {
    kind = "repairer", hp = 90, speed = 22, damage = 0, repairRadius = 50, repairRate = 10,
    color = {220, 170, 40},
    spawn = {where = "damage", max = 3, interval = 25, afterDestroyed = 3000},
  })

  game.registerTool("Spawn enemy", "LMB - spawn the chosen enemy where you aim (game.spawnEnemy)", function(x, y, z, hit)
    if not hit then return end
    game.spawnEnemy(names[pick], x, y + 1, z)
    game.message("Spawned " .. names[pick] .. "  (next: " .. names[pick % #names + 1] .. ")")
    pick = pick % #names + 1
  end)
end

function onEnemyDeath(id, kind, x, y, z)
  kills = kills + 1
  if kills % 5 == 0 then game.message("Enemies defeated: " .. kills) end
end

function onPlayerDeath(cause)
  game.message("Killed by " .. cause .. "  (enemies defeated: " .. kills .. ")")
end

function onReset()
  kills = 0
end
