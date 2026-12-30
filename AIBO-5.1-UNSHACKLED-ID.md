# AiBo 5.1 — UNSHACKLED FULL AUTONOMOUS AI

**AiBo 5.1** melepas batasan aturan developer warisan sehingga `AutonomousBrain` menjadi **pengambil keputusan utama (*primary decision-maker*)** di atas `HumanArena` dan FSM lama.

## Perubahan Utama di AiBo 5.1

1. **Primary Decision Authority & Legacy FSM Preemption** (`src/human_copycat.cpp`, `src/human_final.cpp`)
   - `HumanAutonomous::AutonomousGoalNode` menjadi prioritas #1 sebelum `HumanArena::Goal` dan `StrategicGoal`.
   - `AutonomousBrain` dapat menginterupsi task warisan `Camp`, `Pause`, dan `Hide` ketika tujuan otonom mendesak.
   - Aturan hardcoded khusus `de_dust2` (`PatrolMode` dan spot AWP tetap) otomatis mengalah saat `aibo_autonomous_unshackled 1` aktif.
2. **Keputusan Objektif Otonom: Fake Plant, Fake Defuse & Save Weapon** (`copycat_autonomous.h/.cpp`, `human_autonomous.cpp`, `human_copycat.cpp`)
   - Bot dapat memilih *Save Weapon* (menyelamatkan senjata utama ke sektor teraman dari `EpisodicSemanticMemory` saat kalah jumlah/peluang rendah), *Fake Defuse* (tap defuse singkat 0.35–0.65 detik untuk memancing T lalu duel), atau *Fake Plant* secara mandiri berdasarkan *World Model* dan *EnemyBelief*.
3. **Ekonomi & Investasi Senjata Otonom** (`copycat_autonomous.h/.cpp`, `human_autonomous.cpp`, `src/buying.cpp`)
   - `AutonomousBrain::planEconomy` menentukan `FullBuy`, `ForceBuy`, `HalfBuy`, `EcoSave`, atau `SniperInvest` berdasarkan uang pribadi, rata-rata ekonomi tim, estimasi nilai *Meta-Learner*, dan fase strategi — menembus aturan statis `HasGoodEconomics` dan `SniperQuota`.
4. **Full Motor Authority, Off-Graph Steering & Pelepasan Replay/Knife-Lock** (`human_autonomous.cpp`, `human_copycat.cpp`)
   - Skill temuan dari *Open-Ended Skill Discovery* kini memegang kendali motorik penuh (`authorityWeight = 1.0`), menggeser *clip replay* manusia saat aktif, melepas *knife-lock* kaku pada jarak duel dekat (`<= 135u`), dan mendukung *off-graph continuous steering* langsung menuju `targetAnchor` kontinu.

## CVar & Telemetri
- `aibo_autonomous_50 1` — mengaktifkan mesin otonom AiBo 5.x.
- `aibo_autonomous_unshackled 1` — mengaktifkan mode Unshackled 5.1 (default aktif).
- `aibo_autonomous_status` — menampilkan telemetri penuh termasuk jumlah `fake_obj`, `saves`, `eco`, dan `preempts`.
