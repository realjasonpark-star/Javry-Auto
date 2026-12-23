# Javry Auto (VST3)

> **ISO 226 Auto Equalizer** · 실시간 등청감(ISO 226:2003) 자동 EQ + 은은한 Javry 아날로그 배음
> Javry Gold v2 엔진 계승 (8x half-band FIR oversampling · Class-A · Transformer Flux · 6-harmonic soft saturation)
> 2U **로즈 핑크 브러시드 메탈** 랙 UI · 단일 AUTO 노브 1개 · 리사이즈(2:1 고정) · Windows x64 VST3 / Standalone · JUCE 8.0.4 · C++20

재선님의 VST3 플러그인 **Javry Auto**입니다. `Javry Gold` 패밀리의 2U 랙 전면 패널(실사 사진 리터칭)을
**고급스러운 핑크색 브러시드 메탈(로즈 핑크 사틴 알루미늄)** 로 리컬러하고, 오른쪽에 **AUTO 노브 단 1개(0 ~ 12 = 0 ~ 100 %)**,
왼쪽에 **30단계 듀얼 LED 레벨 미터(LEFT/RIGHT)**, 가운데에 **상태 LED 6개**와 **녹색 백라이트 도트매트릭스 LCD**를 배치했습니다.
DSP는 `Javry Gold v2` 엔진을 그대로 계승한 뒤, **실시간 ISO 226 등청감 곡선 자동 EQ (`AutoEqEngine`)** 를 추가했습니다.
**노브 하나(AUTO)** 로 실시간 오토 EQ 개입량(0 ~ 100 %)과 은은한 Javry 아날로그 배음(0 ~ +3 dB drive)을 함께 조절합니다.

---

## 1. 한눈에 보기

| 항목 | 내용 |
|---|---|
| 제품명 | **Javry Auto** |
| 제조사 / 브랜드 | `JasonPark Audio` / `Javry Audio` |
| 플러그인 코드 | `Jvra` (제조사 코드 `Jprk`, `com.jasonparkaudio.javryauto`) |
| 포맷 | VST3 / Standalone (Windows x64), Stereo In/Out (Mono In/Out 지원) |
| 버전 | 1.0.0 |
| 컨트롤 | **AUTO 노브 1개** (`autoAmount`, 0.0 ~ 12.0 = 0 ~ 100 %, 0.1 스텝, 기본 12.0 = 100 %) |
| 노브 연계 | AUTO 0 ~ 12 → 오토 EQ 개입 0 ~ 100 % **+ Javry 드라이브 0 ~ +3.0 dB** (12 = +3 dB, THD 0.33 % @ −6 dBFS) |
| 내부 처리 | **64-bit `double`** 전 구간 · 8x/4x/2x/1x 자동 오버샘플링 (내부 레이트 항상 ~352.8–384 kHz) |
| 레이턴시 | 8x: **224 샘플** (44.1k 5.08 ms / 48k 4.67 ms) · 4x: 192 (2.18 / 2.00 ms) · 2x: 128 (0.73 / 0.67 ms) · 1x: 0 · **오토 EQ는 최소위상(IIR)이라 레이턴시 0 추가** |
| 안티에일리어싱 | 하프밴드 FIR 257탭 · Kaiser β=10.5 · 스톱밴드 ≤ −107.5 dB · 측정 폴드백 억제 **102.8–121.0 dB** |
| 검증 | C++ DSP 테스트 **296 / 296 통과** (Zig Clang 22 `-std=c++20 -O2 -Wall -Wextra`, 경고 0) |
| UI 프리뷰 | `downloads/javry_auto_2u_preview.png` (1408×704, 1408×704 디자인 그리드 1:1) |
| 상태 | 로컬 `main` 커밋 완료 · **`git push` 보류** (저장소 생성 안내 대기) |

---

## 2. UI 구성 (디자인 그리드 1408 × 704, 시그니처 실사 핑크 메탈 2U 전면 패널 기반)

