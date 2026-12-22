# SDアプリ・科学資料とカスタムキー

[目次](README.md) · [同じ機能の実装解説](../Dev/apps.md)

## SD appsで逆行列を求める

Home → SD apps → Matrix inverse を選び、行列 `[[2,0],[0,4]]` を入力して実行します。対角成分が0.5と0.25になれば成功です。行が同じ行列には逆行列がありません。アプリが一覧に出ないときは [アプリ一覧](../Calc_data/sd_card/dentaku/apps/index.json) と各JSONのファイル名を確認します。

## Scienceで資料を読む

Home → Science から定数や公式を選びます。カードを戻した後はRELOADを使います。資料は閲覧用で、計算に使われる定数は変化しません。[資料一覧](../Calc_data/sd_card/dentaku/science/index.txt) は1行に「表示名|ファイル名」を書きます。

## KEY3とKEY4に機能を割り当てる

[設定例](../Calc_data/sd_card/dentaku/keymap.json) を使うと、KEY3で変換、KEY4で行列・統計の関数を呼び出せます。設定例を複製し、まず1キーだけ変更して動作を確認します。HOME、十字、BACK、DEL、AC、Ans、EXEは変更できません。省略した一般キーは未割り当てになります。
