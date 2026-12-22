# 2D・3Dグラフと数値解析

[目次](README.md) · [同じ機能の使い方](../README/graph.md)

## 処理の流れと変更時の注意

編集状態と描画用モデルを分け、PLOTで全枠の式と範囲を検証してから反映する。空の枠を除いた描画順が解析のG番号になる。カーソル点滅では式を再評価しない。2Dのパラメーターと画面上のx座標を混同しない。3Dでは視点の回転・画面移動と格子点の選択を分ける。

## 実装を読む順序

- [ui/graph_editor.hpp](../Calc_data/ui/graph_editor.hpp)
- [graph/expression.cpp](../Calc_data/graph/expression.cpp)
- [graph/graph.cpp](../Calc_data/graph/graph.cpp)
- [graph/analysis.cpp](../Calc_data/graph/analysis.cpp)
- [graph/regions.hpp](../Calc_data/graph/regions.hpp)
- [graph/surface.cpp](../Calc_data/graph/surface.cpp)
- [ui/graph_painter.hpp](../Calc_data/ui/graph_painter.hpp)

## 回帰確認の手順と期待値

空枠を挟んで2曲線を描き、交点の対象番号を確認する。不正な式でPLOTを実行し、直前のモデルが残ることを確認する。1/xの不連続点を零点と誤判定しないか、3Dで移動後も軸表示が固定されるかを調べる。
