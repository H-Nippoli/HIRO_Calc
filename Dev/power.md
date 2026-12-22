# 電源を切るときと警告が出たとき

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
