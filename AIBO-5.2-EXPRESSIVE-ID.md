# AiBo 5.2 — Autonomous Identity, Expressive Chat & Full CS 1.6 Affordance AI

AiBo 5.2 dibangun di atas basis **AiBo 5.1 Unshackled Full Autonomous** dengan menambahkan tiga mesin emergen tanpa aturan hardcoded developer:

## 1. Autonomous Identity Engine (`AutonomousIdentityEngine`)
- Bot menyintesis nama (nickname) sendiri secara otonom dari pola fonetik, clan tag, angka, dan fragmen gaya nama pemain manusia yang diamati di server (`observeHumanName`, `synthesizeIdentity`).
- Terintegrasi ke `src/manager.cpp` (saat pembuatan bot baru) dan `src/linkage.cpp` (pengamatan nama pemain manusia secara real-time), dengan fallback aman ke `HumanArena::GenerateUniqueNickname()`.

## 2. Full CS 1.6 Affordance RL Policy (`CS16AffordancePolicy`)
- Policy contextual linear-softmax 7 aksi untuk memanfaatkan seluruh affordance mesin CS 1.6 secara emergen:
  - `None`
  - `Spraypaint` (`impulse 201`)
  - `FlashlightToggle` (`impulse 100`)
  - `QuickSwitch`
  - `CrouchCelebrate`
  - `RadioCallout`
  - `DropWeaponForAlly`
- Tidak ada aturan hardcoded seperti `if (tripleKill) spray()`. Bot mempelajari kapan menyemprot paint spray (misalnya setelah Double Kill, Triple Kill, atau Ace saat area aman), menyalakan senter, quick-switch, atau melempar senjata ke rekan tim melalui **intrinsic expressive reward** dan **self-evaluation survival penalty** (`-1.60` jika mati dalam 2,8 detik setelah melakukan affordance).
- Bobot policy tersimpan permanen di `aibo5_autonomous.brain` (format versi `520`, kompatibel mundur dengan `v500` dan `v510`).

## 3. Autonomous Expressive Chat Engine (`AutonomousChatEngine`)
- Bot memantau obrolan pemain manusia secara real-time (`src/chatlib.cpp` -> `observeHumanChat`) dan mempelajari gaya bahasa/kosakata secara online menggunakan model Markov bigram + ring buffer anti-repetisi.
- Mampu memulai percakapan atau bereaksi terhadap momen pertandingan (Double Kill, Triple Kill, Ace, clutch, menang/kalah ronde) sesuai mood internal tanpa mengandalkan template respons statis.

## Konfigurasi & Telemetri
- **CVar baru**: `aibo_autonomous_expressive` (default `1`) — mengaktifkan/menonaktifkan identitas otonom, chat ekspresif mandiri, dan policy affordance CS 1.6.
- **Perintah konsol**: `aibo_autonomous_status` — menampilkan statistik live termasuk jumlah spray, ace, chat otonom, dan status pembelajaran policy.
- **Persisten**: `aibo5_autonomous.brain` (`kFormatVersion = 520u`).

## Verifikasi
- `autonomous_50` (9 suite, `-Wall -Wextra -Werror`): **PASS**
- `copycat_aim`, `copycat_learning`, `explore_dialogue`, `copycat_final` (`-DYSTL_TESTS`): **PASS**
- GoldSrc syntax check (Production & `-DYSTL_TESTS`) pada seluruh file yang dimodifikasi: **PASS**
