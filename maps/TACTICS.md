# FM07 Engine-Verified Tactic Guide: **4-1-2-2-1 (4-3-3 DM Wide)**

Built directly from Football Manager 2007's match-engine math (`FUN_00ab60d0`, `FUN_00a7db60`, `FUN_00a90390`, `FUN_00a998a0`) and designed to pair with the `match_ai` anti-rubberband patch.

---

## 1. Formation & Shape

```text
             [ ST ]
      [ AML ]      [ AMR ]
         [ MCL ] [ MCR ]
             [ DMC ]
   [ DL ] [ DCL ] [ DCR ] [ DR ]
             [ GK ]
```

### Why This Shape Works in FM07
* **Byline Cutbacks (`SquarePassPriority`):** Wide attackers (`AMR`/`AML`) drive into the `< 180` unit goal-line / `> 125` lateral zone to square the ball across the box to central runners (`ST` + box-to-box `MC`).
* **1-Striker Run-in-Behind Trigger (`FUN_00a998a0`):** Formations with `< 2` strikers (`team + 0x9CC < 2`) unlock a dedicated `300`-unit vertical channel run toward the goal line for the lone `ST` whenever a teammate enters the attacking third.
* **Vertical Layering (`FUN_00a99230` & `FUN_00a998a0`):** Staggered mentalities across `DC -> DMC -> FB -> MC -> AM -> ST` align cleanly with the engine's `3x4` bilinear pitch grid so lines never overlap or leave gaps.

---

## 2. Team Instructions

| Setting | UI Value (1–20 Scale) | Match-Engine Reason |
| :--- | :--- | :--- |
| **Mentality** | **Attacking** (`13–14`, 1st notch) | Sets defensive line anchor `local_1c = (14 + 10) * 15` and tightens vertical compactness `220 - Mentality * 3` (`FUN_00a998a0`). |
| **Creative Freedom** | **Normal** (`11–12`) | Avoids the `> 14` pass-safety threshold divider when under pressure (`FUN_00ab60d0`). |
| **Passing Style** | **Short / Mixed** (`7–8`) | Unlocks short-range pass bonuses (`<= 8`) and suppresses low-percentage `500+` unit long balls. |
| **Tempo** | **Quick** (`15–16`) | Reduces each player's ball-carrier action delay (`+0xE98`) by `5–6` ticks (`FUN_00a90390`). |
| **Width** | **Normal** (`12–13`) | Gives `AMR`/`AML` space to reach the `> 125` lateral cutback zone while keeping central runners within `< 140` of goal center. |
| **Closing Down** | **Often** (`15–16`) | Pushes AI ball-carriers into the "under pressure" branch of `FUN_00ab60d0`, forcing panic clearances. |
| **Time Wasting** | **Rarely** (`3–4`) | Prevents touchline ball-shielding / deliberate throw-in deflections (`+0x1034`). *(Switch to **Often** `16` at `80'+` when protecting a 1-goal lead.)* |
| **Defensive Line** | **Push Up** (`14–15`) | Compresses vertical space (`team + 0x718`) so `DMC` and `MC`s recover second balls immediately. |
| **Tackling** | **Normal** | Hard tackling adds `+50` to foul/card rolls (`FUN_00a89d60`). |
| **Focus Passing** | **Mixed** | Allows balanced distribution to whichever flank is open (`0x200`). |
| **Marking** | **Zonal Marking** | Preserves defensive shape against AI flank swaps (`0x1000`). |
| **Target Man Supply** | **Run Onto Ball** | Feeds channels in front of the lone `ST`. |
| **Tick-Boxes** | **Use Playmaker:** Checked<br>**Use Target Man:** Checked<br>**Tight Marking:** Unchecked<br>**Counter Attack:** Unchecked<br>**Play Offside:** Unchecked | `Use Playmaker` (`MCR` or `MCL`) adds `+500..+750` pass priority; `Use Target Man` (`ST`) adds `+500` priority on forward runs. Tight Marking is applied selectively per-player below. |

---

## 3. Player Instructions (Exact FM07 UI Controls)

*(Note: 3-notch sliders map internally to **`Rarely = 0`**, **`Mixed = 10`**, **`Often = 20`**.)*

### **GK**
* **Mentality:** `7` | **Creative Freedom:** `4` | **Passing Style:** `6` (Short) | **Closing Down:** `6` (Rarely)
* **Distribution:** **Defender Collect** *(keeps short build-up possession rather than low-% long kicks)*.

### **DCR & DCL (Center-Backs)**
* **Mentality:** `8` | **Creative Freedom:** `5` | **Passing Style:** `5` (Short) | **Closing Down:** `10` (Mixed)
* **Tackling:** `Team` *(unchecked)*
* **Forward Runs:** `Rarely` | **Run With Ball:** `Rarely` | **Long Shots:** `Rarely` | **Through Balls:** `Rarely` | **Cross Ball:** `Rarely`
* **Marking:** `Zonal` | **Tight Marking:** `Yes` *(set to `No` if CB has `Pace/Acceleration < 12`)*
* **Free Role:** `Unchecked` | **Hold Up Ball:** `Unchecked`

