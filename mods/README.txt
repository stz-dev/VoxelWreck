МОДЫ ДЛЯ VOXELWRECK
===================

Мод — это папка внутри mods\. Включение/выключение: главное меню -> Mods -> ON/OFF -> "Apply changes".
Ошибки модов пишутся в mods\log.txt. Пример со всеми частями — mods\example.

Что может быть в папке мода (все части необязательны):

  mod.ini          название, описание, параметры [tune], изменения материалов [material ...]
  sounds\*.wav     замена встроенных звуков (имя файла = имя звука, список ниже)
  models\*.vox     модели MagicaVoxel: появляются в Spawner (ПКМ — выбор) и в пресетах редактора
  maps\*.vxm       карты из редактора: кнопка "Play ..." в меню Mods
  main.lua         скрипт на Lua 5.4


1. mod.ini
----------
  title = Мой мод
  description = Короткое описание

  [tune]                    ; числа, которые меняют игру
  rifle.speed = 2000

  [material Brick]          ; имя материала как в игре (Brick, Wood, Glass, Concrete, Wire, ...)
  color = 200 80 60         ; R G B
  strength = 1500           ; сколько кг держит один воксель
  density = 1.9             ; вес вокселя, кг
  hardness = 3              ; 1-2 мягкий, 3-4 средний, 5 твёрдый, 6 только взрывчатка, 99 неразрушимый
  flammable = 0.2           ; 0..1
  burntime = 5
  friction = 0.8
  bounce = 0.1
  breakspeed = 120          ; скорость удара, от которой ломается

Ключи [tune] (в скобках — значение по умолчанию):
  rifle.speed (1500)  rifle.damage (1.6)    shotgun.speed (900)  shotgun.damage (1.15)
  smg.speed (1100)    smg.damage (1.1)      sniper.speed (2600)  sniper.damage (1.5)  sniper.pierce (5)
  rocket.radius (8.5) grenade.radius (6.5)  bomb.radius (14)     c4.radius (9)
  tank.radius (10)    airstrike.radius (12) barrel.radius (11)   molotov.radius (7.5)
  explosion.scale (1) — множитель всех взрывов
  player.walk (45)    player.run (80)       player.jump (46)     throw.max (110)
  Скорости — в вокселях в секунду (1 воксель = 10 см).


2. Звуки (sounds\имя.wav)
-------------------------
WAV: PCM 8/16/24/32 бит или float, любая частота, моно или стерео, до 30 секунд.
Имена: explode shot shotgun hammer crash glass step land rocket thunder splash click throw
       metal wood ricochet creak whoosh zap thunk sniper smg debris door
       loop_fire loop_engine loop_plane loop_rain loop_torch loop_flame loop_laser loop_wind loop_rotor
(loop_* — зацикленные звуки, их конец должен плавно переходить в начало.)


3. Модели MagicaVoxel (models\*.vox)
------------------------------------
Берётся первая модель из файла (до 256x256x256). Каждый цвет превращается в ближайший по цвету
материал игры — от этого зависит, как деталь ломается, горит и сколько весит
(серый — бетон/металл, коричневый — дерево, голубой — стекло и т.д.).


4. Скрипты Lua (main.lua)
-------------------------
Скрипт работает в "песочнице": нет доступа к файлам, системе и сети; память ограничена 64 МБ,
бесконечный цикл прерывается. Каждый мод — в своём отдельном Lua.

Функции, которые игра вызывает сама (если они есть в скрипте):
  onInit()                    при запуске / перезагрузке модов
  onTick(dt)                  каждый кадр игры, dt — секунды
  onExplosion(x, y, z, r)     при любом взрыве
  onReset()                   перезапуск уровня
  onEnemyDeath(id, тип, x, y, z)  враг погиб
  onPlayerDeath(причина)      игрок погиб (причина: имя врага, "Fire", "Explosion", ...)