배경(`Resources/panel_bg.png`, 1408×704 RGB)은 시그니처 레퍼런스 사진을 리터칭한 **로즈 핑크 브러시드 메탈** 2U 패널입니다.
왼쪽의 잉크 드로잉 초상화 스케치, `ISO226 Auto Equalizer` 캘리그래피, `FEELGHOODMUSIC.`, `JasonPark`,
브러시드 헤어라인 질감·랙 이어/장착 슬롯·육각 나사·검은 LCD/LED 베젤·꺼진 LED 돔·AUTO 노브가 그대로 들어 있습니다.
(실시간 요소 — LED 점등, LCD 도트 문자, 노브 포인터 — 는 에디터가 배경 위에 직접 그립니다.)

- **헤더 인쇄**: **`ISO226 Auto Equalizer`** (왼쪽 위 필기체)
- **노브 라벨**: **`AUTO`** (흰 실크스크린, 눈금 `0 / +3 / +6 / +9 / +12` = 0 ~ 12 스케일)
- **`FEELGHOODMUSIC.` · `JasonPark` 스크립트 로고 · 미터 눈금/상태 라벨** 그대로 유지
- 에디터 창 크기를 바꿔도 2:1 비율 고정 (기본 704×352 = 50 %, 범위 480×240 – 2112×1056)
- 모든 드로잉·마우스 히트테스트는 논리 좌표(1408×704) 기준 단일 `AffineTransform` 스케일이라 어느 크기에서도 1픽셀 어긋남 없이 선명하게 렌더링

### 왼쪽 — 듀얼 LED 레벨 미터 (LEFT / RIGHT)
- 사진과 동일한 30단계 눈금: `-∞, -55, -50, -45, -25, -24, -23, … -2, -1, 0` (초록 `-∞ ~ -11` · 노랑 `-10 ~ -7` · 빨강 `-6 ~ 0 dBFS`)
  (30개 돔이 DSP의 37단계 미터 테이블을 `kLedDspSeg[]`로 1:1 매핑: 앞 4개 `-∞/-55/-50/-45`, 나머지 26개는 `-25 … 0` 1 dB 스텝)
- **빠른 아날로그 피크 LED 발라스틱스** (Javry Gold v2 그대로)
  - 어택 τ 0.3 ms (0 dBFS 스텝 → −1 dB **1.33 ms**, 4.67 ms OS 레이턴시 보정 후)
  - 릴리스 **111.1 dB/s** (20 dB 하강 **186 ms**) · 피크 홀드 0.75 s 후 같은 속도로 하강 · 잔광 18 ms · UI 60 Hz
  - 오디오 스레드 → UI: 락프리 `std::atomic` + **CAS max transient latch** (`takeTransientPeakDb()` atomic exchange)

### 가운데 — 상태 LED 컬럼 (6개)
| LED | 점등 조건 |
|---|---|
| **44/88** | 호스트 샘플레이트가 44.1 / 88.2 kHz |
| **48/96** | 그 외 (48 / 96 / 176.4 / 192 / 352.8 / 384 kHz) |
| **EXT** | 비표준(가변) 외부 클럭 샘플레이트 감지 시 |
| **LOCK** | 내부 오버샘플링 필터 락 (DSP 준비 완료) |
| **20+** | AUTO 활성 (노브 > 0 → 오토 EQ + 연계 아날로그 배음 동작) |
| **MAX** | 출력 피크가 0 dBFS 부근(−0.3 dBFS 이상)에 도달 |

### 중우측 — 녹색 백라이트 LCD (도트매트릭스 5×7 폰트 내장, `%` 글리프 추가)
- **1행 (큼)**: **`AUTO 75% +3.8dB`** — AUTO 노브 강도(%) + **현재 가장 크게 개입 중인 밴드의 보정 dB**(실시간, 부호 포함, ±5 dB 클램프)
  (16자 `AUTO 100% +3.8dB`까지 들어가도록 필요 시 도트 피치를 자동으로 살짝 줄여 맞춤)
- **2행**: `48.0kHz 8xOS 64BIT ISO226` — 실제 호스트 샘플레이트 · 오버샘플링 배수 · 64-bit 내부 연산 · ISO 226 오토 EQ

