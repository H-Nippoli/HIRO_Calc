# MicroSD・内蔵ドライブとUSB共有

[目次](README.md) · [同じ機能の使い方](../README/storage.md)

## 処理の流れと変更時の注意

本体のファイル操作とPCのブロックアクセスを排他的に扱う。共有前に履歴やワークスペースの保存を終え、ローカルマウントを外す。共有中はRAMに退避し、ホストの解放後に再マウントして設定と履歴を扱う。USB suspendだけで所有権を戻さない。マウント失敗を空の媒体と解釈しない。

## 実装を読む順序

- [ui/storage_view.hpp](../Calc_data/ui/storage_view.hpp)
- [platform/esp32/dentaku/sd_mount_policy.hpp](../Calc_data/platform/esp32/dentaku/sd_mount_policy.hpp)
- [platform/esp32/dentaku/flash_storage.hpp](../Calc_data/platform/esp32/dentaku/flash_storage.hpp)
- [platform/esp32/dentaku/usb_storage.hpp](../Calc_data/platform/esp32/dentaku/usb_storage.hpp)
- [platform/esp32/dentaku/usb_storage_protocol.hpp](../Calc_data/platform/esp32/dentaku/usb_storage_protocol.hpp)
- [platform/esp32/dentaku/storage_export.hpp](../Calc_data/platform/esp32/dentaku/storage_export.hpp)
- [platform/esp32/dentaku/app.cpp](../Calc_data/platform/esp32/dentaku/app.cpp)

## 回帰確認の手順と期待値

試験用媒体で共有前・共有中・安全な取り外し後の3状態を記録する。共有中の保存先切替を拒否し、復帰時に履歴が重複しないことを確認する。未挿入とマウント失敗を分け、どちらでも初期化が走らないことを確認する。
