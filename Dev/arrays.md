# 行列・ベクトル・FFTと積分変換

[目次](README.md) · [同じ機能の使い方](../README/arrays.md)

## 処理の流れと変更時の注意

配列の形状を確定してから演算を選ぶ。ベクトルと一行の行列は入れ子の深さが異なる。連続変換は変数と収束条件、離散変換は長さ・符号・逆変換の正規化を追う。サンプル式の角度設定と変換核のラジアンを分離する。

## 実装を読む順序

- [core/array/array_math.cpp](../Calc_data/core/array/array_math.cpp)
- [core/scientific/transforms.cpp](../Calc_data/core/scientific/transforms.cpp)
- [adapters/giac/giac_backend.cpp](../Calc_data/adapters/giac/giac_backend.cpp)
- [ui/math_layout.cpp](../Calc_data/ui/math_layout.cpp)

## 回帰確認の手順と期待値

非正方行列の転置で行数と列数を照合し、行列式では非正方を拒否する。単位インパルスと定数列でFFTの全成分と直流成分を比較し、逆変換後の実部・虚部の誤差を記録する。
