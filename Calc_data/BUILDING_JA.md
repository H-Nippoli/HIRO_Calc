# HIRO_Calc 実機向けビルド

自動Ship対応の開発版（開発元 431b3cd）。Calc_data で以下の手順を実行してください。開発用試験とその補助スクリプトは省略し、パッケージ生成時のSD書き込み試験ツールのコピーを削除しました。ライセンスは [NOTICE](NOTICE) と [使用ライブラリ一覧](README_LICENSES_JA.md) を参照してください。

待機・終了用の外部GIFは同梱していません。利用権のある画像をSDカードの `/dentaku/idle.gif` と `/dentaku/shutdown.gif` に置くと再生できます。ファイルがない場合はプログラムが描く4色の電卓アニメーションを使います。

通常ビルドでは外部GIFを埋め込みません。個人用ビルドで `--embed-gifs ディレクトリ` を指定すると、同じフォルダーの `idle.gif` と `shutdown.gif` が両方必要です。埋め込み時はSDの画像を読みません。生成された private_gifs.hpp、パッケージ、ファームにも画像が入るので公開対象に含めないでください。

## 3. 機種・配線・OSを決める

|対象|既定の方式|メモリー構成|
|---|---|---|
|ESP32-S3 N16R8|Arduino-ESP32|Flash 16MB、Octal PSRAM 8MB|
|ESP32-P4 NRW32 v1.3|ESP-IDF|Flash 32MB、PSRAM 32MB、CPU 最大360 MHz（自動切替）|
|S3でexFATを使う場合|ESP-IDFを明示指定|S3の同じメモリー構成|

P4 v1.3をv3以降の400MHz用設定と混ぜません。`--board` はコンパイル対象を選ぶだけで、接続された基板を自動認識して配線を変更する機能ではありません。

`--wiring pcb` は基板用、`--wiring prototype` はS3の既存実験用LCD配線です。P4でprototypeは指定できません。GPIOは `dentaku_pins.hpp`、LCDは `dentaku_config.hpp` のMSP2807/MSP3520設定を確認します。

以下のコマンド例はmacOS/Linuxのシェル向けです。Pythonは3.10以上を使用します。Windowsネイティブでの一連の動作は確認していません。現行書き込みスクリプトはポート名をファイルとして確認するため、`COM5` をそのまま渡す方式には不備があります。IDF生成ではディレクトリのシンボリックリンクも使います。Windows向けに未検証のコマンドを成功手順として案内しません。WSLを使う場合もUSBの接続・転送設定は別途必要です。

## 4. S3のArduino環境

