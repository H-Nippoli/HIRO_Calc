# 手動終了・自動Shipと電池警告

[目次](README.md) · [同じ機能の使い方](../README/power.md)

## 処理の流れと変更時の注意

終了確認、計算と保存処理の収束、保存先の解放、Ship要求を別々の状態として追う。通常のShipと重大異常時のShutdownを区別する。要求中の状態だけで物理的な電源断を記録しない。

充電器と残量計の状態は電源監視で取得する。読み取りで消えるイベントを表示更新で重複取得しない。保存済みの警告、現在の異常、充電許可を独立に判定する。設定変更は停止、保存、読み戻し検証、明示確認の順を維持し、未完了のbatDbgPendを自動解除しない。

## 実装を読む順序

- [ui/shutdown_confirmation.hpp](../Calc_data/ui/shutdown_confirmation.hpp)
- [ui/battery_safety_dialog.hpp](../Calc_data/ui/battery_safety_dialog.hpp)
- [platform/esp32/dentaku/battery_status.hpp](../Calc_data/platform/esp32/dentaku/battery_status.hpp)
- [platform/esp32/dentaku/battery_safety.hpp](../Calc_data/platform/esp32/dentaku/battery_safety.hpp)
- [platform/esp32/dentaku/bq25186.hpp](../Calc_data/platform/esp32/dentaku/bq25186.hpp)
- [platform/esp32/dentaku/bq27427.hpp](../Calc_data/platform/esp32/dentaku/bq27427.hpp)
- [platform/esp32/dentaku/charge_completion.hpp](../Calc_data/platform/esp32/dentaku/charge_completion.hpp)
- [platform/esp32/dentaku/app.cpp](../Calc_data/platform/esp32/dentaku/app.cpp)

## 回帰確認の手順と期待値

模擬入力で終了確認を開きBACKで取り消す。確認中のキーが背後の式へ渡らないことを調べる。保存失敗、通信失敗、古い残量値、設定途中の再起動を模擬し、正常値の捏造や充電再開が起きないことを確認する。

## 自動Shipの判定と確認項目

[app.cpp](../Calc_data/platform/esp32/dentaku/app.cpp) の serviceScreenAnimation が自動待機の開始に成功した時点で automaticIdleSince を記録する。試作配線・プレビュー・電池試験を除外する。serviceIdleShip は待機中の経過が300,000 ms以上のときだけ保留条件を評価する。復帰入力で待機を解除し、手動終了の確認経路を保つ。

- 299,999 msでは要求なし、300,000 msで全条件がそろえば powerOffRequested が立つ。millis() の周回をまたいでも比較する。
- USB共有、計算、グラフのコンパイル・解析、SDアプリ、電池試験・充電診断、電池保護・警告、充電専用状態、充電IC未準備・状態不明、終了確認や終了処理中は保留する。
- cardReady が偽のとき、履歴、Advanced変数、Advancedの編集中の式を一つずつ残して保留を確認する。保留中に経過時間はリセットされない。
- 通常の保存と終了演出を経てShipを要求する。USB給電中の要求待ちと物理的な停止を区別する。

## 残量計と電池試験

STATUS の `Gauge misses (3 = error)` は、BQ27427 の送信失敗・応答不足・空読みが連続した回数です。1回の測定を1回と数え、3回で通信エラー、正常な測定で0に戻ります。I²Cのロック競合は通信を試みていないため別集計です。通常は1.75秒ごと、再試行は0.5秒間隔です。

上部の電池表示は再試行中に限り3秒未満の前回値を使えます。通信失敗時の前回値で充電開始を承認しません。充電許可中は3回連続の通信失敗に加え、測定値が3秒以上更新されない場合や充電ICの状態が取得できない場合も、独立して監視途絶保護が働きます。通信が復旧しても保存済みロックは解除されません。

P4のクロック比較試験では輝度1で360、180、90 MHzの各周波数を待機60秒・計算60秒ずつ測る。通常の待機GIFを使わず、履歴追加と計算キャッシュを避ける。CSVの calculations は累積値なので、同じ測定区間の差分を取る。通常終了と操作中止では輝度と周波数の復帰も確認する。