### 오른쪽 — 단일 AUTO 노브
- 실사 사진의 노브 베젤 위에 **정밀 로터리 노브 1개** (`AUTO`, 0.0 ~ 12.0)
- 스케일: 사진 눈금 실측 기준 129.3°(0) → 270.0°(+6, 위) → 411.3°(+12), 13개 눈금 = 1단위씩
- 아이보리 포인터: 노브 바디(배경 사진) 위에 값 각도로만 회전. **호버 시 흔들리지 않음**
- 조작: 세로/가로 드래그, **마우스 휠**, **더블클릭 → 0 (바이패스)**

---

## 3. DSP 설계

### A. Javry Gold v2 엔진 (그대로 계승, `AUTO = 0`에서 순수 골드 엔진과 동일)
1. **8x linear-phase half-band FIR 오버샘플링** (257탭 · Kaiser β=10.5 · 컷오프 0.25 cyc)
   - 44.1/48k → 8x (352.8/384 kHz) · 88.2/96k → 4x · 176.4/192k → 2x · 352.8/384k → 1x
   - 통과대역 리플 0.00003 dB (0–0.227 cyc), 0.273 cyc 이상 스톱밴드 **−107.5 dB**, 레이턴시 **224/192/128/0**
2. **드라이브 커브** `G = 1 + 8.009x − 3.828x²` (x = dB/12) + 채널 게인 공차 ±0.03 dB
3. **프리/디엠퍼시스 정확한 역필터 쌍** (LS +1.2 dB @150 Hz · Bell +2.0 dB @3.2 kHz · HS +2.5 dB @6.5 kHz)
4. **Discrete Class-A 비대칭 트랜스컨덕턴스 입력단** (`atanh`, a=0.09, b=0.020 ±3 %)
5. **Transformer core / magnetic flux 포화** (2.5 Hz 누설 적분기, φₙ = 40φ, kF=0.001, φs=2.5)
6. **Javry Gold 6-harmonic smooth-knee soft saturation** (`C³`, 비대칭 양방향: H2 > H3 > H4 > H5 > H6 테이퍼)
7. **2.5 Hz TPT DC 블로커**
8. **ISO 226 등청감 보정 오토 게인 서보** (6단 RBJ 가중 필터, τ 0.30 s → 가중 음량 일치)
9. **호스트 레이트 C² 소프트 출력 천장** (|x| ≤ 1.0 투명, 0 dBFS 초과분은 점근 1.15)
10. **빠른 LED 미터 발라스틱스** (어택 1.33 ms · 릴리스 186 ms · 홀드 0.75 s · CAS latch)

### B. `AutoEqEngine` — 실시간 ISO 226 등청감 자동 EQ (호스트 레이트, 스테레오 링크)

**1) 계측 (드라이 입력, L+R 파워 합산 = 스테레오 링크)**
- **5밴드 8차 SVF 밴드패스 필터뱅크** (TPT SVF 4단 캐스케이드, 48 dB/oct, 링잉·지터 없음)

| 밴드 | 범위 | 중심 | 기능 |
|---|---|---|---|
| B0 Sub/Low | 35–120 Hz | 70 Hz | 저역 보정 (low shelf) |
| B1 Low-Mid | 250–500 Hz | 350 Hz | 머드 컷 (bell 350 Hz Q 1.5) |
| B2 Mid | 800–1500 Hz | 1000 Hz | **기준 밴드** (1 kHz) |
| B3 Presence | 1.5–4 kHz | 2500 Hz | 피로 대역 컷 (bell 2.5 kHz Q 1.2) |
| B4 Air | 8–16 kHz | 12000 Hz | 에어 보정 (high shelf 7.5 kHz) |

- **단기 음량(LUFS 근사)**: 300 ms RMS → 청취 phon 추정 `phon = clamp(90 dBFS-RMS + 90, 40, 90)` (0 dBFS RMS ≙ 90 phon, −20 dBFS ≙ 70 phon)
- 밴드 에너지 스무딩 τ 80 ms · 음량 스무딩 τ 300 ms