[Arduino CLIの公式導入手順](https://docs.arduino.cc/arduino-cli/installation/) に従って `arduino-cli` をPATHへ追加します。Pythonから参照できることを確認してください。

```sh
arduino-cli version
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@3.3.12 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli lib install "Adafruit GFX Library@1.12.6" "Adafruit BusIO@1.17.4" "Adafruit ILI9341@1.6.2"
arduino-cli core list
arduino-cli lib list
```

Arduino IDEだけの導入でCLIが見つからない場合は、ビルドに `--cli /path/to/arduino-cli` を付けます。通常のIDE画面だけで `.ino` を開く方法では、生成される共通ライブラリやパーティション設定が揃いません。

## 5. ESP-IDF環境（P4、またはS3のIDF版）

この構成は **ESP-IDF 5.5.5** と **Arduino-ESP32 3.3.12** を前提とします。FatFs準備処理も5.5.5を検査します。[ESP-IDFの公式手順](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32p4/get-started/index.md) でOSの前提パッケージを導入します。[Arduino 3.3.12のリリース](https://github.com/espressif/arduino-esp32/releases/tag/3.3.12) はIDF 5.5.5に基づきます。

依存ソースはプロジェクトの外に置きます。次は `$HOME/esp` を使う例です。

```sh
mkdir -p "$HOME/esp"
git clone --branch v5.5.5 --recursive https://github.com/espressif/esp-idf.git "$HOME/esp/esp-idf-v5.5.5"
git -C "$HOME/esp/esp-idf-v5.5.5" submodule update --init --recursive
```

macOS/Linuxで、そのIDFフォルダに移動して以下を実行します。新しいターミナルではexportを毎回行います。

```sh
cd "$HOME/esp/esp-idf-v5.5.5"
./install.sh esp32p4,esp32s3
. ./export.sh
idf.py --version
python3 -m esptool version
cmake --version
ninja --version
```

ArduinoとAdafruitのソースも用意します。Arduino CLIがインストールしたESP32 3.3.12のソースを使う方法もあります。Gitで用意する例：

```sh
git clone --branch 3.3.12 --recursive https://github.com/espressif/arduino-esp32.git "$HOME/esp/arduino-esp32-3.3.12"
git clone --branch 1.12.6 https://github.com/adafruit/Adafruit-GFX-Library.git "$HOME/esp/Adafruit-GFX-Library"
git clone --branch 1.17.4 https://github.com/adafruit/Adafruit_BusIO.git "$HOME/esp/Adafruit_BusIO"
git clone --branch 1.6.2 https://github.com/adafruit/Adafruit_ILI9341.git "$HOME/esp/Adafruit_ILI9341"
```

以後はcloneした電卓の `esp/` に戻ります。`--arduino` 等へ渡すのはソースのディレクトリであり、ZIPファイルやコンパイル済みライブラリではありません。

## 6. まず生成だけを確認

第1節のファイルとスクリプトが揃った状態で行います。SDKのコンパイルや実機書き込みは行いません。

```sh
python3 build.py --board s3 --wiring pcb --prepare-only
python3 build.py --board p4 --wiring pcb --prepare-only
```

成功時は `.build/s3-arduino/package/` と `.build/p4-idf/package/` ができます。各 `BUILD_SELECTION.json` のboard・backend・wiring・LCDと、生成された `dentaku_config.hpp` を確認します。生成先のコピーを編集せず、元ソースを修正して再生成します。

## 7. コンパイル

### S3：Arduino版

```sh
python3 build.py --board s3 --wiring pcb --jobs 4
```

既存のS3実験機に限り `--wiring prototype` へ変更します。通常はFAT32用です。

### P4：ESP-IDF版

```sh
. "$HOME/esp/esp-idf-v5.5.5/export.sh"
python3 build.py --board p4 --wiring pcb --jobs 4 \
  --arduino "$HOME/esp/arduino-esp32-3.3.12" \
  --gfx "$HOME/esp/Adafruit-GFX-Library" \
  --busio "$HOME/esp/Adafruit_BusIO" \
  --ili9341 "$HOME/esp/Adafruit_ILI9341"
```

### S3：ESP-IDF・exFAT版

P4の例の `--board p4` を `--board s3 --backend idf` に変更します。4つの依存パスは同じです。`stage_fatfs.py` がSDK内のFatFsをプロジェクトの生成先へコピーしてexFAT対応を揃えます。SDK本体を直接変更しません。

`build.py` はコンパイルまでで実機へ書き込みません。一方 `tools/build_device.py --board ...` は、`--build-only` や `--upload-only` を付けないとビルド後に書き込みも行う入口です。

## 8. 生成物と再ビルド

|場所|内容|
|---|---|
|`.build/s3-arduino/firmware/`|S3 Arduinoのbinなど|
|`.build/p4-idf/idf/firmware/dentaku_p4.bin`|P4のアプリ|
|`.build/s3-idf/idf/firmware/dentaku_s3.bin`|S3 IDFのアプリ|
|IDFの同じfirmware内の `bootloader/`、`partition_table/`、`flasher_args.json`|書き込みに必要な関連ファイルと設定|

同じ生成先なら増分ビルドになります。メモリー不足なら `--jobs 1` へ下げます。異なる機種やSDK設定を使ったsdkconfigが拒否された場合は、例えば `--build-root .build/clean-build` を追加し、以前の成果物を残して新しく生成します。書き込み側にも同じbuild-rootを指定してください。

