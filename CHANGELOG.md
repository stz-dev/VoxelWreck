# Changelog

## [1.0.0] — 2026-12-14

First public release.

### Added
- World slots: up to 10 worlds, random city or the classic map, 4 sizes (512×512 … 2048×1536); rename, copy, delete, import `.vxm`. Compressed world storage (40.6 MB → 99 KB for the classic map).
- Flowing fuel and water; Jerrycan and Water bucket tools; real fuel tanks in litres, leaking when damaged.
- Circuits as separate tools (Wire, Lever, Button, Lamp, Circuit eraser) with their own inventory tab.
- Enemies in the mod API: chaser, shooter, bomber, repairer; spawn rules and stats. Example mod `mods/enemies`.
- Player health, death and respawn; option "Player can be hurt" in Settings.
- Mouse-aim flight for the plane and helicopter; the tank turret follows the camera.

### Changed
- Buildings without supports now collapse reliably.
- Chunk meshes are kept in shared GPU buffers and drawn with multi-draw calls: no more stutter every 1–2 s, wide views 36–47 → 49–64 FPS.
- Memory use on the medium world 2.1 GB → 1.63 GB.
- Large fires stay playable (7000 fires: 21–55 FPS); level restart during a big fire 6 s → 0.8 s.
- Boat no longer drifts sideways; reworked plane and helicopter physics.