**2) ISO 226:2003 등청감 타깃 (표준 공식 그대로, 29개 1/3 옥타브 주파수)**
```
Lp = (10/af)·log10( 4.47e−3·(10^(0.025·Ln) − 1.15) + (0.4·10^((Tf+Lu)/10 − 9))^af ) − Lu + 94
delta_b(phon) = Lp(f_b, phon) − Lp(1 kHz, phon)      [dB]
```
- 지각적으로 평탄한 타깃 = 모든 밴드가 같은 phon: `L_b − L_ref → delta_b(phon)`
- 70 phon 기준: 70 Hz **+20.6 dB**, 350 Hz +3.45, 1 kHz 0, 2.5 kHz **−2.57**, 12 kHz +8.0 / 11 kHz +10.1
- 음량이 낮을수록 저역 오프셋이 커짐 (40 phon +31.0 dB → 90 phon +13.3 dB @ 70 Hz): **저음량에서 저역·저중역 보상이 커지고, 고음량에서는 2~4 kHz 피로 대역 컷이 상대적으로 두드러짐**

**3) 제어 (입력 통계 피드포워드 → 피드백 루프 없음)**
```
err_b        = (L_b − L_ref) − delta_b(phon)
targetGain_b = clamp( −0.60 × deadband(err_b, ±0.5 dB) × AUTO비율 , ±5.0 dB )
```
- **데드밴드 ±0.5 dB**: 이미 등청감 균형이 맞는 믹스는 건드리지 않음
- **어택 60 ms** (보정 크기가 커질 때) / **릴리스 300 ms** (돌아올 때) → 펌핑·AM 리플 없음
- **무음 게이트** (블록 레벨 또는 단기 음량 < −70 dBFS): 보정을 0 dB로 완만히 릴리스 (잔향/노이즈 잔여분으로 인한 오작동 없음)

**4) 적용 (호스트 레이트 패러럴 4밴드 다이내믹 EQ, 밴드별 믹스 게인을 샘플 단위 선형 램프 → 지퍼 노이즈·클릭 0)**
- B0 one-pole low shelf 110 Hz (35–120 Hz) · B1 SVF bell 350 Hz Q 1.5 · B3 SVF bell 2.5 kHz Q 1.2 · B4 one-pole high shelf 7.5 kHz (8–16 kHz)
- `y = x + K0·LP + K1·BP1 + K2·BP3 + K3·HP` (K = 10^(gain/20) − 1)

**5) ISO 등청감 자동 메이크업 서보**
- EQ 입력(골드 서보 후)과 EQ 출력(메이크업 전)의 **ISO 226 가중 음량**을 비교해 `sqrt(P_in/P_out)` 로 보정 (τ 0.40 s 파워 스무딩 / 0.12 s 게인 스무딩, ±12 dB 클램프)
- 오토 EQ가 움직여도 **지각 음량은 그대로** (측정 편차 +0.02 ~ +0.03 dB). `AUTO = 0`이면 입력=출력이므로 정확히 1.0 (골드 엔진 거동 불변)

**6) 단일 AUTO 노브 (0 ~ 12)**
- **오토 EQ 개입량**: 0 ~ 100 % (위 보정식에 선형 비례; 0 = 완전 바이패스)
- **연계 Javry 아날로그 배음**: `drive = linkedDriveDb(AUTO) = AUTO × 3/12 dB` → AUTO 12에서 **+3.0 dB** (THD 0.33 % @ −6 dBFS, H2~H6 테이퍼), AUTO 0에서 0 dB (투명, THD 0.045 %)

**실시간 안전성**: `processBlock` 내 메모리 할당 0 · 락 0 (prepare에서 모든 버퍼 선할당) · `ScopedNoDenormals` · NaN/Inf 입력 방어 · 파라미터 20 ms 스무딩.

**CPU 부하** (Zig Clang −O2, 싱글코어, 5초 스테레오 핑크노이즈 @48 kHz, AUTO 12 + 연계 +3 dB): **~14.7 % of one core (6.8× real-time)**.

---

## 4. 수치 검증 결과 (`tests/dsp_test.cpp`, **296 / 296 통과**)

