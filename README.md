# Gradius III timing experiments for MAME (Gradius III timing build v1.0.1)

[English](#english) | [日本語](#日本語)

## English

Version: Gradius III timing build v1.0.1 (2026-12-31)

This branch is an unofficial experiment to reproduce the Stage 4 slowdown of
*Gradius III* (Konami, 1989) in MAME at close to real-hardware speed. It is not
official MAME documentation. The changes are concentrated in
`src/mame/konami/gradius3.cpp` and `src/mame/konami/k051960.cpp`, with
additional environment-tunable experiments and tracing hooks left in the code.

### What was changed

1. **Sub-CPU IRQ assignment (swapped)**
   - Upstream MAME assigns sub-CPU IRQ1 to scanline 240 and IRQ2 to scanline 16.
   - This branch uses IRQ1 at scanline 16 and IRQ2 at scanline 240, matching
     the LVBL both-edges assignment shown in the circuit reference:
     <https://github.com/jotego/jtcores/blob/master/cores/grad3/hdl/jtgrad3_int.v>
   - The main CPU polls a shared-RAM flag meaning "sprite construction in
     progress" shortly after VBLANK. With the upstream assignment, that flag is
     already clear when the main CPU arrives, so the wait never happens. With
     the assignment used here, sprite construction starts at scanline 240 and
     races with the main CPU's polling. When the main handler misses the next
     VBLANK edge, a whole game tick slips by one frame. This is the main cause
     of the reproduced slowdown.

2. **Phase-synchronised wait for main-CPU tile access**
   - A main-CPU tile (K052109) and gfx access waits for the next 3 MHz slot, then for a
     second synchronisation stage one 6 MHz pixel later. This models the
     hardware DTACK arbitration path.
   - The resulting delay is about 2.1-5.2 CPU cycles per access at 10 MHz,
     averaging about 3.6 cycles. A fractional accumulator preserves the true
     average instead of rounding every access up. The slot phase is offset by
     8 ticks (`G3W_PHASE=8`), a fitted value.

3. **DMA start offset and shared-RAM wait (timing adjustment)**
   - The sprite DMA busy timing is offset by +125 CPU cycles and scaled to 95%
     (`G3W_DMA_OFFSET_CYC=125`, `G3W_DMA_SCALE=95`).
   - Main-CPU shared-RAM accesses during scanlines 232-247 wait 5 cycles each
     (`G3W_SHARED_MAIN=5`, `G3W_SHARED_WINDOW=232-247`).
   - These two values adjust the race between the flag being set and the main
     CPU reaching the poll. They correspond to the delay from the LVBL edge to
     DMA notification and to shared-RAM contention during sprite construction,
     but they are fitted parameters, not proven hardware structure.

The IRQ change alone makes Stage 4 heavier than real hardware, so items 2 and
3 were adjusted to match the measured hardware timing below.

### Measurements

Stage 4 span from the cave section to the blackout. Upstream MAME runs the
stock ROM set in approx. 41.6 s, vs. approx. 47.75 s on real hardware.
With this branch's default settings:

| ROM set | Real hardware | This branch |
|---|---:|---:|
| Stock (replay) | 47.75 s | 47.80 s |

The demo-screen counter is essentially unchanged (1889 here vs. 1892 in the
baseline at frame 7200), so the change does not simply slow the whole game
down uniformly.

### Default settings

No environment variables are needed. The defaults baked into the code are
equivalent to:

```sh
G3W_MODE=phase
G3W_PHASE_BASE=0
G3W_PHASE=8
G3W_SUBIRQ_SWAP=1
G3W_PHASE_SCOPE=1
G3W_DMA_OFFSET_CYC=125
G3W_DMA_SCALE=95
G3W_SHARED_MAIN=5
G3W_SHARED_WINDOW=232-247
G3W_ACTIVE_ONLY=0
```

Setting any of these variables overrides its default, including setting it to
`0` to disable that part. Other `G3W_*` variables select the earlier
experimental models (fixed waits, slot waits, cycle-level bus arbitration,
deadline/contention models) and tracing output; see the comments near the top
of the wait-state code in `src/mame/konami/gradius3.cpp`.

### Building and running

```sh
make SUBTARGET=gradius3 SOURCES=src/mame/konami/gradius3.cpp -j"$(nproc)"
./gradius3 gradius3j
```

ROM files are not included in this repository.

### Patch

The full source is not reproduced in this README. See the patch (diff
against `master`) instead:

- Diff: <https://github.com/yukky37/mame/compare/master...gradius3-wait-exp>
- Patch file: <https://github.com/yukky37/mame/compare/master...gradius3-wait-exp.patch>

### License

MAME as a whole is available under the GNU General Public License, version 2
or later (GPL-2.0+). See the upstream project for details:
<https://www.mamedev.org/>

---

## 日本語

バージョン: Gradius III timing build v1.0.1（2026-12-31）

このブランチは、MAMEで『グラディウスIII』（コナミ、1989年）の4面の処理落ちを、
実機に近い速度で再現するための非公式な実験です。MAME公式のドキュメントでは
ありません。変更は主に `src/mame/konami/gradius3.cpp` と
`src/mame/konami/k051960.cpp` に入っており、環境変数で切り替えられる実験用
モデルやトレース用の仕掛けもコードに残してあります。

### 改造内容

1. **サブCPUのIRQ割当を入れ替え**
   - 公式MAMEでは、サブCPUのIRQ1が240ライン、IRQ2が16ラインに割り当てられて
     います。
   - このブランチではIRQ1を16ライン、IRQ2を240ラインにしています。回路の
     参考資料にある、LVBLの両エッジを使う割当に合わせたものです。
     <https://github.com/jotego/jtcores/blob/master/cores/grad3/hdl/jtgrad3_int.v>
   - メインCPUは、VBLANKの直後に共有RAM上の「スプライト構築中」フラグを
     ポーリングします。公式MAMEの割当では、メインCPUが到達した時点で
     フラグはすでに下りているため、待ちは発生しません。このブランチの
     割当ではスプライト構築が240ラインで始まり、メインCPUのポーリングと
     競合します。メイン側の処理が次のVBLANKエッジに間に合わないと、
     ゲームの1tickが丸ごと1フレーム滑ります。これが、処理落ちを再現できた
     主な理由です。

2. **メインCPUのタイルアクセスへの位相同期ウェイト**
   - メインCPUがタイル（K052109）やgfxへアクセスすると、次の3MHzスロットまで
     待ち、さらに6MHzピクセル1つ分の同期段を待ちます。実機のDTACK調停に
     相当する処理です。
   - 遅延は10MHz換算で1アクセスあたり約2.1〜5.2サイクル、平均約3.6
     サイクルです。端数はアキュムレータで持ち越し、毎回切り上げることで
     平均がずれないようにしています。スロット位相は8tickずらしてあります
     （`G3W_PHASE=8`、実測に合わせた調整値です）。

3. **DMA開始オフセットと共有RAMウェイト（タイミング調整）**
   - スプライトDMAのビジー時間に、+125サイクルのオフセットと95%のスケールを入れています
     （`G3W_DMA_OFFSET_CYC=125`、`G3W_DMA_SCALE=95`）。
   - 232〜247ラインの間、メインCPUの共有RAMアクセスに1回あたり5サイクルの
     ウェイトを入れています（`G3W_SHARED_MAIN=5`、
     `G3W_SHARED_WINDOW=232-247`）。
   - この2つの値は、フラグが立つ時刻とメインCPUがポーリングに到達する
     時刻の競合を調整するためのものです。LVBLエッジからDMA通知までの
     開始ずれと、スプライト構築中の共有RAM競合に相当しますが、実機の
     構造として証明されたものではなく、実測に合わせた調整値です。

IRQ割当の変更だけでは4面が実機より重くなったため、2と3を調整して、
以下の実測値に合わせました。

### 実測値

4面の洞窟区間から暗転までの時間です。純正ROMセットでは、実機の約47.75秒に
対して公式MAMEは約41.6秒でした。このブランチの既定設定では、以下のように
なります。

| ROMセット | 実機 | このブランチ |
|---|---:|---:|
| 純正（リプレイ） | 47.75秒 | 47.80秒 |

デモ画面のカウンタはほぼ変わっていません（7200フレーム時点で、基準値1892に
対して1889）。ゲーム全体を一律に遅くしているわけではありません。

### 既定設定

環境変数の設定は不要です。コードに組み込んだ既定値は、以下と等価です。

```sh
G3W_MODE=phase
G3W_PHASE_BASE=0
G3W_PHASE=8
G3W_SUBIRQ_SWAP=1
G3W_PHASE_SCOPE=1
G3W_DMA_OFFSET_CYC=125
G3W_DMA_SCALE=95
G3W_SHARED_MAIN=5
G3W_SHARED_WINDOW=232-247
G3W_ACTIVE_ONLY=0
```

これらの変数を設定すると既定値を上書きできます。`0` を設定すれば、その部分を
無効にできます。その他の `G3W_*` 変数では、初期の実験モデル（固定ウェイト、
スロットウェイト、サイクル単位のバス調停、期限・競合モデル）やトレース出力も
選べます。詳細は `src/mame/konami/gradius3.cpp` のウェイト処理冒頭のコメントを
参照してください。

### ビルドと実行

```sh
make SUBTARGET=gradius3 SOURCES=src/mame/konami/gradius3.cpp -j"$(nproc)"
./gradius3 gradius3j
```

ROMファイルはこのリポジトリに含まれていません。

### パッチ

全コードはこのREADMEには載せていません。代わりにパッチ（`master` との
差分）を参照してください。

- 差分: <https://github.com/yukky37/mame/compare/master...gradius3-wait-exp>
- パッチファイル: <https://github.com/yukky37/mame/compare/master...gradius3-wait-exp.patch>

### ライセンス

MAME全体は、GNU General Public License version 2以降（GPL-2.0+）で
提供されています。詳細は公式サイトを参照してください。
<https://www.mamedev.org/>
