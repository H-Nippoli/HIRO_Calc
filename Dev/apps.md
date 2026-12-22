# SDアプリ・科学資料とカスタムキー

[目次](README.md) · [同じ機能の使い方](../README/apps.md)

## 処理の流れと変更時の注意

一覧のid・fileを個別JSONと突き合わせる。実行器はJSONの入力定義と命令を解釈する。ネイティブコードの読み込みは行わない。新規計算は既存命令で表現可能かを確認してから実行器を変更する。Scienceの資料一覧とキー設定は独立した形式で扱う。

キー設定はversion 1、最大16 KiB。ラベルはUTF-8で20バイト、コマンドは192バイトまで。固定キーの上書きがあれば新設定を採用せず、直前の正常な状態を維持する。

## 実装を読む順序

- [ui/sd_apps.hpp](../Calc_data/ui/sd_apps.hpp)
- [core/extensions/runtime.hpp](../Calc_data/core/extensions/runtime.hpp)
- [core/extensions/runtime.cpp](../Calc_data/core/extensions/runtime.cpp)
- [sd_card/dentaku/apps/index.json](../Calc_data/sd_card/dentaku/apps/index.json)
- [sd_card/dentaku/apps/inverse.json](../Calc_data/sd_card/dentaku/apps/inverse.json)
- [ui/science_library.hpp](../Calc_data/ui/science_library.hpp)
- [ui/key_modes.hpp](../Calc_data/ui/key_modes.hpp)

## 回帰確認の手順と期待値

逆行列の正常例と特異行列、一覧にだけ存在するファイル、途中で切れたJSONを試す。固定キーを上書きする設定を読み込ませ、HOMEとEXEの動作を再確認する。