```
zig c++ -std=c++20 -O2 -Wall -Wextra -I Source tests/dsp_test.cpp -o JavryAutoDspTest && ./JavryAutoDspTest
```

### Part 1 — Javry Gold v2 엔진 회귀 (AUTO = 0, 기존 Javry 검증 전원 PASS)

| 항목 | 결과 |
|---|---|
| 하프밴드 FIR 설계 | DC 이득 1.000000, 대칭 오차 0, 통과대역 리플 0.00003 dB, 0.25 cyc −6.0206 dB, 스톱밴드 **−107.5 dB** |
| 오버샘플링 · 레이턴시 | 44.1k/48k 8x→224 · 88.2k/96k 4x→192 · 176.4k/192k 2x→128 · 352.8k/384k 1x→0, 임펄스 피크 = 보고 레이턴시 정확히 일치, 오토 EQ 레이턴시 추가 0 |
| 0 dB 투명성 | 20 Hz–20 kHz **+0.030 dB 평탄** · THD −6/−3/0 dBFS **0.0454 / 0.0674 / 0.1038 %** |
| 드라이브 스윕 (1 kHz −6 dBFS) | +0: 0.0454 % · +3: 0.3323 % · +6: 3.8422 % · +9: 7.5113 % · +12: 8.8867 %; +6/+9/+12 모두 **H2 > H3 > H4 > H5 > H6**, H7/H8 < H6, peak ≤ 0.5031 |
| 0 dBFS @ +12 dB | THD 21.8 %, 피크 스무드 수렴, 하드 클립 0 (soft ceiling) |
| 에일리어싱 (15 kHz + drive) | 44.1k +6/+12 dB: **−139.5 / −135.6 dBc** (118.4 / 121.0 dB 억제) · 48k: **−140.5 / −119.6 dBc** (117.2 / 102.8 dB 억제) |
| ISO 226 가중 필터 | 44.1/48k rms **0.40 dB** (max 0.81) · 96k rms 0.61 dB |
| 등청감 오토 게인 (골드 서보) | 100 Hz / 1 kHz / 4 kHz / 8 kHz × 0..12 dB 편차 **+0.04 dB** (기준 ±0.3 dB) |
| DC 블로킹 | DC 0.25 → 1 s 후 2.78e−7 · +12 dB 비대칭 포화 후 DC 6.35e−10 |
| LED 미터 | 0 dBFS → +0.032 dB · −20 dBFS → −19.97 dB · 어택 **1.33 ms** · 릴리스 **186.0 ms** · 홀드 0.75 s 후 −16.07 dB · 1샘플 스파이크 latch −1.09 dBFS → exchange 초기화 |
| 스테레오 공차 | L−R = +0.060 dB (+0.03/−0.03) · 2차 배음 3.9 % 차이 |
| 안전성 | NaN/Inf/비정규 → 유한 출력 · +6 dBFS 핫 입력 @ +12 dB → 피크 1.1499 |

### Part 2 — 실시간 ISO 226 오토 EQ (`AutoEqEngine`)

**ISO 226 곡선 · 분석 필터뱅크**
- 1 kHz 기준 오프셋 0.00 dB · Lp(1 kHz) = phon (40/70/90 dB 정확) · 70 phon 스팟: 70 Hz +20.61 / 350 Hz +3.45 / 2.5 kHz −2.57 / 11 kHz +10.14 dB
- 40→90 phon에서 70 Hz 오프셋 +31.0 → +13.3 dB (음량 의존성 17.7 dB), 2.5–4 kHz는 전 음량에서 음수(가장 민감한 대역)
- 5밴드 8차 SVF: 중심 캘리브레이션 오차 ≤ 0.03 dB · 밴드 간 누설 최악 **−40.8 dB** · −3 dB 엣지: 35–120 Hz (−4.3 dB), 250–500, 800–1500, 1.5–4k, 8–16k (정확히 −3.00 dB @ 8k/16k)

**장면별 수렴 (AUTO = 12, 4~5 s 스테디 스테이트)**

