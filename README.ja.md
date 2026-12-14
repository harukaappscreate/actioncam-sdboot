# actioncam-sdboot — Buildwin AX3295B アクションカメラ用 microSD 単体起動・ランチャー & 自作アプリ集

**Buildwin AX3295B** 汎用アクションカメラ（`VID:PID 0x0219:0x3280`、ファームウェア `32895B_CAR_V100` / `D600D_25B_V1`）向けに、PC・USB なしの **電源ボタン 1 回で microSD のランチャー (`APP.BIN`) を単体起動** し、`FD3D.BIN`（34 FPS 2.5D WAD エンジン）・`SYSINFO.BIN`（ハードウェア診断）・`MML.BIN`（Pyxel MML シンセ）を実行＆純正カメラへデュアルブート復帰できる開発基盤です。

[English README is here (README.md)](README.md)

---

## 主な特徴 ＆ 実機検証結果（`D600D_25B_V1`）

実機（`SDK table SHA-256 8534c6ef3a0c8065602e32e682093171ded07d32ecedef8b08e1ffeebe391b44`、Puya `P25Q80H` 1 MiB SPI NOR Flash、`ILI9225G` `162×132` 256 色 LCD）にてすべて実測・動作確認済みです：

- **電源 1 ボタン単体起動 ＆ シームレスなデュアルブート**: 電源ボタン 1 回で microSD ランチャー (`APP.BIN`) が起動。メニューの `[STOCK CAMERA]` または `Power` ボタンでそのまま純正カメラモードへ復帰します。
- **USB 接続時自動バイパス (`SysCtrl.usb == 2`)**: Mac/PC に USB 接続すると通常の USB ストレージとして認識されるため、以降の `/APPS/*.BIN` 追加・差し替えは microSD の中身を変えるだけで、SPI Flash は書き換えません。
- **最小 463 バイトのパッチ (`step2_coldboot_patch/`)**: `BLDR` ブートヘッダ（`SPI[0x0000..0x01ff]`）は **0 バイト変更**。未参照デバッグ関数（`ax32xx_mjpB_dump()`）の空き領域へ 504 B フックを配置し、起動時は純正 `DestBin.bin` アップデータを先に動かすので、同じ手順で自分のバックアップを書き戻せます。
- **`FD3D.BIN` — WAD 2.5D エンジン ＋ 11025 Hz サウンド**: 独自実装（Doom のソースコードは含みません）の MIT C99・浮動小数点なしの 2.5D BSP レンダラー（`freedm.wad` `MAP01` 映像単体時は実機 **34 FPS**、遠近正しいテクスチャ投影、`COLORMAP` 距離シェーディング、壁スライド・段差判定、`freedoom1.wad` 等にも対応）。さらに内蔵スピーカー DAC (`IRQ 6`) から **Pyxel MML BGM**（内蔵曲または `/SONG.PMML`）＋ **WAD 内 DMX 効果音 (`DSOOF` / `DSPISTOL` / `DSITEMUP`)** をリアルタイム合成再生します。
- **`SYSINFO.BIN` — 実機ハードウェア実測結果**:
  - `SOC: AX3295B 2MB` / `SPI: 856014 P25Q80H`
  - `GSENS: NONE`（この個体には Gセンサー未実装と確定）
  - `CMOS: 640x480 OK`（`SP0A19` センサー有効）
  - `BAT: 3942mV`（`A11=247`, `A9=603`）＋ 全 12ch ライブ ADC モニタ
