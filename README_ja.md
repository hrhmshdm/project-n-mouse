# Project N-Mouse (ZMKファームウェア)

[English Documentation](README.md)

**ZMK Firmware (v0.4)** と Zephyr RTOS を採用した、自作超小型ワイヤレスマウスのファームウェアリポジトリです。

**Seeed Studio XIAO nRF52840 (BLE)** をメインMCUとし、光学センサー **PixArt PAW3395**、**TTC Green Core メカニカルロータリーエンコーダー**、静音マイクロスイッチ **Kailh Silent Micro Switch** を搭載しています。

---

## 🎥 紹介＆動作デモ動画

マウスの概要やトラッキング動作デモの様子をYouTubeで公開しています：

👉 **[Project N-Mouse — 紹介＆動作デモ動画 (YouTube)](https://www.youtube.com/watch?v=XOwZDo6zqsA)**

### 💬 コミュニティ投稿 (Reddit)
- **[r/MouseModding](https://www.reddit.com/r/MouseModding/s/CooamXHbYd)**
- **[r/MouseReview](https://www.reddit.com/r/MouseReview/s/4KS2bvfzjZ)**

---

## 💡 コンセプト・デザインの着想

本プロジェクトの外観デザインおよび透明シェルの意匠は、**Nothing Ear** の充電ケースからインスピレーションを受けています。そのミニマルで透明感のあるインダストリアルデザインを、オープンソースの超小型ワイヤレスマウスへ落とし込むことを目指しました。

<img width="3359" height="2142" alt="Image" src="https://github.com/user-attachments/assets/516aef2c-0d70-4ce6-85a7-541295b95843" />

> ⚠️ **免責事項・注意事項**:
> - 本プロジェクトは個人の非商用DIYプロジェクトであり、**Nothing Technology Limited との提携、承認、関連は一切ありません**。
> - **初心者による製作物に関する注記**: 本プロジェクトは作者にとって初めてのハードウェア設計・ファームウェア製作となります。ホビー用途の自作機であるため、ディレクトリ構成や制御ロジック、回路パターンなどは一般的な電子回路・組み込み開発のベストプラクティスと異なる部分があります。あらかじめご留意のうえ、ご自身の判断と責任においてご利用・ご参照ください。

---

## 🛠 ハードウェア仕様・ピンアサイン

回路図および実装参考写真は [`hardware/`](hardware/) ディレクトリに配置しています[cite: 2]。

### MCU・インジケーター
- **MCU**: Seeed Studio XIAO nRF52840 (BLE)
- **ステータスLED**: 内蔵3色RGB LED（`zmk-rgbled-widget` を使用して `led-red`, `led-green`, `led-blue` にマッピング）
- **バッテリー**: 3.7V 200mAh Li-Po（601230, JST 2.0 2ピンコネクタ）

### ピンアサイン対応表

| ピン番号 | 接続先 / 機能 | 使用パーツ / 概要 | 信号種別 |
| :--- | :--- | :--- | :--- |
| **D0** | 左クリック (SW1) | Kailh 静音マイクロスイッチ (6x6x7.3mm) | Direct GPIO (Active Low) |
| **D1** | 右クリック (SW2) | Kailh 静音マイクロスイッチ (6x6x7.3mm) | Direct GPIO (Active Low) |
| **D2** | 中クリック (SW3) | タクトスイッチ・低 (4.5x4.5x4.3mm, TS-4501) | Direct GPIO (Active Low) |
| **D3** | サイドボタン (SW4) | Kailh 静音マイクロスイッチ (6x6x7.3mm) | Direct GPIO (Active Low) |
| **D4** | モードボタン (SW5) | タクトスイッチ・高 (4.5x4.5x5.0mm, TS-4501) | Direct GPIO (Active Low) |
| **D5** | エンコーダー A相 | TTC Green Core ロータリーエンコーダー | `zmk,detent-encoder` |
| **D6** | エンコーダー B相 | TTC Green Core ロータリーエンコーダー | `zmk,detent-encoder` |
| **D7** | SPI CS | PAW3395 チップセレクト | SPI2 (`nordic,nrf-spim`) |
| **D8** | SPI SCK | PAW3395 クロック | Hardware SPI |
| **D9** | SPI MISO | PAW3395 データ入力 | Hardware SPI |
| **D10** | SPI MOSI | PAW3395 データ出力 | Hardware SPI |
| **P0.09** | IRQ / MOTION | PAW3395 モーション割り込み | Direct GPIO (Active Low) |

---

## 📦 主なハードウェア部品 (BOM要約)

### アクティブ部品・センサー・スイッチ
- **光学センサー**: PixArt PAW3395 (1000 CPI デフォルト設定)
- **1.8V LDOレギュレーター (U3)**: Texas Instruments TLV74318PDBVR (SOT-23-5)[cite: 1]
- **主キースイッチ (左/右/サイド)**: Kailh 静音マイクロスイッチ (6x6x7.3mm, 2ピン) × 3
- **ホイールクリック (中ボタン)**: 薄型タクトスイッチ (4.5x4.5x4.3mm, TS-4501)
- **モード切り替えスイッチ**: タクトスイッチ (4.5x4.5x5.0mm, TS-4501)
- **電源スイッチ**: 小型スライドスイッチ (MSK12C01等)
- **ロータリーエンコーダー**: TTC Green Core メカニカルエンコーダー (12パルス / 24デテント)
- **バッテリー**: 3.7V 200mAh リチウムポリマー電池 (601230サイズ)

### 推奨受動素子 (0805 SMDサイズ)
- **チップ抵抗**: 10kΩ ±1% (R1), 4.7Ω ±1% (R2), 2MΩ ±1% (R3)[cite: 1]
- **チップコンデンサ**: 100nF 50V X7R (C2, C4, C5), 10µF 35V X5R (C3, C6), 47µF 10V X5R (C8), 1µF 50V X7R (C9, C11), 4.7µF 50V X5R (C1)[cite: 1]

---

## ⚙️ 主な技術的実装

### 1. デテント同期エンコーダ＆カスタム整数スクロール (`zmk-detent-encoder` + `behavior_nmouse_scroll.c`)
- **デテント同期ドライバ**: 公開モジュール **[hrhmshdm/zmk-detent-encoder](https://github.com/hrhmshdm/zmk-detent-encoder)**（`zmk,detent-encoder`、`mode = "half-step"`、`detents = <24>`）を採用。待機時は GPIO 割り込み待ち（省電力）、回転中のみ 2 kHz サンプリング＋50ms 静止で自動スリープし、空振り・途中戻り誤発火・2 ピッチまとめ出しを解消。
- **ダイレクト整数送信**: 物理ノッチごとに整数 HID レポートを直接送信（`CONFIG_ZMK_POINTING_SMOOTH_SCROLLING` 無効、`config/src/behavior_nmouse_scroll.c`）。Windows / macOS 双方で一貫した動作を実現。
- **単発逆飛び抑制＆Win L1 ホイール拡張モード**: 全レイヤーで単発逆飛びチャタリング（初期 `40ms`・可変）を抑制し、Windows 通常レイヤー（`L1`）限定で **オート・フリースピン**（3段階高速巡航＆順/逆ノッチ・クリック・レイヤー切替による 0ms 即停止＆弾き直しギアアップ・初期有効）または 2 段階速度加速（`2x` / `4x`）を排他切替で利用可能（macOS `L2` は OS 側加速のため 1x を維持）。

### 2. センサー制御とモーション処理 (PAW3395 Driver)
- **ドライバ**: **[badjeff/zmk-paw3395-driver](https://github.com/badjeff/zmk-paw3395-driver)** を採用。
- **バス速度**: SPI2 を 4MHz にて駆動 (`CONFIG_SPI=y`, `CONFIG_INPUT=y`, `CONFIG_PAW3395=y`)。
- **割り込みピン**: NFC1ピン（`P0.09`）をGPIOとして割り当て (`CONFIG_NFCT_PINS_AS_GPIOS=y`)。
- **ランタイム角度＆感度補正**: `input_processor_nmouse_tuning.c` により、センサー角度補正（`-30°〜+30°`・Q10 固定小数点）およびカーソル感度倍率（`50%〜200%`）をリアルタイム調整＆フラッシュ保存（`nmouse_tune/cfg`）。
- **ドラッグスクロール (L5 Windows / L6 macOS)**: センサーの XY 移動量を角度補正 → `zip_xy_to_scroll_mapper` → **[kot149/zmk-scroll-snap](https://github.com/kot149/zmk-scroll-snap)**（`&zip_scroll_snap` による X/Y 軸ロック） → 可変ドラッグスクロール倍率（`1/1〜1/8`、初期 `1/4`）で変換。Mac レイヤー（L6）では Windows に対して上下左右を反転。

### 3. Bluetooth制御と省電力設計 (`xiao_ble.conf`)
- **デュアルプロファイル**: 切替のシンプル化のため、最大ペアリング数を2台に制限 (`CONFIG_BT_MAX_PAIRED=2`)。
- **低遅延BLE＆クリック応答**: 接続間隔 7.5ms〜11.25ms・2M PHY 有効・ペリフェラルレイテンシ `30` に加え、非対称デバウンス（押下 `1 ms` / 離上 `5 ms`）でクリック応答を短縮。
- **通信輻輳対策**: `CONFIG_PAW3395_REPORT_INTERVAL_MIN=12` により、センサーレポート間隔を12ms（約83Hz）に制限してBLE通信の詰まり・パケットロスを防止。
- **スリープ制御**:
  - 無操作10秒でアイドル状態へ遷移。
  - 無操作10分でディープスリープへ移行（`CONFIG_ZMK_IDLE_SLEEP_TIMEOUT=600000`）。クリックまたはマウス移動で即時復帰。
  - 送信出力を -4dBm に設定し消費電力を抑制 (`CONFIG_BT_CTLR_TX_PWR_MINUS_4=y`)。
- **ステータス表示**: 内蔵RGB LEDにより接続状態やバッテリー残量をフィードバック（`zmk-rgbled-widget`）。

### 4. プロファイル別 Windows / Mac OSモード記憶 (`config/src/behavior_os_mode.c`)
- **フラッシュ永続化**: Bluetoothプロファイルごとの OS設定（Windows / Mac）を Zephyr Settings API（`nmouse/os_modes`）で内蔵フラッシュに保存します。
- **初期設定**: **Profile 0 = Windows**、**Profile 1 = Mac**。
- **自動復元**: 起動時・ディープスリープ復帰時・Bluetoothプロファイル切替時（`BT_SEL` / `BT_NXT`）に自動で対応するOSレイヤーが有効になります。

### 5. ブラウザ設定（Web Configurator & ZMK Studio）
- **N-Mouse Web Configurator（`docs/index.html`）**: Chrome / Edge で **[https://hrhmshdm.github.io/project-n-mouse/](https://hrhmshdm.github.io/project-n-mouse/)** を開き USB-C 接続するだけで、センサー角度補正（`-30°〜+30°`・水平チェックパッド付き）・カーソル感度（`50%〜200%`）・Windows L1 ホイール拡張モード（オート・フリースピン／速度加速／OFF）・逆飛び抑制（`0〜60ms`）・ドラッグスクロール速度（`1/1〜1/8`）をリアルタイム調整＆自動フラッシュ保存・一発リセットできます。
- **ZMK Studio**: 有効化済み（`CONFIG_ZMK_STUDIO=y` / `CONFIG_ZMK_STUDIO_LOCKING=n` / `snippet: studio-rpc-usb-uart`）。**[https://zmk.studio/](https://zmk.studio/)** から 5 ボタンの割り当てをリアルタイム変更できます。

---

## 🖱 キーマップ・操作ガイド（Windows / macOS 両対応）

> ℹ️ **注記**: Windows・macOS 双方に対応し、Bluetoothプロファイルごとに記憶されたOS用キーマップへ自動切替されます。Windows側の既存操作はそのまま維持しつつ、macOS側では Safari / Finder 対応の戻る・進む（`Cmd+[`・`Cmd+]`）や Mission Control・スクショを割り当てています。

### 通常レイヤー — Windows (L1) / macOS (L2)
- **左クリック / 右クリック / 中クリック**: 通常のマウスボタン
- **左クリック ＋ 右クリック（同時押し）**: コピー（Windows: `Ctrl + C` / macOS: `Cmd + C`）
- **サイドボタン（短押し）**: 戻る（Windows: `MB4` / macOS: `Cmd + [`）
- **サイドボタン（長押し）**: 押している間 **ナビゲーションレイヤー**（L3 Windows / L4 macOS）へ移行
- **モードボタン（SW5 - 短押し）**: 次のBluetoothプロファイルへ切り替え (`BT_NXT`)
- **モードボタン（SW5 - 2秒長押し）**: 現在のBluetoothプロファイルのペアリング解除 (`BT_CLR`)
- **ホイール回転**: 垂直スクロール（`L1` Windows: オート・フリースピン／速度加速＋逆飛び抑制 / `L2` macOS: 反転＋逆飛び抑制）

### ナビゲーション — Windows (L3) / macOS (L4)（サイドボタン長押し中）
- **ホイール回転**: 水平スクロール（`L3` Windows: `SCRL_LEFT` / `SCRL_RIGHT`、`L4` macOS: 反転）
- **左クリック**: 進む（Windows: `MB5` / macOS: `Cmd + ]`）
- **中クリック**: タスクビュー（Windows: `Win + Tab`） / Mission Control（macOS: `Ctrl + ↑`）
- **右クリック（短押し）**: ペースト（Windows: `Ctrl + V` / macOS: `Cmd + V`）
- **右クリック（長押し）**: 押している間 **システム＆ドラッグスクロールレイヤー**（`L5` Windows / `L6` macOS）へ移行
- **左 ＋ 右クリック（同時押し）**: スニッピングツール（Windows: `Win + Shift + S`） / 範囲スクショ（macOS: `Cmd + Shift + 4`）
- **モードボタン（SW5 - 短押し）**: **現在のBTプロファイルの Windows / macOS モード切替**（フラッシュ保存）
- **モードボタン（SW5 - 2秒長押し）**: DFUブートローダーモードへ移行 (`&bootloader`)

### レイヤー 5 (Windows) / レイヤー 6 (macOS): BT切替・ドラッグスクロール（サイド ＋ 右クリック長押し中）
- **左クリック**: Bluetoothプロファイル 0 を選択 (`&bt BT_SEL 0`、初期値: Windows)
- **中クリック**: Bluetoothプロファイル 1 を選択 (`&bt BT_SEL 1`、初期値: macOS)
- **マウス移動**: X/Y 軸ロック付きドラッグスクロール（`1/1〜1/8` 可変・初期 `1/4`、`L6` macOS は上下左右反転）

---

## 🚀 ビルドと書き込み

1. 本リポジトリをフォークまたはクローンします。
2. `config/` 内の設定がハードウェア構成と一致していることを確認します。
3. `main` ブランチへプッシュすると、GitHub Actions による自動ビルドが実行されます。
4. 生成されたアーティファクト（`zmk.uf2`）をダウンロードします。
5. XIAO BLE をブートローダーモード（リセット2回押し）でPCに接続し、ドライブへ `.uf2` ファイルをドラッグ＆ドロップして書き込みます。

---

## 🙏 謝辞・クレジット

- **[badjeff/zmk-paw3395-driver](https://github.com/badjeff/zmk-paw3395-driver)**: ZMK向けPAW3395センサー制御ドライバ
- **[elek1t](https://github.com/elek1t)**: 1ノッチ整数スクロール動作の実装リファレンス
- **[hrhmshdm/zmk-detent-encoder](https://github.com/hrhmshdm/zmk-detent-encoder)**: ZMK向けデテント同期クアドラチャ・エンコーダドライバモジュール
- **[kot149/zmk-scroll-snap](https://github.com/kot149/zmk-scroll-snap)**: ドラッグスクロールのX/Y軸ロック用 Input Processor モジュール
- **[zmk-rgbled-widget](https://github.com/caksoylar/zmk-rgbled-widget)**: ボード上のRGB LEDを活用した接続・バッテリー表示ウィジェット
- **[ZMK Firmware](https://github.com/zmkfirmware/zmk)**: オープンソースのキーボード＆ポインティングデバイスファームウェア
- ZMKおよび自作入力デバイスコミュニティの皆様に感謝いたします。

---

## 📄 ライセンス

本プロジェクトは、ファームウェアのオープン性を維持しつつ基板・3次元形状等のハードウェア設計を保護するため、デュアルライセンスを採用しています。

- **ファームウェアソースコード・設定ファイル**: **[MIT License](LICENSE)** に基づき配布されます。
- **ハードウェア資料・回路図・PCB・3次元筐体形状 (`hardware/`)**: **[クリエイティブ・コモンズ 表示 - 非営利 - 改変禁止 4.0 国際 (CC BY-NC-ND 4.0)](hardware/LICENSE)** に基づき配布されます。

### 🚫 制限事項・事前連絡のお願い
- **許可される事項**: 個人の学習・参考目的での閲覧。
- **事前の許可なく禁止される事項**: 商用利用（販売・有償キット化・量産等）、および基板設計や3次元形状を流用・改変した派生物の無断再配布。
- **連絡先**: 基板や3次元形状の流用・改変、または商用利用を希望される場合は、必ず事前に **[GitHub Issues](https://github.com/hrhmshdm/project-n-mouse/issues)** または **gamiiiiii68@gmail.com** までご連絡ください。