| 장면 | 청취 phon | 밴드 게인 (low / low-mid / presence / air) | 밴드 오차 (입력 → 출력) |
|---|---|---|---|
| 핑크 −24 dBFS | 65.8 | **+5.00 / +1.70 / −2.32 / +4.96** dB | low −19.2→−15.5 · mid −2.8→−1.0 · pres +4.3→+3.6 · air −8.6→−6.3 |
| 핑크 −12 dBFS | 77.8 | **+5.00 / +0.90 / −2.10 / +3.95** dB | low −14.8→−11.0 · mid −1.5→−0.1 · pres +4.0→+3.2 · air −6.9→−5.1 |
| 핑크 −3 dBFS | 86.8 | **+5.00 / +0.31 / −1.93 / +3.15** dB | low −11.5→−7.8 · mid −0.4→+0.5 · pres +3.7→+3.0 · air −5.5→−3.9 |
| 머드한 믹스 (350 Hz +8 dB, 72 phon) | 72.4 | low-mid **−4.24** (목표 −4.25) | err350 **+7.56 → +3.74 dB** |
| 쏘는 믹스 (2.5 kHz +8 dB, 72 phon) | 72.1 | presence **−4.36** (목표 −4.36) | errPres **+7.77 → +4.10 dB** |
| 이미 등청감 균형인 믹스 (72 phon) | 72.0 | 최대 \|gain\| **0.02 dB** (데드밴드) | 출력 오차 최대 0.51 dB 유지 |
| 베이스 과다 (+10 dB) | 81.5 | low **−5.00** (클램프) | +9.8 → +6.9 dB |
| 에어 과다 (+10 dB) | 74.5 | air **−5.00** (클램프) | +9.9 → +8.1 dB |
| 머드 @84 phon / 하쉬 @84 phon | 84.7 / 84.3 | −4.30 / −4.35 dB | — |

- **음량 의존성**: low-mid 부스트 +1.70 → +0.90 → +0.31 dB, air 부스트 +4.96 → +3.95 → +3.15 dB (레벨이 올라갈수록 등청감 곡선이 평탄해지는 방향)
- **AUTO 스케일링**: 0 → 0.000 dB (정확히 바이패스) · 3 (25 %) → −1.061 · 6 (50 %) → −2.122 · 12 (100 %) → −4.244 dB (정확히 선형)
- **어택/릴리스**: 무음→머드 63 % 도달 **80 ms** · 90 % **210 ms** · 오버슈트 0 · 릴리스 63 % **140 ms** (τ 300 ms) · +0.3 s −1.56 dB (이론 −1.56) · +1.5 s −0.028 dB · 무음 중 low shelf 게인 잔류 0.001 dB
- **클릭/팝 없음**: 무음→어택 최대 슬롯 변화량 = 입력 기울기의 **1.13배** · 피크 0.323 (오버슈트 없음) · 공격 전 출력 디지털 블랙 · AUTO 노브 0→12 즉시 전환 시 1.09배
- **AM 리플/펌핑 없음**: 스테디 1 kHz 톤 20 ms 엔벨로프 리플 **0.0003 dB p-p** · 밴드 게인 리플 0.0000 dB p-p · 머드 믹스 게인 리플 **0.0005 dB p-p** · 핑크 노이즈 게인 변동 0.73 / 0.53 dB p-p (통계 변동), 평균 드리프트 −0.099 dB
- **스테레오 링크**: L-only −12 dBFS == 듀얼 모노 −15.01 dBFS (게인 차 **0.000 dB**) · 비대칭(L=균형, R=머드)에서 합산 파워 오차 일치(0.026 dB), 목표 게인 −2.83 dB, 350 Hz 트랜스퍼 L −1.50 / R −1.56 dB (게인 −2.83 + 메이크업 +1.29 = −1.54 dB)
- **자동 메이크업 (ISO 가중 음량 일치)**: 핑크 −24 **+0.028** · 핑크 −12 **+0.023** · 머드 **+0.030** · 하쉬 **+0.030** · 베이스 과다 **+0.030 dB** (기준 ±0.5 dB)
- **연계 아날로그 배음**: AUTO 12(+3 dB) THD **0.3323 %** (H2 0.2387 > H3 0.2046 > H4 0.0747 > H5 0.0581 > H6 0.0413 %, H7 0.0261 %) · AUTO 6(+1.5 dB) THD 0.0998 % · AUTO 0 0.0454 % · 풀체인(AUTO 12: EQ+연계 드라이브) THD 0.4672 %, H2 0.3361 % > H3 0.2988 %
- **샘플레이트**: 44.1 kHz / 96 kHz에서 동일하게 gain350 −4.24 dB, err +7.6 → +3.7 dB · 레이턴시 224 / 192
- **안전성**: NaN/Inf/비정규 입력 → 유한 출력 · +6 dBFS 핫 입력 → 피크 1.1500 (소프트 천장)
- **CPU**: 5 s 스테레오 48 kHz → **735 ms (14.7 % of one core, 6.8× real-time)**

