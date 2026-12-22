# 四則演算・分数・複素数と精度

[目次](README.md) · [同じ機能の使い方](../README/calc.md)

## 処理の流れと変更時の注意

入力の字句、構文木、評価結果、表示文字列を分けて調べる。演算順序の異常はパーサー、虚数単位の評価は複素数処理、分数の見え方は表示処理が起点になる。結果の再参照に表示用の短縮文字列を流用しない。

CERTでは有限十進入力から真値を囲む区間を求め、両端の丸めが一致した場合だけ桁列を確定する。表示形式の変更で通常浮動小数へ戻さない。modの法は絶対値を使い、負の被除数でも余りを非負に保つ。

## 実装を読む順序

- [core/tokenizer.cpp](../Calc_data/core/tokenizer.cpp)
- [core/parser.cpp](../Calc_data/core/parser.cpp)
- [core/ast.hpp](../Calc_data/core/ast.hpp)
- [core/engine/calculator_engine.cpp](../Calc_data/core/engine/calculator_engine.cpp)
- [core/evaluator.cpp](../Calc_data/core/evaluator.cpp)
- [core/complex_evaluator.cpp](../Calc_data/core/complex_evaluator.cpp)
- [core/precision/certified.cpp](../Calc_data/core/precision/certified.cpp)
- [ui/result_format.hpp](../Calc_data/ui/result_format.hpp)

## 回帰確認の手順と期待値

通常モードで 2+3*4 と (2+3)*4 が14と20に分かれることを確認する。mod(-7,3) は2、法0はエラー。CERT32と48で1/3の有効桁数を比較し、分数表示への変更でも桁列を保持する。

## modの演算経路と精度

- 通常計算では64ビット整数・有理数を厳密に処理します。例えば`mod(9007199254740993,2)`は`1`です。符号反転で整数範囲を越えないよう、整数の剰余は符号なしの絶対値で処理します。有理数の途中計算や入力が通常範囲を越える場合はエラーとし、浮動小数へ黙って切り替えません。大きい整数には32／48桁モードを使用してください。
- 通常モードで既に近似値になっている引数、π・eなどを含む実数はbinary64による近似計算です。元から丸められたメモリーや履歴の値の桁を復元することはできません。
- 32／48桁モードは既存の外向き丸め区間演算を使用します。商の整数部分が一意に確定し、結果を指定桁数へ保証付きで丸められる場合だけ返します。余りの不連続点をまたぐ区間や、ゼロを含む法は拒否します。例えば`mod(1,1/3)`は境界を証明できずエラーになる場合があります。
- 2D／3Dグラフと数値解析用のコンパイル済み式、SDのJSONプログラムはbinary64近似です。グラフではゼロの法などの不正な点を欠測として扱います。`mod(x,3)`、`mod(x,y)`を使用できます。
- Unitsでは両引数が実数かつ同じ次元の場合に使用できます。`mod(-7*V,3*V)`は`2 V`です。異なる次元や複素インピーダンスを剰余へ渡すことはできません。Unitsの計算精度は既存どおりbinary64です。

`%`演算子は追加していません。
