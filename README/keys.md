# キー操作と数式編集

[目次](README.md) · [同じ機能の実装解説](../Dev/keys.md)

HOMEでアプリ一覧に戻り、十字キーで選んでEXEで開きます。BACKは一段戻ります。式の中で1文字直すときは左右で位置を選び、DELで削除します。

SHIFTとALPHAは押した後も有効です。同じキーをもう一度押すと通常に戻ります。式の編集中はSHIFT＋BACKが式の簡約、ALPHA＋BACKがφになるので、戻りたいときは先にモードを解除してください。

このページはALPHAの文字入力、Greek文字を含む変数名、数式エディターの定積分・lim空欄の移動方法を説明します。キーの物理配置や配線は変更しません。

## ALPHAの文字入力

ALPHAモードではKEY14〜KEY39が順に小文字のa〜zを入力します。ALPHAは保持式なので、続けて文字を入力できます。大文字・Greek文字への指定は次の1文字だけに適用されるprefixです。

| 操作 | 効果 |
| --- | --- |
| ALPHA＋KEY53（0） | 次の文字を大文字にする |
| ALPHA＋KEY54（.） | 次の文字をGreekにする |
| 両方を1回ずつ指定 | 次の文字を大文字Greekにする |

二つのprefixの指定順は問いません。同じprefixキーをもう一度押すと、その指定だけを解除します。十字キーの移動では指定を維持します。文字入力など別のキー操作、固定cancel、またはモード変更で未使用prefixは解除されます。ALPHAとSHIFTは同時に保持されません。

Greek prefixで入力する文字はKEY14〜39のa〜zに対応します。対応はa→α、b→β、c→χ、d→δ、e→ε、f→φ、g→γ、h→η、i→ι、j→ϑ、k→κ、l→λ、m→μ、n→ν、o→ο、p→π、q→θ、r→ρ、s→σ、t→τ、u→υ、v→ς、w→ω、x→ξ、y→ψ、z→ζです。大文字prefixは対応するGreek大文字を入力します。実際のキー配置はキー割り当て表を参照してください。

## Greekを含む変数名

Greek文字は表示・保存時に実際のUTF-8文字として扱います。Greek小文字・大文字を区別し、ASCII文字と組み合わせた名前も使えます。名前付きメモリーは登録名単位で参照され、式中でGreekを含む名前を文字列として入力できます。名前は最大24バイトです（UTF-8では文字数ではなくバイト数で数えます）。

既存式との互換性のため、θはtheta、πはpiとして同じ識別子に正規化されます。πは定数です。大文字Πはπと同じ定数にはならず、変数名として扱われます。他のGreek文字は大小を区別します。例えばμとΜは別の名前です。

Unitsでも登録名を優先し、登録されたμやΩ、Greekを含む複合名を参照できます。未登録のμA・kΩなどは従来どおり単位として解釈します。SD appsの入力欄でも登録メモリーを使えますが、SDプログラム自体のローカル変数名は従来どおりASCIIです。

Greek文字は二乗キーでも1文字として保持し、前の文字列やカーソル位置を分割しません。`×10ⁿ`キーをGreek変数の後で使った場合も、変数と10のべきの積として扱います。β・α・Γなどの字形は実LCDでの指摘を反映し、英数字の描画を維持したままGreek専用の7×9字形へ改善しています。

## 定積分・limの空欄移動

空欄内では左右キーでその空欄の中を移動し、端に達したときに次の欄へ移ります。

### 定積分

定積分は上限・下限・被積分式・微分変数の欄を持ちます。

- 被積分式で上を押すと上限、下を押すと下限へ移動します。
- 上限または下限の末尾で右を押すと被積分式へ移動します。
- 被積分式の末尾で右を押すと微分変数へ移動します。微分変数の末尾で右を押すと積分全体の後ろへ出ます。
- 被積分式の先頭で左を押すと下限の末尾、微分変数の先頭で左を押すと被積分式の末尾へ戻ります。
- 積分全体の右側から左キーで戻ると、まず右端の微分変数の末尾へ入ります。そこから被積分式、積分範囲へ戻れます。上限・下限の先頭で左を押すと積分全体の前へ出ます。
- 上限で上、下限で下を押しても反対側へ折り返しません。