**JUCE 컴파일 검증**: `PluginProcessor.cpp` / `PluginEditor.cpp`를 JUCE 8.0.4 헤더로 Zig Clang 22 `-std=c++20 -O2 -Wall -Wextra -c` 컴파일 → **오류 0 · 경고 0**.

---

## 5. 파일 구성

```
Javry_Auto/
├─ CMakeLists.txt                 JUCE 8.0.4 · C++20 · VST3+Standalone · JavryAutoDspTest 옵션
├─ ci/build_windows.ps1           GitHub Actions(Windows)용 빌드·패키징 스크립트 (VS 2019/2022/2026 자동 감지)
├─ build_vst3.bat                 로컬 Windows 더블클릭 빌드 도우미
├─ .github/workflows/build-vst3.yml
├─ Resources/panel_bg.png         핑크 메탈 2U 전면 패널 배경 (1408×704 RGB)
├─ Source/
│   ├─ JavryAutoDsp.h             핵심 DSP (JUCE 무관, 64-bit double, Gold v2 엔진 + AutoEqEngine)
│   ├─ PluginProcessor.h / .cpp   APVTS 파라미터 · AUTO→연계 드라이브 · 레이턴시 보고 · 미터/활동 getter
│   └─ PluginEditor.h / .cpp      2U 핑크 메탈 에디터(리사이즈 2:1) · 30×2 LED 미터(60 Hz) · 상태 LED · 도트매트릭스 LCD · AUTO 노브
├─ tests/dsp_test.cpp             수치 검증 스위트 (296개 체크)
└─ README.md
```

워크플로 초안: `drafts/javry-auto-workflow/build-vst3.yml` (GitHub 웹 커밋용 최소 워크플로)

---

## 6. 빌드 & 설치

- **GitHub Actions**: 저장소에 푸시하면 `windows-latest`에서 자동 빌드 → 아티팩트 `Javry_Auto_VST3_Windows_x64`
  (Pickle GitHub App 토큰에는 `workflows` 권한이 없어 `.github/workflows/build-vst3.yml`은 웹에서 올린 커밋을 유지합니다.)
- **로컬 Windows**: `build_vst3.bat` 더블클릭 (CMake 3.22+ & Visual Studio C++ 워크로드 필요, 첫 실행 시 JUCE 8.0.4 다운로드)
- **설치**: 생성된 `Javry Auto.vst3` 폴더를 `C:\Program Files\Common Files\VST3\`에 복사 → DAW에서 VST3 재스캔
- **테스트만**: `zig c++ -std=c++20 -O2 -Wall -Wextra -I Source tests/dsp_test.cpp -o JavryAutoDspTest && ./JavryAutoDspTest`
  또는 `cmake -B build -DJAVRY_AUTO_BUILD_TESTS=ON && cmake --build build --target JavryAutoDspTest`

## 7. 다음 단계

1. 프리뷰(핑크 메탈 · `ISO226 Auto Equalizer` · LCD `AUTO 75% +3.8dB`) 확인
2. GitHub 저장소 생성 + 워크플로 커밋 후 `git push` → Windows VST3 빌드 → DAW에서 청감 확인
3. 피드백이 있으면 밴드 강도(0.60 배율 · ±5 dB 클램프)나 핑크 톤을 미세 조정
