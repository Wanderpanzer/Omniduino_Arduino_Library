# Omniduino Arduino Library

外部のArduino互換マイコンから、[Yahboom Omniduino](https://github.com/YahboomTechnology/Omniduino-Car/tree/master) ロボットカーをUARTコマンドで操作するためのライブラリです。
Yahboom Omniduino ロボットカー に [Yahboomアプリ対応ファームウェア](https://github.com/YahboomTechnology/Omniduino-Car/tree/master/7.Remote%20control%20course/1.APP%20control/Omniduino_APP_control_code) を書き込んだもの (以下「ファームウェア」) を他のマイコンから制御する想定です。

## 特徴

- `HardwareSerial` と `SoftwareSerial` のどちらも使用可能
- Arduino UNO / Mega / ESP32など、Arduino環境で `Print` を実装するシリアルオブジェクトに対応
- `String` を使わず固定長バッファでコマンドを生成
- [Yahboomアプリ通信プロトコル](https://github.com/YahboomTechnology/Omniduino-Car/blob/master/10.Hardware%20and%20communication%20protocol/Omniduino%20APP%20communication%20protocol.pdf) に合わせたコマンドを送信
- **Queuedコマンド送信モードを実装**
  - `update()`による非ブロッキング送信間隔管理（1回につき最大1パケット）
  - ジョイスティック・サーボ・RGB効果・音楽選択の未送信コマンドを最新値に集約
  - 固定長16件の送信キュー（動的メモリ確保なし）
  - キューが満杯の場合は新規登録を`false`で通知
  - `emergencyStop()`で通常キューを破棄し、停止を優先
  - モード切替・RGB・ブザー・音楽再生時のファームウェア側ブロッキングを考慮した待ち時間設定


- 受信応答や走行状態の読み取りは行わ(行え)ない（提供されているプロトコルに応答仕様がないため）



## 接続・初期化

ファームウェアは `Serial.begin(9600)` でUARTを初期化しています。外部マイコン側も9600bpsに設定してください。

```cpp
#include <Omniduino.h>

Omniduino car(Serial1);

void setup() {
  Serial1.begin(9600);
}
```

`Omniduino` クラスは`Print`インターフェースを受け取ります。シリアルポート自体の `begin()` は、UART番号・GPIO指定などのボード仕様差異を吸収するためにスケッチ側で行います。

#### ボード別の例

- Arduino Megaなど：`Omniduino car(Serial1);`
- ESP32：`Serial1.begin(9600, SERIAL_8N1, rxPin, txPin);` の後に `Omniduino car(Serial1);`
- Arduino UNO：`SoftwareSerial robotUart(rxPin, txPin);` を作り、`Omniduino car(robotUart);`

このライブラリはファームウェアに対してコマンドを送るだけです。UARTの受信側は使用しません。



## 送信モード

### 1. Immediate

ライブラリの各メソッドを呼ぶと、その場でUARTへ送ります。送信間隔はスケッチ側で管理します。コンストラクタ直後の初期モードもImmediateです。

```cpp
car.setSendMode(Omniduino::SendMode::Immediate);
car.setJoystick(128, 200);  // その場で送信
```

### 2. Queued

メソッド呼び出しはキューへの登録だけを行います。`loop()`から`update()`を繰り返し呼ぶと、設定された間隔で1回につき最大1パケットを送信します。`delay()`で待つ必要はありません。

```cpp
#include <Omniduino.h>

Omniduino car(Serial1);

void setup() {
  Serial1.begin(9600);
  car.begin();

  car.setSendMode(Omniduino::SendMode::Queued);
  car.setCommandInterval(50);          // 通常コマンド間隔
  car.setBlockingCommandInterval(500); // Mode/RGB/Buzzer後
  car.setMusicCommandInterval(900);    // 音楽コマンド・再生中

  car.setMode(Omniduino::Mode::Manual);
  car.setRgbEffect(Omniduino::RgbEffect::Breathing);
  car.setJoystick(128, 210);
}

void loop() {
  // センサー・ボタンなど、他の処理を止めずに送信できる
  car.update();
}
```

`update()`は1回につき1パケットまでです。通常のキュー送信中は`update()`を頻繁に呼び出してください。呼び出し間隔が長いと、送信も遅れます。

## 送信間隔の初期値

| 設定 | 初期値 | 用途 |
|---|---:|---|
| `setCommandInterval(ms)` | 50 ms | 通常コマンド同士の間隔 |
| `setBlockingCommandInterval(ms)` | 500 ms | Mode / RGB / Buzzerの後 |
| `setMusicCommandInterval(ms)` | 900 ms | Musicコマンド、および音楽再生中の後続コマンド |

各値は1ms以上を指定してください。0は受け付けず`false`を返します。これらは実機試験の出発点であり、すべての環境での動作を保証する値ではありません。

#### なぜ待ち時間を分けているか

ファームウェアでは、以下の受信コマンド処理が同期的に時間を消費します。

- `Mode`：コマンド処理中に`whistle()`を呼び、約400ms待つ
- `RGB`：コマンド処理中に`whistle()`を呼び、約400ms待つ
- `Buzzer`：メインループ側で`whistle()`を呼び、約400ms待つ
- `Music`：音符ごとの再生関数が`delay()`またはループ処理を行う。音符の長さによっては約800ms程度メインループが戻らない

受信処理が止まっている間にパケットを送り続けるとUART受信バッファがあふれる可能性があります。Queuedモードではこれを避けるため、通常間隔に加え、ブロッキング処理後の待ち時間を設けています。

ファームウェアから音楽再生終了通知などは返らないため、ライブラリは **`Music::Off`コマンドが送信されるまで「音楽再生中の可能性あり」と扱い、後続コマンドの間隔を長めにします** 。曲が自然終了したことをライブラリ側で検知することはできません。

自律走行モードの内部処理にも`delay()`を含む箇所があるため、500msで必ず処理が完了する保証はありません。実機の様子を見て必要に応じて間隔を大きくしてください。

## キューの動作

### 最新値に置き換えるコマンド

次のコマンドは、まだ送信されていない同種のコマンドがキューにある場合、古いものを取り除いて最新値に置き換えます。

- `setJoystick(x, y)`：最新の座標だけを残す
- `setServoAngle(degrees)`：最新の角度だけを残す
- `setRgbEffect(effect)`：最新の効果指定だけを残す
- `setMusic(music)`：最新の曲指定だけを残す

置き換える際はキュー内の古い位置から削除し、新しい呼び出し時点の末尾へ追加します。このため、他の種類のコマンドとの呼び出し順を維持しやすくなります。

### 順番を保持するコマンド

以下は操作回数や順序に意味があるため、まとめずにFIFOで保持します。

- `accelerate()` / `decelerate()`：速度を10ずつ増減する
- `spinLeft()` / `spinRight()` / `stopSpin()`
- `setMode()`：モード変更
- `whistle()`

キューは固定16件です。空きがない場合、新しい登録は`false`を返します。`getQueueCount()`で待ち件数を確認できます。

## 緊急停止

```cpp
void loop() {
  if (stopButtonPressed) {
    car.emergencyStop();
  }

  // 緊急停止の送信中も呼び続ける
  car.update();

  if (!car.isEmergencyStopPending()) {
    // 通常の操縦コマンドを再開できる
  }
}
```

`emergencyStop()`は、通常キュー内の未送信コマンドをすべて破棄します。最後に送信したモードが自律モード（Around / Avoid / Translation）なら、直後の`update()`においてまず`$Mode,00#`（手動モード）を送り、その後`$X128,Y128#`を送ります。手動モードならジョイスティック中央コマンドだけを優先送信します。

緊急停止中は、停止シーケンスが終わるまで通常コマンドの登録は`false`を返します。`update()`を呼び続けてください。

**これは停止コマンドを優先して送る機能であり、安全規格上の緊急停止装置ではありません。** 標準通信プロトコルにはACKがなく、機体が実際に停止したかを確認できません。必要なら電源遮断など独立したハードウェア停止手段を設けてください。


## キュー管理API

| API | 内容 |
|---|---|
| `begin()` | キュー・内部タイミングを初期化。UART設定は行わない |
| `setSendMode(SendMode::Immediate / Queued)` | 送信モードを変更。保留中のコマンドは破棄 |
| `setCommandInterval(ms)` | 通常送信間隔を設定 |
| `setBlockingCommandInterval(ms)` | Mode/RGB/Buzzer後の待ち時間を設定 |
| `setMusicCommandInterval(ms)` | 音楽関連の待ち時間を設定 |
| `update()` | キュー処理。最大1パケット送信 |
| `clearQueue()` | 通常・緊急の保留コマンドを消去 |
| `getQueueCount()` | 保留中の総件数（緊急停止シーケンスを含む） |
| `getQueueCapacity()` | キュー容量（16） |
| `isQueueFull()` | 通常キューが満杯か |
| `emergencyStop()` | キューを破棄し、停止コマンドを優先 |
| `isEmergencyStopPending()` | 緊急停止シーケンスが残っているか |

## コマンドAPI

| メソッド | 動作 | 送信コマンド |
|---|---|---|
| `spinLeft()` | 左旋回 | `$Spin,11#` |
| `spinRight()` | 右旋回 | `$Spin,21#` |
| `stopSpin()` | 旋回停止 | `$Spin,00#` |
| `accelerate()` | 速度を10増加 | `$Speed,11#` |
| `decelerate()` | 速度を10減少 | `$Speed,21#` |
| `whistle()` | ブザーを鳴動 | `$Buzzer,11#` |
| `setRgbEffect(RgbEffect::Breathing)` | LEDエフェクト:Breathing | `$RGB,11#` |
| `setRgbEffect(RgbEffect::Marquee)` | LEDエフェクト:Marquee | `$RGB,21#` |
| `setRgbEffect(RgbEffect::Water)` | LEDエフェクト:Waterfall | `$RGB,31#` |
| `setRgbEffect(RgbEffect::Colorful)` | LEDエフェクト:Colorful | `$RGB,41#` |
| `setRgbEffect(RgbEffect::Off)` | LED消灯 | `$RGB,00#` |
| `setMusic(Music::Star)` | 音楽再生:Twinkle Little Star | `$Music,11#` |
| `setMusic(Music::Bingo)` | 音楽再生:Bingo | `$Music,21#` |
| `setMusic(Music::MerryChristmas)` | 音楽再生:Merry Christmas | `$Music,31#` |
| `setMusic(Music::OdeToJoy)` | 音楽再生:Ode to Joy | `$Music,41#` |
| `setMusic(Music::Birthday)` | 音楽再生:Happy Birthday | `$Music,51#` |
| `setMusic(Music::Off)` | 音楽停止 | `$Music,00#` |
| `setMode(Mode::Manual)` | 手動モード | `$Mode,00#` |
| `setMode(Mode::Around)` | 自律モード:[Around](https://github.com/YahboomTechnology/Omniduino-Car/blob/master/6.Ominiduino%20Car%20Advanced%20course/7.Car%20Around%20mode/6.7%20Car%20Around%20mode.pdf) | `$Mode,11#` |
| `setMode(Mode::Avoid)` | 自律モード:[Avoid](https://github.com/YahboomTechnology/Omniduino-Car/blob/master/6.Ominiduino%20Car%20Advanced%20course/6.Avoid%20mode/6.6%20Avoid%20mode.pdf) | `$Mode,21#` |
| `setMode(Mode::Translation)` | 自律モード:[Translation](https://github.com/YahboomTechnology/Omniduino-Car/blob/master/6.Ominiduino%20Car%20Advanced%20course/8.Car%20Translation%20mode/6.8%20Car%20Translation%20mode.pdf) | `$Mode,31#` |
| `setJoystick(x, y)` | ジョイスティック入力 | `$Xddd,Yddd#` |
| `stop()` | 走行・旋回停止 | `$X128,Y128#` |
| `setServoAngle(degrees)` | サーボ角度指定 | `$Servo,ddd#` |

`setJoystick()` は x/y 方向それぞれ0～255の範囲で速度の大きさを指定 **(128が停止)**、
`setServoAngle()` は0～180の範囲を受け付けます。範囲外の値は送信せず `false` を返します。
Queuedモードでは各メソッドの返り値`true`はキューに登録できたことを意味します。Immediateモードでは各メソッドの返り値`true`はシリアルオブジェクトへの書き込みが完了したことを意味します。**これらはファームウェア側がコマンドを受け付けたという応答ではありません。**


## その他のファームウェアの注意点

1. **自律モード中は通常コマンドが無視されます。** `Around` / `Avoid` / `Translation` のいずれかが有効な間、ファームウェアは `Mode` コマンド以外の処理を打ち切ります。手動操縦に戻すには、まず `setMode(Mode::Manual)` を送ってください。その後、間隔を空けてジョイスティック入力します。
2. `accelerate()` / `decelerate()` は絶対速度の設定ではなく、ファームウェア内の速度制御パラメータを10ずつ増減させます。初期値40、下限30、上限60です。
3. `setRgbEffect()` / `setMode()` を呼ぶとファームウェアはブザーを鳴動します（手動モードへの切り替えも同様です）。
4. ファームウェアは受信コマンドに対するACK、位置、速度、バッテリー情報などを返信しません。このライブラリだけで走行状態を読み取ることはできません。

## 電気的な接続について

実機基板のUART端子のピン番号、コネクタ配列、信号電圧を確認してから配線してください。一般にUART接続では、送信側マイコンTXを受信側RXへ接続し、GNDを共通化します。ESP32等の3.3V系GPIOへ5V信号を直接入力しないでください。信号電圧が一致しない場合は適切なレベル変換を使用してください。

