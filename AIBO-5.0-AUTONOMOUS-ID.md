# AiBo 5.0 — FULL AUTONOMOUS AI

AiBo 5.0 mengubah AiBo dari bot berbasis aturan statis menjadi **Full Autonomous AI** yang mampu merumuskan tujuan sendiri, menyimulasikan masa depan lewat world model, menemukan skill baru secara terbuka, belajar lintas-map lewat meta-learning, mengingat lawan & pengalaman jangka panjang, serta mengevaluasi dan memperbaiki kesalahannya secara mandiri.

## 6 Pilar Arsitektur Inti (`src/copycat/copycat_autonomous.h/.cpp` & `inc/human_autonomous.h`, `src/human_autonomous.cpp`)

1. **Autonomous Decision & Goal Generation (`AutonomousGoalGenerator`)**
   - Menghasilkan 6 hipotesis tujuan kontinu (`AutonomousGoal`) secara dinamis dari vektor 8-dimensi (`Push`, `Control`, `Flank`, `TempoShift`, `UtilitySetup`, `TradeSupport`, `Anchor`, `Preserve`), koordinat target spasial kontinu, urgensi, dan skor kebaruan (*novelty*).
   - Mensintesis dan mengevolusi strategi multi-fase (`SynthesizedStrategy`) secara otomatis lewat *crossover* dan mutasi ketika *win rate* turun atau pola tim mulai terbaca lawan.

2. **Advanced World Model & Predictive Planning (`PredictiveWorldModel`)**
   - Melacak *belief state* lawan (`EnemyBelief`) beserta ekstrapolasi kinematik saat target tidak terlihat (*partial observability*).
   - Melatih model dinamika neural 2-layer secara *online* `(state, action) -> (nextState, reward, risk, epistemicUncertainty)` dengan *dual ensemble head* untuk mengukur ketidakpastian.
   - Menjalankan perencanaan *multi-step counterfactual rollout* (horizon 4 langkah) untuk memilih tujuan dan aksi dengan nilai *risk-adjusted* + *information gain* tertinggi.

3. **Open-Ended Skill Discovery (`OpenEndedSkillEngine`)**
   - Mengomposisikan 2–4 *micro-primitive* kontinu (`strafeArc`, `forwardDrive`, `crouchCadence`, `walkStealth`, `preaimLead`, `burstRatio`, `counterStrafe`, `utilityCue`) menjadi *composite skill* baru di luar aksi bawaan.
   - Memelihara arsip *MAP-Elites Quality-Diversity* (64 sel perilaku: agresi × mobilitas × jarak), mempromosikan skill dengan performa tinggi, dan memutasi/memangkas skill yang gagal.

4. **Reinforcement Learning & Meta-Learning (`ActorCriticMetaLearner`)**
   - Menjalankan *Online Actor-Critic* dengan *TD(λ) eligibility traces*, pembaruan kebijakan terklip (*clipped advantage*), dan *Prioritized Experience Replay* (256 transisi).
   - Menerapkan *first-order MAML / Reptile* (`metaWeights` + `fastWeights`) untuk adaptasi cepat saat berpindah map baru, sekaligus menala otomatis *learning rate*, *exploration temperature*, dan *curiosity weight*.

5. **Long-Term Memory & Adaptive Intelligence (`EpisodicSemanticMemory`)**
   - **Episodic Memory Bank** (512 episode) dengan pencarian *cosine similarity* dan transfer lintas-map (*universal semantic prior*).
   - **Opponent Fingerprinting** (`OpponentFingerprint`): memetakan agresi, gaya *peek*, kecenderungan *flank*, akurasi, dan prediktabilitas tiap lawan untuk menghasilkan *counter-bias* secara real-time.
   - **Map Sector Knowledge**: menyimpan bahaya, nilai kontrol, dan keberhasilan *ambush* per sektor map, dengan penyimpanan biner persisten `aibo5_autonomous.brain` ber-checksum FNV-1a (`ABO5`).

6. **Autonomous Self-Evaluation (`SelfEvaluationEngine`)**
   - Melakukan *causal failure attribution* setelah setiap duel/kematian (`WorldModelError`, `LowResource`, `Overexposure`, `PredictablePattern`, `SkillMismatch`, `WrongGoal`, `BadTiming`, `AimExecution`).
   - Menghitung *decision regret* dan *calibration error*, lalu menjalankan koreksi otomatis (*closed-loop*): memperkuat pelatihan world model, memutasi skill yang gagal, menaikkan entropi pola, atau menyesuaikan *risk aversion*.

## Konfigurasi & Perintah Konsol GoldSrc

- **CVar**: `aibo_autonomous_50` (default aktif mengikuti mode Human/Single-DLL).
- **Perintah konsol**: `aibo_autonomous_status` — menampilkan telemetri langsung untuk ke-6 pilar (tujuan yang dibuat, rollout world model, skill baru yang ditemukan/dipromosikan, update RL & meta-learning, memori episodik & lawan, serta evaluasi diri & penyebab kegagalan terakhir).
- **Kompatibilitas Regresi**: Semua blok `#if defined(YSTL_TESTS)` dipertahankan tanpa perubahan sehingga seluruh suite regresi AiBo tetap lulus 100%.
