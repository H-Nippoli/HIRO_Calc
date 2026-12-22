# 微積分・方程式・統計・総和と極限

[目次](README.md) · [同じ機能の使い方](../README/science.md)

## 処理の流れと変更時の注意

関数を追加するときはカタログの名前・引数数と評価側の振り分けを揃える。数値近似、記号結果、有限和の添字を区別する。数値解の探索区間を記号解の成立範囲として扱わない。Giacへの変換では独立変数と束縛変数を保持する。

積分・総和で同名の保存変数を展開するときは、積分変数や添字のスコープを守る。入れ子の総和では全体の評価量を制限し、上限超過を部分和として返さない。

## 実装を読む順序

- [core/command/command_catalog.cpp](../Calc_data/core/command/command_catalog.cpp)
- [core/command/command_evaluator.cpp](../Calc_data/core/command/command_evaluator.cpp)
- [core/scientific/scientific_commands.cpp](../Calc_data/core/scientific/scientific_commands.cpp)
- [core/engine/symbolic_backend.hpp](../Calc_data/core/engine/symbolic_backend.hpp)
- [adapters/giac/giac_backend.cpp](../Calc_data/adapters/giac/giac_backend.cpp)

## 回帰確認の手順と期待値

配列のsum([1,2,3])は6、添字付きsum(k^2,k,1,5)は55。RADでlimit(sin(x)/x,x,0)を1と照合する。未入力の上限と不正な引数数を試し、前回の値が新しい解として残らないことを確認する。

## 関数名の判定

関数名は字句解析・色分け・メモリーの名前検証で共通化しています。`erfc`・`sinh`・`complex`・`giac`なども同じ規則で扱い、未知の名前や、関数名を含むだけの別の単語を予約関数の色にはしません。
