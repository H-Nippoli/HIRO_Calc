# 使用ライブラリとライセンス表示

ホーム → Settings → 最後のページ → Licenses で一覧・著作権表示・本文を読めます。SDは不要です。左右・上下キーまたは本文の下のPREV/NEXTでページ送り、BACK/EXEで設定の最後の項目へ戻ります。フッターには文字を表示しません。原文のUTF-8は保持し、Newlibの著作権者名にあるöは同梱フォントの対応文字で表示します。本文はフラッシュに置き、RAMにはページ開始位置と表示中の行だけを置きます。

|対象|取り込んだ表示|
|---|---|
|同梱Giac / Xcas（NumOS由来の変更を含む）|[著作権・出典](licenses/Giac_notice.txt)、[GPL v3本文](licenses/GPL-3.0.txt)、GPL-3.0-or-later|
|同梱LibTomMath|[Unlicense本文](licenses/LibTomMath_Unlicense.txt)|
|Adafruit GFX 1.12.6|[BSD本文・著作権](licenses/Adafruit_GFX_BSD.txt)|
|Adafruitの同梱フォント|[BSD本文・著作権](licenses/Adafruit_font_BSD.txt)|
|Adafruit ILI9341 1.6.2|[ドライバーに記載されたBSD・著作権表示](licenses/Adafruit_ILI9341_notice.txt)|
|Adafruit BusIO 1.17.4|[MIT本文・著作権](licenses/Adafruit_BusIO_MIT.txt)|
|Arduino-ESP32 3.3.12（Wire/SPI/FS/SD/Preferencesを含む）|[Arduino.hの著作権表示](licenses/Arduino_ESP32_notice.txt)、[LGPL v2.1本文](licenses/LGPL-2.1.txt)|
|ESP-IDF 5.5.5|[Espressifのソース表示](licenses/ESP_IDF_notice.txt)、[Apache 2.0本文](licenses/Apache-2.0.txt)|
|FreeRTOS Kernel 10.5.1 ESP-IDF SMP版|[Amazon・Espressif表示とMIT本文](licenses/FreeRTOS_MIT.txt)|
|TinyUSB（USB CDC、Arduino 3.3.12対応版）|[MIT本文・著作権](licenses/TinyUSB_MIT.txt)、[取得元・固定版](third_party/arduino_tinyusb/SOURCE.json)|
|GCCランタイム|[GPL v3本文](licenses/GPL-3.0.txt)、[Runtime Library Exception](licenses/GCC_RUNTIME_EXCEPTION.txt)|
|Newlib|[付属の個別著作権・条件](licenses/Newlib_notices.txt)|
|Giac同梱GL2PS|[GL2PS License v2](licenses/Giac_GL2PS_notice.txt)|
|Giac同梱CLAPACK|[BSD形式の表示](licenses/Giac_CLAPACK_notice.txt)|

本文は導入済みライブラリ・同梱ソース・同じライセンス本文のローカルコピーから取得しています。SDKには個別条件のコンポーネントも含まれるため、上記をSDK全体の単一ライセンスと読み替えないでください。各ソースの元の表示も保持しています。Giacの由来と変更は [NUMOS_CHANGES.md](third_party/giac/NUMOS_CHANGES.md) を参照してください。

表示用ヘッダーは `ui/license_text.hpp`。著作権・本文の正式な編集元は `licenses/` です。ホスト検証では320×240と480×320で全ページの描画範囲、ページ移動の端、空のフッターを確認しています。

FatFs R0.15 w/patch2（ChaN）の著作権・再配布条件は `licenses/FatFs_notice.txt` に保持し、設定の最後の Licenses にも全文を表示します。exFAT 対応ではSDKの設定をプロジェクト内のコピーだけ変更し、元の権利表示を保持しています。

2026-11-19: TinyMTのBSD-3-Clause本文を `licenses/TinyMT_BSD-3-Clause.txt` と機器内表示へ追加しました。自作コードのGPL-3.0-or-later適用範囲と、ソースのみ／ファームウェア頒布の区別は [頒布案内（HTML）](DISTRIBUTION.html)、実構成の一覧は `licenses/COMPONENTS.json` を参照してください。元のNumOS時代の一覧を現行構成の確定一覧とは扱いません。
