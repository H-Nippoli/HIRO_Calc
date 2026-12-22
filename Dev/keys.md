# キー操作と数式編集

[目次](README.md) · [同じ機能の使い方](../README/keys.md)

## 処理の流れと変更時の注意

物理イベントとKEY番号の対応、モード別コマンド、エディターの挿入処理を順に追う。関数の変更では配線表を維持する。SHIFTとALPHAは排他で、次の文字だけに効く大文字・Greek指定とは寿命が異なる。移動では指定を保持し、入力後は消費する。

数式の空欄は見た目の文字順だけでは移動できない。定積分の上下限や極限の接近先を編集するときは、挿入位置とレイアウト上の選択矩形を両方追う。共通バーの描画とタッチ判定は同じ矩形を使う。

## 実装を読む順序

- [dentaku_keymap.hpp](../Calc_data/dentaku_keymap.hpp)
- [platform/esp32/dentaku/tca8418.hpp](../Calc_data/platform/esp32/dentaku/tca8418.hpp)
- [ui/key_layout.hpp](../Calc_data/ui/key_layout.hpp)
- [ui/key_modes.hpp](../Calc_data/ui/key_modes.hpp)
- [ui/math_editor.cpp](../Calc_data/ui/math_editor.cpp)
- [ui/math_layout.cpp](../Calc_data/ui/math_layout.cpp)
- [ui/control_style.hpp](../Calc_data/ui/control_style.hpp)

## 回帰確認の手順と期待値

ALPHAで0、ピリオド、a、bの順に入力し、最初だけGreek大文字になることを確認する。320×240と480×320で積分の上下限を移動し、空欄の表示と実際の挿入先を比較する。先頭ページの無効なPREVで選択が変わらないことも確認する。

## モード別コマンド一覧

| 物理KEY | NORMAL | SHIFT | ALPHA |
| --- | --- | --- | --- |
| KEY1 | SHIFT `モード切替` | SHIFT `モード切替` | SHIFT `モード切替` |
| KEY2 | ALPHA `モード切替` | ALPHA `モード切替` | ALPHA `モード切替` |
| KEY3 | KEY3 `モード切替` | KEY3 `モード切替` | KEY3 `モード切替` |
| KEY4 | KEY4 `モード切替` | KEY4 `モード切替` | KEY4 `モード切替` |
| KEY5 | HOME `menu` | HOME `menu` | HOME `menu` |
| KEY6 | UP `up` | UP `up` | UP `up` |
| KEY7 | HIST `history` | SOLVE `function solve` | theta `text θ` |
| KEY8 | LEFT `left` | LEFT `left` | LEFT `left` |
| KEY9 | RIGHT `right` | RIGHT `right` | RIGHT `right` |
| KEY10 | BACK `cancel` | SIMPL `function simplify` | phi `text φ` |
| KEY11 | VARS `vars` | EXPAND `function expand` | tau `text τ` |
| KEY12 | DOWN `down` | DOWN `down` | DOWN `down` |
| KEY13 | GRAPH `graph` | FACTOR `function factor` | omega `text ω` |
| KEY14 | a/b `frac` | gcd `function gcd` | a `text a` |
| KEY15 | sqrt `root` | nroots `function nroots` | b `text b` |
| KEY16 | x^y `power` | x^2 `square` | c `text c` |
| KEY17 | log `function log` | laplace `function laplace` | d `text d` |
| KEY18 | ln `function ln` | exp `function exp` | e `text e` |
| KEY19 | Abs `function abs` | e `text e` | f `text f` |
| KEY20 | sin `function sin` | sin^-1 `function asin` | g `text g` |
| KEY21 | cos `function cos` | cos^-1 `function acos` | h `text h` |
| KEY22 | tan `function tan` | tan^-1 `function atan` | i `text i` |
| KEY23 | ( `text (` | fourier `function fourier` | j `text j` |
| KEY24 | ) `text )` | ifourier `function ifourier` | k `text k` |
| KEY25 | , `text ,` | ilaplace `function ilaplace` | l `text l` |
| KEY26 | x `text x` | y `text y` | m `text m` |
| KEY27 | pi `text pi` | doubleintegrate `function doubleintegrate` | n `text n` |
| KEY28 | i `text i` | j `text j` | o `text o` |
| KEY29 | [ `text [` | det `function det` | p `text p` |
| KEY30 | ] `text ]` | transpose `function transpose` | q `text q` |
| KEY31 | = `text =` | < `text <` | r `text r` |
| KEY32 | d/dx `diff` | PARTIAL `partial` | s `text s` |
| KEY33 | INTEGRAL `integral` | DEFINT `defintegral` | t `text t` |
| KEY34 | nPr `function npr` | SIGMA `function sigma` | u `text u` |
| KEY35 | nCr `function ncr` | lim `function limit` | v `text v` |
| KEY36 | n! `function factorial` | nsolve `function nsolve` | w `text w` |
| KEY37 | S<=>D `resultformat toggle` | variance `function variance` | x `text x` |
| KEY38 | 7 `text 7` | mean `function mean` | y `text y` |
| KEY39 | 8 `text 8` | median `function median` | z `text z` |
| KEY40 | 9 `text 9` | stdev `function stdev` | POLY DEG `function degree` |
| KEY41 | DEL `del` | DEL `del` | DEL `del` |
| KEY42 | AC `clear` | SHIP `ship` | AC `clear` |
| KEY43 | 4 `text 4` | min `function min` | sinh `function sinh` |
| KEY44 | 5 `text 5` | max `function max` | cosh `function cosh` |
| KEY45 | 6 `text 6` | sum `function sum` | tanh `function tanh` |
| KEY46 | * `text *` | dot `function dot` | fft `function fft` |
| KEY47 | / `text /` | samplevariance `function samplevariance` | mod `function mod` |
| KEY48 | 1 `text 1` | conj `function conj` | normalpdf `function normalpdf` |
| KEY49 | 2 `text 2` | mag `function mag` | normalcdf `function normalcdf` |
| KEY50 | 3 `text 3` | arg `function arg` | binompdf `function binompdf` |
| KEY51 | + `text +` | re `function re` | binomcdf `function binomcdf` |
| KEY52 | - `text -` | im `function im` | poissonpdf `function poissonpdf` |
| KEY53 | 0 `text 0` | rect `function rect` | UPPER NEXT `alpha upper` |
| KEY54 | . `text .` | polar `function polar` | GREEK NEXT `alpha greek` |
| KEY55 | x10^n `times10` | approx `function approx` | poissoncdf `function poissoncdf` |
| KEY56 | Ans `text A1` | Ans `text A1` | Ans `text A1` |
| KEY57 | EXE `exe` | EXE `exe` | EXE `exe` |