Таблица game:
  game.message(text)                      сообщение на экране
  game.log(...)  / print(...)             запись в mods\log.txt
  game.explode(x, y, z [, r, power])      взрыв (r до 40, power 1..6)
  game.ignite(x, y, z [, r])              поджечь; game.extinguish(x, y, z [, r]) — потушить
  game.getVoxel(x, y, z) -> материал      game.setVoxel(x, y, z, материал)
  game.fillBox(x0,y0,z0, x1,y1,z1, мат)   заполнить коробку (0 = воздух, т.е. вырезать)
  game.playerPos() -> x, y, z             game.setPlayerPos(x, y, z)
  game.look() -> ex,ey,ez, dx,dy,dz       глаза игрока и направление взгляда
  game.raycast(ox,oy,oz, dx,dy,dz [,max]) -> hit, x, y, z, материал, bodyId
  game.spawnModel(имя, x, y, z) -> bodyId создать объект из models\имя.vox (любого включённого мода)
  game.push(bodyId, vx, vy, vz)           толкнуть объект
  game.setTune(ключ, число) / game.getTune(ключ [, по умолчанию])
  game.time()                             секунды игры
  game.setWeather(n)                      0 ясно, 1 облачно, 2 дождь, 3 гроза, 4 туман, 5 ураган
  game.setTimeOfDay(часы)
  game.powered(x, y, z [, радиус])        есть ли рядом ток (провода, рычаги, кнопки)
  game.sound(имя [, x, y, z], громкость, высота)
  game.effect("smoke" | "fire" | "spark", x, y, z [, размер])
  game.registerTool(имя, подсказка, function(x, y, z, hit) ... end)
                                          свой инструмент: выбирается в "Mod tool" (ПКМ), ЛКМ вызывает функцию
  game.material(имя) -> номер             номер материала по имени
  mat.brick, mat.wood, mat.wire, ...      номера материалов (пробелы в именах -> "_", например mat.hard_metal)

Координаты — в вокселях: x и z по земле, y вверх. Земля примерно на высоте 12.

5. Враги
--------
Тип врага описывается один раз (обычно в onInit), дальше игра сама его порождает по правилам spawn
или скрипт ставит врага вызовом game.spawnEnemy.

  game.defineEnemy("Имя", {
    kind = "chaser",        -- chaser: бежит к игроку и бьёт вблизи
                            -- shooter: держит дистанцию и стреляет (видно трассеры)
                            -- bomber: подбегает и взрывается
                            -- repairer: чинит разрушенное вокруг своего "дома", тушит огонь,
                            --           убегает от игрока (если damage = 0)
    hp = 60,                -- здоровье
    speed = 28,             -- скорость (вокселей/с; игрок бегает ~45)
    damage = 10,            -- урон за удар / выстрел
    range = 6,              -- дальность удара (shooter: дальность стрельбы, по умолчанию 90)
    attackRate = 1,         -- секунд между ударами / выстрелами
    accuracy = 0.6,         -- меткость стрелка 0..1
    sight = 220,            -- с какого расстояния видит игрока (вблизи 30 слышит через стены)
    size = 1,               -- размер 0.4..4 (1 = рост игрока)
    color = {150, 40, 40},  -- цвет R, G, B
    flying = false,         -- летает (дроны)
    breakWalls = false,     -- если застрял — пробивает стену
    fireproof = false,      -- не горит
    explodeOnDeath = 0,     -- радиус взрыва при смерти (0 = нет)
    repairRadius = 45,      -- repairer: размер района, который он чинит
    repairRate = 8,         -- repairer: вокселей в секунду
    spawn = {               -- без spawn враг появляется только через game.spawnEnemy
      where = "near_player",  -- near_player: кольцо вокруг игрока (minDist..maxDist)
                              -- anywhere: в любом месте карты
                              -- roof: на крышах около игрока    street: на асфальте около игрока
                              -- spawn: у точки появления игрока  damage: там, где недавно что-то сломали
      minDist = 70, maxDist = 180,
      max = 4,              -- сколько живых одновременно
      group = 1,            -- сколько появляется за раз
      interval = 12,        -- раз в сколько секунд пробовать
      chance = 1,           -- вероятность за попытку 0..1
      night = true,         -- только ночью (false — только днём, не указывать — всегда)
      rain = true,          -- только в дождь (false — только без дождя)
      afterDestroyed = 0,   -- только после того, как разрушено столько вокселей (с начала уровня)
      afterTime = 0,        -- только через столько секунд после начала уровня
      onMaterial = "brick", -- только на этом материале (верхний блок)
    },
  })

  game.spawnEnemy(тип, x, y, z) -> id       поставить врага (nil, если некуда / уже 64 врага)
  game.enemies([тип]) -> список             {id, type, x, y, z, hp, seesPlayer} всех живых врагов
  game.enemy(id) -> таблица или nil
  game.damageEnemy(id, урон)              game.removeEnemy(id) — убрать без смерти
  game.setEnemyGoal(id, x, y, z)          отправить врага в точку
  game.setEnemyHome(id, x, y, z)          его "дом": где бродит, а ремонтник — что чинит
  game.playerHealth() -> hp, max, мёртв   game.setPlayerHealth(hp)
  game.hurtPlayer(урон [, причина])

Оружие, взрывы, огонь, горящий бензин и машины (наезд) ранят врагов. Игрока ранят враги, огонь,
горящий бензин и взрывы; здоровье восстанавливается через 5 с без урона, после смерти — возрождение
через 4 с. В настройках можно выключить урон игроку ("Player can be hurt").
Готовый пример — мод mods\enemies.
