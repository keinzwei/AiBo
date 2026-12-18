# AiBo 5.2.3 — Suicide <-> Mid Doors Sniper Duel, A Long Pit & 21 Authentic de_dust2 Hiding Spots

Rilis **AiBo 5.2.3** melengkapi eksplorasi dan taktik `de_dust2` di atas basis AiBo 5.2.2:

1. **Eksplorasi & Duel Sniper Suicide <-> Mid Doors + A Long Pit**
   - Jalur **Suicide** (`-420, -220, 4`), **T-Spawn Mid Snipe** (`-480, -780, 100`), **CT Mid Doors** (`-430, 1080, -60`), **CT Mid** (`-430, 1520, -96`), serta **A Long Pit / Pit Plat** (`1420, 240, -180` & `1540, 360, -160`) kini masuk langsung ke pool eksplorasi novelty dan pool vantage sniper untuk **kedua tim (T dan CT)**.
   - Bot bersenjata sniper (`AWP`, `Scout`, `G3SG1`, `SG550`) secara otonom mengunci garis bidik (`desired = watch_angles`) dari T-Spawn/Suicide ke Mid Doors, dari CT Mid Doors ke T-Spawn/Suicide, maupun dari Pit ke A Long / Long Doors.

2. **13 Tempat Persembunyian CT (`de_dust2`)**
   - A Ninja, Goose, Barrels, Headshot / Default Boxes (Bombsite A)
   - Side Pit, Blue Box, Car (A Long)
   - Sandbags / Under A Short, CT Mid Corner (Mid)
   - Fence / Dog, B Closet / B Car, Back Plat, Big Boxes (Bombsite B)

3. **8 Tempat Persembunyian T (`de_dust2`)**
   - Pit, Pit Plat, Long Doors / Bedroom (A Long)
   - Green / Right Side Mid (Mid)
   - Lower Tunnels Corner, Upper Tunnels (B Tunnels)
   - B Window Scaffolding (CT Mid / B)
   - T Ramp / T Spawn Corner (T Spawn)

Saat mode bersembunyi aktif, bot memilih spot terdekat yang belum ditempati rekan setim, merunduk diam (`IN_DUCK`), dan langsung mengarahkan bidikan sesuai sudut pantau (`watch_angles`) spot tersebut.
