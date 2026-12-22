# 単位付き計算と単位の追加

[目次](README.md) · [同じ機能の使い方](../README/units.md)

## 処理の流れと変更時の注意

単位一覧からの記号挿入、カタログの解決、倍率と次元の演算を順に追う。基本のSI次元とJPYを扱い、乗除では次元指数を加減し、加減算では一致を要求する。pctは0.01の無次元倍率。内蔵名と接頭辞つきの解釈が衝突しないようにする。

## 実装を読む順序

- [ui/units_app.hpp](../Calc_data/ui/units_app.hpp)
- [core/scientific/units_catalog.cpp](../Calc_data/core/scientific/units_catalog.cpp)
- [core/scientific/units.cpp](../Calc_data/core/scientific/units.cpp)
- [sd_card/dentaku/units.json](../Calc_data/sd_card/dentaku/units.json)

## 回帰確認の手順と期待値

1 kohmと2 mAの積を2 Vに換算する。VとAの加算は拒否し、単位の異なる値を数値だけで合算しない。追加カタログの読込前後に内蔵単位を再計算する。
