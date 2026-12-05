# 出力の既定をひっくり返す (v70)

## 経緯

iwac 誕生時は OS に ELF ローダが無く、生バイナリ
しか出せなかった。v14 で KosabaOS 用 ELF が
`--kosaba` として後付けされ、既定は生バイナリの
まま残った。

今は iwac の出力の大半が KosabaOS 上で走るものに
なっている。2026-12-05、クラウド KosabaOS
(machine1 の QEMU) で `run IWAC.ELF HELLO.C` と
打ったら、`--kosaba` 無しで生バイナリが hello.elf
に書かれて `[elf] bad magic` で弾かれた。黙って
間違った形式が出るのが一番よくない、というのが
動機の芯。ユーザーの方針決定 (2026-12-05):
「OS のないベアメタル用の方をオプションに
すればよかった」。

## 決め

- 既定 (フラグ無し) = KosabaOS 用 ELF
  (現在の `--kosaba` の出力)
- 生バイナリは明示オプション `--bare` で出す
- `--kosaba` は互換として残す (明示すれば従来
  どおり KosabaOS 用になる)。既存のレシピ
  (build-nami.sh の `--kosaba --elf`、nori /
  asari のビルドスクリプト等) は全部 `--kosaba`
  明示なので、そのまま動く
- `--bare` と `--kosaba` の併用はエラー
- `--asari` / `--elf` は既定 (KosabaOS) で
  そのまま使える。`--bare` との併用はエラー
- 従来形 (`iwac '65+1'`) も同じ規則に従う。
  特例は作らない (規則は1つ: フラグ無し =
  KosabaOS)

## 追随の範囲 (洗い出し済み、2026-12-05)

- src/07-main.c: オプション解析と usage
- src/01-head.c: 概説コメントの `--kosaba` の
  説明箇所
- test.sh: 素の呼び出し約270箇所と check_error、
  `--caps` 3件に `--bare` を明記する
  (`--kosaba` 明示の116箇所は無変更)
- examples/hello.c: 使い方コメント
  (`iwac --bare hello.c > hello.bin`)
- README.md: 使い方の2箇所 (432行・517行付近)

影響なしを確認したもの:

- ビルドスクリプト群 (kosaba/build-kosaba.sh、
  build-frag.sh、build-shirasu.sh、nori 側):
  全部 `--kosaba` 明示
- `__KOSABA__` は target_kosaba に追随するので
  自動で切り替わる
- KosabaOS 側の利用者 (nami 等): `--kosaba`
  明示なので無変更

## 新しいテスト (test.sh に v70 の節)

- フラグ無しで ELF が出る (マジック確認)
- `--bare` の出力が従来の既定と一致する
- `--kosaba` 明示がフラグ無しと一致する
- `--bare --kosaba` の併用はエラー
- `--elf` が単独で使える、`--bare --elf` は
  エラー

## 割り切り

OS 上で `iwac.elf --bare hello.c` とすると、
rt の決める出力名は hello.elf のままで中身が
生バイナリになる。名前は `--out` で変えられる
ので、本体では直さない。

## 実装の記録 (2026-12-05、済み)

決めのとおりに実装した。検証で確認したこと:

- 既定の出力は `--kosaba` 明示とバイト一致
- `--bare` の出力は旧既定とバイト一致
  (examples/hello.c と '65+1' で旧ビルドと
  比較)
- test.sh は farm (run 20261205-134634、
  一意な ok 471 = 期待値) と GitHub Actions
  (run 47526829739) の両方で PASS

初回の farm / Actions は1件だけ FAIL した:
v31 の節に残っていた旧規則のテスト
(「--kosaba 無しの --elf は失敗する」)。
v70 では `--elf` 単独が通るのが正しいので、
テストを新規則 (--bare との併用が禁止) へ
直した。見落とした原因は、その行の fail
メッセージに `--kosaba` の文字列が含まれて
いて、移行の残件 grep (フラグを含む行を
除外) から漏れたこと。
