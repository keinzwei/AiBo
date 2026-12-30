# AiBo 5.2.1 — Perbaikan Navigasi Map-Aware, Siklus Bom Penuh, Anti-Spam Flashlight & Policy Senjata/Double-Duck Otonom

Rilis **AiBo 5.2.1** memperbaiki 5 kelemahan gameplay yang ditemukan pada pengujian AiBo 5.2.0 di Counter-Strike 1.6:

1. **Navigasi Map-Aware (Bot tidak lagi "buta" arah)**
   - `BuildObservation` di `src/human_autonomous.cpp` kini memindai node objektif nyata dari graph map (`NodeFlag::Goal` untuk Bombsite A/B, `NodeFlag::Rescue`, atau node jauh di seberang map), sehingga `obs.objectivePos` selalu mengarah ke tujuan valid di map.
   - `AutonomousGoalGenerator` menghitung `targetAnchor` dengan progres nyata 65%–100% menuju objektif map, bukan offset acak di sekitar posisi spawn.
   - Off-graph steering (`allowOffGraphSteer`) kini dibatasi ketat hanya saat bot benar-benar berada di luar graph agar tidak pernah melawan jalur waypoint.

2. **Keluar dari T-Spawn & Komitmen Rute (`Goal Hysteresis`)**
   - `AutonomousGoalNode` menerapkan *goal commitment hysteresis* (7,5 detik) dan menolak node tujuan yang terlalu dekat (`< 320` unit dari posisi sendiri), serta `HumanCopycat::BeforeThink` tidak lagi memanggil `ClearSearchNodes()` ketika bot sudah berjalan menuju tujuan aktif.

3. **Siklus Bom Penuh (T Plant & CT Defuse)**
   - Pembawa C4 sebelum bom tertanam (`bot.has_c4_ && !IsBombPlanted()`) dan CT setelah bom tertanam (`team == CT && IsBombPlanted()`) kini diprioritaskan langsung ke `StrategicGoal()` / rute bombsite dan tidak pernah dibajak oleh `AutonomousGoalNode` maupun `preemptLegacyTask` (kecuali saat keputusan sadar *SaveWeapon*).

4. **Anti-Spam Flashlight Berbasis Pencahayaan Nyata**
   - `BuildObservation` membaca tingkat cahaya aktual dari `illum.GetSkyColor()` dan `graph[node].light` serta status `EF_DIMLIGHT`.
   - `CS16AffordancePolicy` memberi penalti berat (`-1.25f`) dan memblokir eksekusi `impulse 100` di area terang saat senter mati, hanya mengizinkan menyalakan senter di area gelap (cooldown 8 detik) atau mematikannya jika menyala di area terang.

5. **Policy RL Otonom untuk Senjata & Double-Duck / Crouch-Jump**
   - `AutonomousWeaponPolicy` (disimpan di `aibo5_autonomous.brain`, `kFormatVersion = 521u`, kompatibel mundur dengan `v500/v510/v520`) belajar memilih `Primary`, `Secondary`, `Knife`, atau `KeepCurrent` dari hasil damage & kill/death nyata dan terintegrasi langsung ke `Bot::SelectBestWeapon()` (`src/weapons.cpp`).
   - *Double-duck* (`doubleDuckProb`) dan *crouch-jump* (`crouchJumpProb`) kini dikendalikan langsung oleh evolusi `SkillGenome` di `AutonomousBrain` sambil menonaktifkan timer hardcoded lama di `src/human_copycat.cpp` saat mode unshackled aktif.
