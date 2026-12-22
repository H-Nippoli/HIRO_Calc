# 画面・時計・待機と終了アニメーション

[目次](README.md) · [同じ機能の使い方](../README/display.md)

## 処理の流れと変更時の注意

設定値と実際のデバイス状態を分けて確認する。時計ではRTCの有効性、UTCと表示時差、保存時刻の順で追う。時刻無効時に推定値を履歴に書かない。

beginScreenAnimationは保存先の所有権とサイズを確認し、外部GIFを開けない場合はbuiltinGifで電卓の絵を生成する。再生中も電池保護処理を優先する。復帰入力は一度だけ消費し、終了用はループ指定にかかわらず一巡で終える。GIF形式とサービスマークはCompuServe Incorporatedに帰属する。

## 実装を読む順序

- [ui/calculator_shell.hpp](../Calc_data/ui/calculator_shell.hpp)
- [platform/esp32/dentaku/backlight.hpp](../Calc_data/platform/esp32/dentaku/backlight.hpp)
- [ui/clock_view.hpp](../Calc_data/ui/clock_view.hpp)
- [platform/esp32/dentaku/rx8900.hpp](../Calc_data/platform/esp32/dentaku/rx8900.hpp)
- [ui/history_time.hpp](../Calc_data/ui/history_time.hpp)
- [platform/esp32/dentaku/gif_player.hpp](../Calc_data/platform/esp32/dentaku/gif_player.hpp)
- [ui/gif_animation.hpp](../Calc_data/ui/gif_animation.hpp)
- [platform/esp32/dentaku/app.cpp](../Calc_data/platform/esp32/dentaku/app.cpp)

## 回帰確認の手順と期待値

Clockで存在しない日を拒否することを確認する。自作の小さなテスト画像と上限超過ファイルで読込経路を比較する。編集途中に待機へ入り、復帰用の数字が入力欄に追加されないことを調べる。

## 減光とP4のクロック

[backlight.hpp](../Calc_data/platform/esp32/dentaku/backlight.hpp) の activityLevel は設定値と適用値を分ける。電池駆動の無操作60秒で上限3、待機GIF中は1。試験、校正、警告、終了確認中の抑止を確認する。GIF無効時も減光は独立に動く。

P4の activityClock は通常180 MHz、無操作2秒後と待機GIF中90 MHz、計算・グラフ・USB共有・終了演出では360 MHzを選択する。固定周波数診断を優先する。info の ACTIVITY_CLOCK、IDLE_TIMING、IDLE_SHIP、BACKLIGHT_EFFECTIVE を照合する。

待機GIFは次フレームを先読みする。プレビュー終了の入力が通常画面に渡らないことを確認する。画像の埋め込みは[ビルド手順](../Calc_data/BUILDING_JA.md)を参照。