### lim

limの注釈欄は変数、目標値、必要に応じて方向を入力し、その後に本体を入力します。

- 本体で下を押すと注釈へ移り、上を押すと注釈から本体へ戻ります。
- 右キーで変数→目標値→方向→本体の順に移動します。方向欄がない場合は目標値から本体へ進みます。
- 左キーでは逆順に移動します。
- lim全体の右側から左キーで戻ると本体へ入り、注釈の変数の先頭から左を押すとlim全体の前へ出ます。

Σ、分数、累乗など他の構造の空欄移動は従来の動作を維持します。

## キー早見表

Settings → Key mapでも確認できます。

| 物理KEY | NORMAL | SHIFT | ALPHA |
| --- | --- | --- | --- |
| KEY1 | SHIFT | SHIFT | SHIFT |
| KEY2 | ALPHA | ALPHA | ALPHA |
| KEY3 | KEY3 | KEY3 | KEY3 |
| KEY4 | KEY4 | KEY4 | KEY4 |
| KEY5 | HOME | HOME | HOME |
| KEY6 | UP | UP | UP |
| KEY7 | HIST | SOLVE | theta |
| KEY8 | LEFT | LEFT | LEFT |
| KEY9 | RIGHT | RIGHT | RIGHT |
| KEY10 | BACK | SIMPL | phi |
| KEY11 | VARS | EXPAND | tau |
| KEY12 | DOWN | DOWN | DOWN |
| KEY13 | GRAPH | FACTOR | omega |
| KEY14 | a/b | gcd | a |
| KEY15 | sqrt | nroots | b |
| KEY16 | x^y | x^2 | c |
| KEY17 | log | laplace | d |
| KEY18 | ln | exp | e |
| KEY19 | Abs | e | f |
| KEY20 | sin | sin^-1 | g |
| KEY21 | cos | cos^-1 | h |
| KEY22 | tan | tan^-1 | i |
| KEY23 | ( | fourier | j |
| KEY24 | ) | ifourier | k |
| KEY25 | , | ilaplace | l |
| KEY26 | x | y | m |
| KEY27 | pi | doubleintegrate | n |
| KEY28 | i | j | o |
| KEY29 | [ | det | p |
| KEY30 | ] | transpose | q |
| KEY31 | = | < | r |
| KEY32 | d/dx | PARTIAL | s |
| KEY33 | INTEGRAL | DEFINT | t |
| KEY34 | nPr | SIGMA | u |
| KEY35 | nCr | lim | v |
| KEY36 | n! | nsolve | w |
| KEY37 | S<=>D | variance | x |
| KEY38 | 7 | mean | y |
| KEY39 | 8 | median | z |
| KEY40 | 9 | stdev | POLY DEG |
| KEY41 | DEL | DEL | DEL |
| KEY42 | AC | SHIP | AC |
| KEY43 | 4 | min | sinh |
| KEY44 | 5 | max | cosh |
| KEY45 | 6 | sum | tanh |
| KEY46 | * | dot | fft |
| KEY47 | / | samplevariance | mod |
| KEY48 | 1 | conj | normalpdf |
| KEY49 | 2 | mag | normalcdf |
| KEY50 | 3 | arg | binompdf |
| KEY51 | + | re | binomcdf |
| KEY52 | - | im | poissonpdf |
| KEY53 | 0 | rect | UPPER NEXT |
| KEY54 | . | polar | GREEK NEXT |
| KEY55 | x10^n | approx | poissoncdf |
| KEY56 | Ans | Ans | Ans |
| KEY57 | EXE | EXE | EXE |
