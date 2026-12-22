# 履歴・Advanced・名前付きメモリー

[目次](README.md) · [同じ機能の使い方](../README/memory.md)

## 処理の流れと変更時の注意

A1は実行開始時に参照する履歴値、Advancedは変数つきの作業状態、Memoryは再評価用の保存式を管理する。履歴の追加で番号が変わるため、式の評価途中で再取得しない。

Memoryの名前変更は依存式の自由参照だけを更新する。循環、束縛変数の捕捉、展開上限を検査する。保存先は0xBF0000から64 KiBの専用NVS。個体識別領域や利用者のファイル領域とは別に扱う。

## 実装を読む順序

- [ui/history_references.hpp](../Calc_data/ui/history_references.hpp)
- [ui/history_archive.hpp](../Calc_data/ui/history_archive.hpp)
- [core/workspace/calculation_workspace.cpp](../Calc_data/core/workspace/calculation_workspace.cpp)
- [ui/workspace_view.hpp](../Calc_data/ui/workspace_view.hpp)
- [core/memory/named_memory.hpp](../Calc_data/core/memory/named_memory.hpp)
- [platform/esp32/dentaku/named_memory_store.hpp](../Calc_data/platform/esp32/dentaku/named_memory_store.hpp)

## 回帰確認の手順と期待値

Gain=3/2、Area=Gain^2+1を登録してAreaが13/4になることを確認する。Gainを改名して参照を追跡し、依存先の削除と循環の追加が拒否されることを試す。保存失敗は模擬環境で再現し、直前の有効データを確認する。
