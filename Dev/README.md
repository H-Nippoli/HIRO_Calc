# HIRO_Calc 開発ガイド

[リポジトリの入口](../README.md) · [一般向け操作ガイド](../README/README.md)

対象は [公開ソース 9a4dfb2](https://github.com/H-Nippoli/HIRO_Calc/tree/9a4dfb285c6d9895b102c54cf9690fbe82364ffb/Calc_data)（2026年12月18日版）。各ページの回帰確認は変更後に試す手順です。実施済みの試験結果とは区別してください。

## ビルドから実機統合まで

[環境構築とビルド](../Calc_data/BUILDING_JA.md) を参照し、リポジトリ直下で次を実行します。生成だけなら実機は不要です。

```sh
cd Calc_data
python3 -B build.py --board s3 --wiring pcb --prepare-only
python3 -B build.py --board p4 --wiring pcb --prepare-only
```

1. [build.py](../Calc_data/build.py) が機種と方式を選択します。既定はS3がArduino、P4がESP-IDFです。[機種・LCD](../Calc_data/dentaku_config.hpp) と [GPIO](../Calc_data/dentaku_pins.hpp) を対象基板に照合します。
2. [パッケージ生成](../Calc_data/tools/package_device.py) と [ライブラリ配置](../Calc_data/tools/stage_libraries.py) が共通ソースから機種別入力を生成します。修正は元のソースに行います。Giacの定数処理は [生成時の補正](../Calc_data/tools/patch_giac_constants.py) も確認します。
3. [実機統合](../Calc_data/platform/esp32/dentaku/app.cpp) で入力、計算、描画、保存の境界を追います。最初に inputWorker と calculationWorker を検索すると、キー入力と計算の切り分けに役立ちます。表示更新中の入力と計算中断も確認します。

## 検証と個体データ

公開版は実機向けビルドに必要なPythonを収録し、開発元のホスト試験一式は含みません。S3 ArduinoとP4 IDFは公開時にリンクまで確認済みです。S3の実LCD・電池・SDやRTCの時刻保持は個別に検証してください。生成成功、リンク成功、実機確認は別々に記録します。

[個体識別の読取り](../Calc_data/platform/esp32/dentaku/device_identity.hpp) と [転送処理](../Calc_data/tools/identity_transport.py) の変更時には、0xC00000～0xC0FFFFを通常更新から除外します。登録済み番号は再生成せず、破損時は停止します。全消去は行いません。

## 機能から実装を探す

- [キー操作と数式編集](keys.md)
- [四則演算・分数・複素数と精度](calc.md)
- [微積分・方程式・統計・総和と極限](science.md)
- [行列・ベクトル・FFTと積分変換](arrays.md)
- [履歴・Advanced・名前付きメモリー](memory.md)
- [単位付き計算と単位の追加](units.md)
- [2D・3Dグラフと数値解析](graph.md)
- [MicroSD・内蔵ドライブとUSB共有](storage.md)
- [SDアプリ・科学資料とカスタムキー](apps.md)
- [画面・時計・待機と終了アニメーション](display.md)
- [電源を切るときと警告が出たとき](power.md)