- **`MML.BIN`**: [`actioncam-pyxel-mml`](https://github.com/harukaappscreate/actioncam-pyxel-mml) ベースの内蔵スピーカー DAC (`IRQ 6`) 駆動 Pyxel MML プレイヤー（MIT 自作 2 曲内蔵、`/SONG.PMML` 対応）。

### 実機テスト結果一覧

| 確認項目 | 結果 | 補足 |
|---|---|---|
| Step 1: SDRAM 上での `APP.BIN` 読み込み ＋ USB 抜去バッテリー動作 | **OK** | Flash 書換前のビット完全検証 |
| Step 2: 電源 1 ボタン単体起動（バッテリーのみ） | **OK** | PC/USB なしで `/APP.BIN` 起動 |
| Step 2: デュアルブート復帰（`[STOCK CAMERA]` / `Power 0x1e`） | **OK** | `0x02000554` へ復帰し純正カメラ起動 |
| Step 2: microSD 抜去 ＋ 電源 ON → 純正カメラ | **OK** | 通常どおり純正カメラとして起動 |
| Step 2: USB 接続時自動バイパス (`SysCtrl.usb == 2`) | **OK** | USB ストレージとして即マウント |
| Step 2: OK/Shutter (`0x19`) 押しっぱなしで電源 ON | **実機仕様** | この個体では `0x19` を押したまま電源ボタンを押すと電源が入らない挙動。純正起動は `APP.BIN` 終了または microSD 抜去を利用 |
| `APPS/SYSINFO.BIN` ハードウェア診断 | **OK** | `SPI 856014`, `GSENS: NONE`, `CMOS 640x480 OK`, `BAT 3942mV` を実測 |
| `APPS/FD3D.BIN` (`freedm.wad` `MAP01`) | **OK** | 実機 **34 FPS**・4 ボタン移動を確認 |
| `APPS/MML.BIN` 単体再生 | **OK** | スピーカー DAC (`IRQ 6`) ＋ `162×132` 描画 |

---

## ディレクトリ構成

```text
.
├── common/
│   ├── hw_d600d.h               # AX3295B D600D_25B_V1 検証済み ROM/SDK/FatFs/周辺機器アドレス定義
│   ├── sdboot_proto.h           # SDRAM メモリマップ ＆ Step 1 USB 0xCD プロトコル定義
│   └── gfx_162x132.{c,h}        # 共通 162x132 回転 OSD 描画、5x7 フォント、ADC/ボタン/電圧取得
├── step1_ram_loader/
│   ├── link_loader.ld           # Step 1 SDRAM テストローダー用リンカ定義 (0x021d8000)
│   ├── sd_loader.c              # FatFs 経由 microSD -> SDRAM ローダー
│   └── sdboot_host.c            # macOS IOKit USB ホストツール（RAM だけで試す用、Flash には書かない）
├── step2_coldboot_patch/
│   ├── link_hook.ld             # コールドブートフック用リンカ定義 (0x020278f0, .data/.bss=0 強制)
│   ├── sd_hook.c                # 504 B フック (DestBin優先 -> USB/SD/キー判定 -> APP.BIN -> 復帰)
│   ├── make_destbin.py          # 検証済み 1 MiB SPI バックアップから DestBin.bin 生成 (差分 463 B)
│   └── verify_destbin.py        # 差分範囲チェック ＆ DestBin.bin 内 sd_hook 逆アセンブル検証
├── launcher/
│   ├── boot_stub.S              # 140 B 自己待避テールジャンプスタブ (0x02140000 -> 0x021d8000)
│   ├── link_stub.ld / link_launcher.ld
│   ├── launcher.c               # /APPS/*.BIN 一覧ランチャー（生バイナリ ＆ 'AXAP' 再配置両対応）
│   └── pack_launcher.py         # スタブ + launcher_main.bin を APP.BIN (6,916 B) へ結合
├── apps/
│   ├── fd3d/                    # MIT の 2.5D BSP WAD エンジン (FD3D.BIN + host_preview)
│   ├── sysinfo/                 # ハードウェア診断 ＆ 12ch ADC モニタ (SYSINFO.BIN)
│   └── mml/                     # 単体 Pyxel MML シンセ ＋ MIT オリジナル 2 曲 (MML.BIN)
├── host/
│   └── dump_spi_ax32xx.c        # 読み取り専用・2 パス SHA-256 照合付き SPI Flash バックアップツール
├── toolchain/                   # macOS ARM64 用 or1kle-elf (or1knd) GCC クロスコンパイラ構築スクリプト
├── Makefile
├── LICENSE                      # MIT (haruka_apps)
├── THIRD_PARTY_NOTICES.md
└── README.md / README.ja.md
```

---

## メモリマップとアプリ仕様

`boot_stub.S` は `r9` と `sp` を保持したままテールジャンプ（`l.jr r11`）でランチャー本体を `0x021d8000` へ待避させます。ランチャー動作中は以下が解放されます：

- **`0x020e0000..0x021bffff`（`896 KiB`）**: 子アプリ用の自由領域（`0x021d8000..0x021f6000` がランチャー常駐域）。
- **生フラット `.BIN`**: `0x02140000` リンク＆エントリ（最大 `512 KiB`、`0x02140000..0x021bffff`）。`uint32_t` で `return` するとランチャーへ戻ります。
- **`'AXAP'` ヘッダ付きアプリ**: 先頭 16 バイト（`'AXAP'`, `load_addr`, `entry_addr`, `payload_size`）により `0x020e0000..0x021bffff` の任意位置へロード可能。
- **CPU アーキテクチャ**: `or1knd`（32-bit リトルエンディアン OpenRISC、**遅延スロットなし**、`-mhard-div -mhard-mul`、FPU なし）。
- **OSD 透過インデックス**: OSD レイヤ 0 はパレット番号 `0xf9` を透過色として扱うため、独自 256 色パレット（`PLAYPAL` 等）使用時は `0xf9` を近似色へ逃がす必要があります。

---

## ビルド ＆ セットアップ（macOS Apple Silicon）

### 1. ツールチェイン ＆ 全バイナリのビルド

```sh
./toolchain/download_sources.sh
./toolchain/build_or1kle.sh
make all
```

> 既存の `or1kle-elf` ツールチェインを使う場合：`make OR1K_DIR=/path/to/or1kle all`

`out/` 配下に `APP.BIN` (`6,916 B`)、`APPS/FD3D.BIN`（約 52 KB）、`APPS/SYSINFO.BIN`、`APPS/MML.BIN` (`31,432 B`)、`sd_loader.bin`、`sd_hook.bin` (`504 B`)、`sdboot_host`、`dump_spi_ax32xx`、`fd3d_host_preview` が生成されます。

（任意）手元の WAD で `fd3d_host_preview`（ASan/UBSan 有効）の事前レンダリングテストを行う場合：

```sh
make TEST_WAD=/path/to/freedm.wad test
```

### 2. 実機の SPI NOR Flash をバックアップ（初回必須）

カメラを USB マスストレージモード（`0219:3280`）で接続し、microSD がマウントされていればアンマウント（`diskutil unmountDisk /dev/diskN`）してから実行します：

```sh
sudo ./out/dump_spi_ax32xx
# 2 パス SHA-256 照合済みの 1 MiB バックアップを backup/spi_flash_backup.bin に保存
```

### 3. Step 2: `DestBin.bin` の生成・検証 ＆ 初回書き込み

> **注意（Flash 書き換えリスクについて）**:
> SPI NOR Flash の書き換えは **0% リスクではありません**。`BLDR`（`0x0000..0x01ff`）を変更せず、純正アップデータが `512..EOF` を書いてから `0..511` を書き全バイト照合する仕様であっても、**書き込み中の約 10 秒間にバッテリー切れや電源断が起きると起動不能**になり、外部ライターや Mask ROM（`0x1908:0x3319`）での復旧が必要になる可能性があります。
>
> 必ず **SDK テーブル SHA-256（`8534c6ef...`）** と **SPI バックアップ SHA-256（`8858820c...`）** が `verify_destbin.py` に完全一致すること、および **バッテリーが十分に充電されていること** を確認した上で実施してください。
>
> このパッチは **作者のカメラ 1 台だけ** で作って確かめたものです。バックアップの SHA-256 は Flash 1 MiB 全体の値なので、同じ機種・同じファームでも、別のカメラのバックアップはまず一致しません。**一致しなければ、ここで止めてください**（期待値を書き換えて無理に進めないでください）。
>
> 書き込みが終わったら、次に起動する前に **microSD から `DestBin.bin` を必ず削除** してください。残っていると、起動のたびに純正アップデータが Flash を書き直します。

```sh
make SPI_BACKUP=backup/spi_flash_backup.bin destbin
```

初回書き込み手順：
1. `verify_destbin.py` が `ALL VERIFICATIONS PASSED!`（変更 `463 / 1048576 B`、`BLDR` 無傷）を出すことを確認する。
2. FAT32 の microSD ルートに `out/DestBin.bin` と `out/APP.BIN` をコピーする。
3. microSD を挿して電源 ON。更新プログレスバーが `0% → 100%` まで進み、**自動で電源 OFF** になるまで待つ。
4. **【重要】** 次回起動前に Mac/PC で microSD から **`DestBin.bin` を削除**する（純正アップデータは `DestBin.bin` を自動削除しません）。

### 4. アプリを microSD へ配置して起動（以後は Flash を書き換えません）

FAT32 microSD へ以下を配置して USB を抜き、電源ボタンを 1 回押すだけで起動します：

```text
/APP.BIN                 <- out/APP.BIN
/APPS/FD3D.BIN           <- out/APPS/FD3D.BIN
/APPS/SYSINFO.BIN        <- out/APPS/SYSINFO.BIN
/APPS/MML.BIN            <- out/APPS/MML.BIN
/freedm.wad              <- 各自用意した Freedoom / FreeDM IWAD (FD3D.BIN 用)
```

（※ `FD3D.BIN` は `FREEDOOM.WAD`, `FREEDO~1.WAD`, `FREEDM.WAD`, `FREEDOM2.WAD`, `FREEDO~2.WAD`, `DOOM1.WAD`, `DOOM.WAD` を順に探します。内蔵 FatFs が 8.3 形式のため、`freedoom1.wad` を置く場合も自動で `FREEDO~1.WAD` として読み込めます）

### 操作方法

| 画面 | `OK` (`0x19`) | `+` (`0x1a`) | `-` (`0x1b`) | `Power` (`0x1e`) |
|---|---|---|---|---|
| **ランチャー (`APP.BIN`)** | 選択アプリを起動 | 下へ移動 | 上へ移動 | 純正カメラを起動 |
| **`FD3D.BIN`** | 前進（長押し）／効果音（短押し） | 右旋回（長押し） | 左旋回（長押し） | ランチャーへ戻る |
| **`SYSINFO.BIN`** | 再プローブ | Page 1/2 切替 | Page 1/2 切替 | ランチャーへ戻る |
| **`MML.BIN`** | 再生 / 一時停止 | 次の曲 | 表示モード切替 | ランチャーへ戻る |

### 工場出荷状態への復元

元の無改造 `backup/spi_flash_backup.bin` を `DestBin.bin` にリネームして microSD ルートに置き、同様に電源 ON → 自動電源 OFF 後に microSD から `DestBin.bin` を削除してください。

---

## 注意事項・免責

- **非公式プロジェクトです。** Buildwin 社およびカメラの販売元・製造元とは一切関係ありません。
- **Pyxel の公式のものではありません。** Pyxel（kitao/pyxel）や、その作者とは関係のない個人のプロジェクトです。
- **無保証（自己責任）です。** Step 2 はカメラの SPI Flash を書き換えます。電源断や手順の食い違いで起動しなくなることがあり、その場合は外部の SPI ライターなどでの復旧が必要になることがあります。
- 確かめたのは 1 台（`D600D_25B_V1`、SDK テーブル SHA-256 `8534c6ef...`）だけです。まずは RAM だけで動く Step 1 で試すのが安全です。
- カメラのファーム、Flash のバックアップ、`DestBin.bin`、WAD、曲のファイルは同梱していません（`.gitignore` で除外）。

## ライセンス

MIT License — `Copyright (c) 2026 haruka_apps`（詳細は [LICENSE](LICENSE) および [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を参照）。
