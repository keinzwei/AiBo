# AiBo 5.2.2 — Global Full-Map Exploration, Autonomous Hiding, B-Window Traversal & 3-Lane Coordinated Retakes

Rilis **AiBo 5.2.2** menambahkan 4 kemampuan taktis global di atas basis AiBo 5.2.1:

1. **Eksplorasi Global Seluruh Map (Tanpa Dikte Rute Statis)**
   - `PickMapObjectiveNode` kini memakai *team visit heatmap* global di seluruh graph map (`g_team_visits`) dengan skor *novelty*, jarak lintas map (`>= 520` unit), dan penyebaran rekan setim (*team dispersion*).
   - Bot CT maupun T secara alami menjelajahi seluruh area map (Mid, Upper/Lower Tunnel, T-Spawn, Long, Short, dan area lain di map mana pun), bukan hanya bolak-balik di Bombsite A, Bombsite B, dan Spawn.

2. **Kemampuan Bersembunyi & Ambush Otonom (`Hide & Ambush`)**
   - `AutonomousBrain` kini menghasilkan keputusan `shouldHide` dan `hideDuration` (3,5–6,5 detik) saat *DelayAmbush*, *SaveWeapon*, bertahan *post-plant*, atau saat HP rendah setelah kontak musuh (tanpa mengganggu pembawa C4 pre-plant).
   - Bot memilih titik lindung nyata (`FindCoverNode` / `FindDefendNode`), merunduk diam (`IN_DUCK`) untuk menyergap lawan, lalu segera keluar dari persembunyian begitu musuh terlihat atau situasi berubah.

3. **Penyeberangan B Window & Semua Ledge/Jendela CS 1.6**
   - Di `src/human_copycat.cpp`, *crouch-jump* (`IN_JUMP | IN_DUCK`) kini selalu aktif untuk jalur `PathFlag::Jump`, node `NodeFlag::Crouch`, serta ketinggian jendela/ledge (`dest.z > origin.z + 18`), sehingga bot dapat melompat menembus **B Window** (dan jendela/peti di map lain) dengan mulus tanpa terhalang `ShouldCrouchJump`.

4. **Serangan Retake CT 3 Arah Terkoordinasi (`RetakeGoalNode`)**
   - **Bom di Site B (`de_dust2`)**: CT yang masih hidup dibagi merata ke **3 jalur masuk** — **Double Door**, **B Window**, dan **Upper Tunnel**, lalu serentak masuk ke site untuk mendefuse.
   - **Bom di Site A (`de_dust2`)**: CT dibagi merata ke **3 jalur utama** — **A Short (Catwalk)**, **CT Spawn (A Ramp / Elevator)**, dan **A Long**, lalu serentak masuk ke site untuk mendefuse.
   - **Map lain (Global)**: Otomatis membentuk 3 jalur pendekatan dengan pemisahan sudut 120° mengelilingi posisi bom.
