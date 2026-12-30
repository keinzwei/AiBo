# AiBo 5.3.0 FINAL — Full Autonomous Human-Like AI for Counter-Strike 1.6

Rilis **AiBo 5.3.0 FINAL** menyempurnakan seluruh arsitektur AiBo 5.0–5.2.3 dengan 6 peningkatan final:

1. **Buttery Smooth First-Person (FPS) Camera & Movement**
   - Transisi kamera FPS di `src/human_copycat.cpp` kini menggunakan *critically-damped spring* dengan batas kecepatan sudut manusiawi (`±320°/s` yaw, `±180°/s` pitch, smoothing `0,115s`), menghilangkan guncangan kepala artifisial (*sine-wave head-bob*) saat diam maupun menoleh.
   - Transisi vektor gerak (`smooth_wish` `0,085s`) dan `preaimYawOffset` dihaluskan secara eksponensial sehingga sudut pandang FPS terasa sangat halus, presisi, dan natural.

2. **Sniper Positioning — Suicide ↔ Mid Double Doors**
   - Bot T secara aktif memanfaatkan **T-Spawn & Suicide** untuk *sniping* ke arah **Mid Double Doors**, dan Bot CT memanfaatkan **Mid Double Doors & CT Mid** untuk *sniping* ke arah **Suicide / T-Spawn** (prioritas duel sniper awal ronde + *auto-scope* saat siaga di vantage).

3. **B Window — B Site Access (T & CT)**
   - **B Window** (`-1180, 2180, 64`) masuk ke pool akses/flank untuk kedua tim (T dan CT) sekaligus jalur retake Site B, didukung *crouch-jump* jendela/ledge (`IN_JUMP | IN_DUCK`) yang mulus di kedua arah.

4. **Pit — Tactical Positioning (T & CT)**
   - **A Long Pit** dan **Pit Plat** terintegrasi penuh sebagai spot *hiding* sekaligus posisi *sniper* untuk **CT maupun T** untuk mengawasi **A Long** dan **Long A Double Doors** secara situasional.

5. **Natural Movement — Tactical-Only Double Duck**
   - Spam *double duck* dihentikan: *double duck* hanya aktif pada situasi taktis yang relevan (mendengar musuh atau mendekati area kontak) dengan jeda manusiawi yang bervariasi (`6,5–13,0` detik), membiarkan variasi jalan, lari, lompat, dan jongkok mengalir alami.

6. **Human-Like Non-Combat Actions & Animations**
   - Saat aman/idle di luar pertempuran, bot secara berkala dan tidak repetitif (jeda `11–22` detik, tidak mengulang aksi yang sama berturut-turut) menyemprotkan **Paint Spray** (`impulse 201`) ke lantai/dinding serta memainkan animasi **Knife Slash** (klik kiri `IN_ATTACK`) dan **Knife Stab** (klik kanan `IN_ATTACK2`).