### **DR & DL (Fullbacks)**
* **Mentality:** `11` | **Creative Freedom:** `9` | **Passing Style:** `8` | **Closing Down:** `14` (Often)
* **Tackling:** `Team` *(unchecked)*
* **Forward Runs:** `Mixed` *(clamps fullbacks `>= 100` units behind the ball/winger in `FUN_00a998a0` so they aren't caught out on counters)*
* **Run With Ball:** `Mixed` | **Long Shots:** `Rarely` | **Through Balls:** `Often` | **Cross Ball:** `Mixed`
* **Cross From:** `Deep` *(or `Mixed`)* | **Cross Aim:** `Mixed` *(allows `BetterCrossTargeting` to pick your top aerial threat)*
* **Marking:** `Zonal` | **Tight Marking:** `Yes` | **Free Role:** `Unchecked` | **Hold Up Ball:** `Unchecked`

### **DMC (Holding Midfielder / Anchor)**
* **Mentality:** `9` | **Creative Freedom:** `8` | **Passing Style:** `7` | **Closing Down:** `14` (Often)
* **Tackling:** `Team` *(unchecked)*
* **Forward Runs:** `Rarely` | **Run With Ball:** `Rarely` | **Long Shots:** `Rarely` | **Through Balls:** `Mixed` | **Cross Ball:** `Rarely`
* **Marking:** `Zonal` | **Tight Marking:** `Yes` | **Free Role:** `Unchecked` | **Hold Up Ball:** `Unchecked`

### **MCR & MCL (1 Playmaker + 1 Box-to-Box Midfielder)**
* **Mentality:** `13` (B2B) / `14` (Playmaker) | **Creative Freedom:** `14` (B2B) / `16` (Playmaker)
* **Passing Style:** `8` | **Closing Down:** `16` (Often)
* **Forward Runs:** `Often` (B2B) / `Mixed` (Playmaker)
* **Run With Ball:** `Mixed`
* **Long Shots:** `Rarely` *(set to `Mixed` **only** if player has `Long Shots >= 15`)*
* **Through Balls:** `Often` *(triggers `ThroughBallVision` when `Creativity + Passing + Decisions >= 39/60`)*
* **Cross Ball:** `Rarely` | **Marking:** `Zonal` | **Tight Marking:** `No`
* **Free Role:** **Checked** on Playmaker *(helps escape AI tight man-marking when opposing managers have `Tactical Knowledge >= 15`)*, **Unchecked** on B2B
* **Hold Up Ball:** `Unchecked`

### **AMR & AML (Inside Forwards / Wingers)**
* **Mentality:** `15` | **Creative Freedom:** `15` | **Passing Style:** `8` | **Closing Down:** `16` (Often)
* **Forward Runs:** `Often` | **Run With Ball:** `Often` | **Long Shots:** `Rarely` | **Through Balls:** `Mixed` | **Cross Ball:** `Often`
* **Cross From:** **Byline** *(drives wingers into the `SquarePassPriority` cutback zone)* | **Cross Aim:** `Mixed`
* **Swap Position:** `AML` <-> `AMR` *(if both wingers are competent on both flanks)*
* **Marking:** `Zonal` | **Tight Marking:** `No` | **Free Role:** `Unchecked` | **Hold Up Ball:** `Unchecked`

### **ST (Complete / Poacher Striker)**
* **Mentality:** `16` | **Creative Freedom:** `13` | **Passing Style:** `8` | **Closing Down:** `15` (Often)
* **Forward Runs:** `Often` | **Run With Ball:** `Often` | **Long Shots:** `Mixed` | **Through Balls:** `Mixed` | **Cross Ball:** `Rarely`
* **Hold Up Ball:** **Unchecked** *(allows immediate vertical runs onto through-balls)*
* **Marking:** `Zonal` | **Tight Marking:** `No` | **Free Role:** **Checked** *(if `Off the Ball` & `Flair >= 15`)*

---

## 4. Set-Piece Routines

### **Attacking Corners (Left & Right)**
* **Taker Instruction:** **Mixed** *(assign best `Corners` + `Crossing` player)*
* **Player Assignments:**
  * **Best Long Shooter (`MCR`/`MCL`, `Long Shots >= 15`):** **Lurk Outside Area** *(receives **`+7,500`** priority — highest set-piece weight in `FUN_00ab60d0`)*
  * **Tallest CB (`DCR`):** **Challenge Keeper** (`+5,000` priority)
  * **Second CB (`DCL`) or `ST`:** **Attack Near Post** (`+5,000` proximity-scaled priority)
  * **Other Striker / Taller Winger (`ST` / `AMR`):** **Attack Far Post**
  * **Remaining Winger (`AML`):** **Near Post Flick On**
  * **`DR`, `DL`, `DMC`:** **Stay Back**

### **Defending Corners**
* **Player Assignments:**
  * **`ST`:** **Stay Forward** *(counter-attack outlet on halfway line)*
  * **Faster Winger (`AMR` or `AML`):** **Stay Forward** *(or **Close Down** for extra edge-of-box pressure)*
  * **Other Winger (`AML` or `AMR`):** **Close Down** *(rushes short-corner / edge-of-box receiver)*
  * **`DR` / `DL`:** **Near Post** (`DR`) / **Far Post** (`DL`)
  * **`DCR` & `DCL`:** **Mark Tall Player**
  * **`DMC` & `MCR`/`MCL`:** **Man Mark** / **Back**

### **Attacking Free Kicks**
* **Taker Instruction:** **Best Header** *(adds **`+5,000`** to lofted deliveries; switch to **Mixed** if taker has `Free Kicks >= 16` for central shots `< 25m`)*
* **Player Assignments:**
  * **`DCR`, `DCL`, `ST`:** **Go Forward** *(adds stackable **`+5,000`** target bonus)*
  * **Best Long Shooter (`MCR`/`MCL`):** **Lurk Outside Area**
  * **`AMR` / `AML`:** **Stand With Taker** / **Attack Ball**
  * **`DR`, `DL`, `DMC`:** **Stay Back**

### **Defending Free Kicks**
* **Player Assignments:**
  * **`ST`:** **Forward**
  * **`AMR`, `AML`, `MCR`, `MCL`:** **Form Wall** *(GK's `Communication / 6 + 2` sizes the wall from `2` to `5` players, keeping CBs free to mark)*
  * **`DCR`, `DCL`, `DMC`:** **Man Mark**
  * **`DR` & `DL`:** **Back**

### **Throw-Ins (Attacking & Defending)**
* **Taker Instruction:** **Short** *(assign `DR` on right, `DL` on left — avoids `distance^2` throw-in penalty unless `Long Throws >= 15`)*
* **Player Assignments:**
  * **`DMC` & Nearest `MC`:** **Come Short**
  * **`DCR`, `DCL`, Opposite Fullback:** **Stay Back**

---

## 5. In-Match Adjustments & Weather Rules (`FUN_00a90390`)

* **Muddy, Waterlogged, or Snow Pitches (`0x08` / `0x20`):**
  * `Pace`, `Acceleration`, and `Agility` drop to **`80%–90%`** unless the player has **`Balance >= 15`**, and `First Touch / Technique` drops by **`10%`** in heavy rain/snow.
  * **Adjustment:** Lower **Passing Style** to **Short (`5–6`)**, lower **Tempo** to **Normal (`11–12`)**, and prioritize players with **`Balance >= 15`**.
* **Protecting a Lead at `80'+`:**
  * Raise **Time Wasting** to **Often (`16`)**, lower **Mentality** to **Normal (`10–11`)**, and switch fullbacks (`DR`/`DL`) to **Forward Runs: Rarely** so they stay anchored behind the ball.
* **Substitutions & Knocks (`FUN_00a90390`):**
  * Players carrying an active knock suffer a live proportional drop across physical and technical attributes (`injury_severity / 50`)—sub off players with orange/red knocks immediately.

---

## 6. Ideal Squad Attributes & PPMs

* **`ST`:** `Pace`, `Acceleration`, `Off the Ball`, `Finishing`, `Composure` + PPM *"Likes to try to beat offside trap"* *(removes offside penalty in `FUN_00ab60d0`)*.
* **`MCR` / `MCL`:** `Creativity`, `Passing`, `Decisions` *(sum `>= 39/60` triggers `ThroughBallVision`)* + **Two-Footed (`>= 10` both feet)** *(neutralizes AI's "Show Onto Weaker Foot" opposition instruction in `FUN_00a7db60`)*.
* **`AMR` / `AML`:** `Pace`, `Dribbling`, `Crossing`, `Teamwork`, `Decisions` *(drives `SquarePassPriority` cutbacks)* + PPM *"Runs with ball down left/right"* + **Two-Footed (`>= 10` both feet)**.
* **`DMC` / `DC`:** `Positioning`, `Anticipation`, `Tackling`, `Concentration`, `Jumping` (`>= 16` on CBs), `Pace`/`Acceleration` (`>= 12` for Tight Marking).
* **`GK`:** `Reflexes`, `Handling`, `One-on-Ones`, `Positioning`, `Communication` *(sizes the defensive free-kick wall: `Communication / 6 + 2`, `2..5` players)*.
