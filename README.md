# HIRO_Calc

ESP32-S3 / ESP32-P4向けの関数電卓です。分数や数式の計算、グラフ描画、単位換算、SDカードからのアプリ追加に対応します。

- [使い方と計算例](README/README.md) — 初めて使う方はこちらから。
- [機能別の開発ガイド](Dev/README.md) — ソースの構成、変更時の注意、回帰確認の手順。
- [実機向けソース](Calc_data/) · [ビルド手順](Calc_data/BUILDING_JA.md) · [ライセンス](Calc_data/LICENSE_SCOPE.txt)

現在のmainは自動Ship対応の開発版です。実機での完全動作は未確認です。待機・終了用の外部GIF画像は含みません。

**開発版の自動終了にご注意ください。** 基板用配線では初期設定で無操作が5分続くと待機画面になり、さらに5分経つと確認なしで終了処理が始まります。無効にするには Settings → GIF idle timeout を OFF にします。 [自動終了の条件](README/power.md)
