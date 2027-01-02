# シーンごとの IN/OUT

<!-- node ui/tools/build.mjs が作る。手で直さない -->

シーンが、どの操作に何を渡し、答えのどの欄を使うか。宣言と操作の形から作る。同じ名前の `.json` は機械が読む物、`.md` は人が読む物で、中身は同じ。

| シーン | 題 | 読む | 行う | まだ口が無い物 |
|---|---|---|---|---|
| [`enroll`](enroll.md) | 顔を登録する | 2 | 4 | 2 |
| [`face`](face.md) | 顔で出席 | 1 | 0 | 1 |
| [`kiosk`](kiosk.md) | 出席 | 1 | 1 |  |
| [`mfa`](mfa.md) | ログインの確かめ | 3 | 1 | 1 |
| [`nearby`](nearby.md) | 近くのスマホで入る | 2 | 0 |  |
| [`passkey`](passkey.md) | スマホで出席 | 1 | 0 |  |
| [`passkey-register`](passkey-register.md) | パスキーの登録 | 1 | 0 |  |
| [`phone`](phone.md) | 自分のスマホで出席 | 1 | 0 | 1 |
| [`review`](review.md) | 申請 1 件 | 3 | 5 | 2 |
| [`reviews`](reviews.md) | 写真の申請 | 2 | 0 | 1 |
| [`staff`](staff.md) | 職員 | 1 | 1 | 2 |
