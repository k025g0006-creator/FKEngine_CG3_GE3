# FKEngine

| ブランチ | Debug | Development | Release |
| --- | --- | --- | --- |
| main | [![Debug build](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/build-debug.yml/badge.svg?branch=main&event=push)](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/build-debug.yml?query=branch%3Amain) | [![Development build](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/build-development.yml/badge.svg?branch=main&event=push)](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/build-development.yml?query=branch%3Amain) | [![Release build](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/build-release.yml/badge.svg?branch=main&event=push)](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/build-release.yml?query=branch%3Amain) |

`FKAlpha.slnx`をVisual Studioで開いて使用します。構成は`Debug`・`Development`・`Release`、プラットフォームは`x64`です。現在のツールセットは`v145`です。

## フォルダ構成

| 場所 | 内容 |
| --- | --- |
| `Source/App` | FKAlpha の起動、タイトル（TitleScene）、機能確認用の GameScene |
| `Source/MyGame` | 自作ゲーム専用の起動処理（main.cpp）とプレイ画面（PlayScene.cpp） |
| `GameResources` | 自作ゲームの画像・音声など。ビルド時に MyGame の Resources へコピー |
| `Source/CG3` | `CG3.vcxproj` でビルドする評価課題1。入口は `Cg3DemoMain.cpp` |
| `Source/Engine/Core` | ウィンドウ、ログ、文字列処理 |
| `Source/Engine/Graphics` | DirectX基盤と描画リソース |
| `Source/Engine/Input` | 入力処理 |
| `Source/Engine/Audio` | 音声処理 |
| `Source/Engine/Math` | ベクトル・行列 |
| `Source/Engine/Debug` | デバッグカメラ、リソースリーク確認 |
| `Resources` | モデル、テクスチャ、音声などの素材 |
| `Resources/Shaders` | HLSLシェーダーと共通定義。CG3 デモ用は `Resources/Shaders/CG3` |
| `externals` | 使用中の外部ライブラリ（DirectXTex・ImGui・Assimp・nlohmann JSON） |
| `Config` | 共通ビルド設定、ImGuiの配置設定、スペルチェック辞書 |
| `../FKEngine_Build` | プロジェクト外に置く実行ファイル、静的ライブラリ、中間ファイル、ログ |
| `Archive` | 旧コピー、提出用フォルダ、旧設定の保管場所 |

## ビルドと実行

- 共通出力先：`../FKEngine_Build/`（現在の配置では`C:\FKEngine_Build`）
- GE3 の実行ファイル：`../FKEngine_Build/Bin/x64/<構成>/FKAlpha.exe`
- 自作ゲームの実行ファイル：`../FKEngine_Build/Bin/x64/<構成>/MyGame/MyGame.exe`
- CG3 の実行ファイル：`../FKEngine_Build/Bin/x64/<構成>/CG3/CG3.exe`
- 外部ライブラリ：`../FKEngine_Build/Lib/x64/<構成>/DirectXTex.lib` と `ImGui.lib`
- 中間ファイル：`../FKEngine_Build/Obj/x64/<構成>/<プロジェクト>/`
- DirectXTexの生成シェーダー：`../FKEngine_Build/Generated/DirectXTex/x64/<構成>/`
- 実行時ログ・クラッシュダンプ：実行ファイルの隣の`Logs/`・`Dumps/`

出力先は`Config/BuildSettings.props`の`FKEngineOutputRoot`で一括設定しています。プロジェクトをコピー・提出する際は、隣の`FKEngine_Build`を含める必要はありません。整理前の生成物と過去のログも同フォルダへ引き継いでいます。

Visual Studioでの作業ディレクトリは、`FKAlpha` がプロジェクトのルート、`CG3` が `CG3.exe` のある出力フォルダです。ビルド後には、必要な素材・シェーダー・DXCのDLLが各実行ファイルの隣にコピーされます。実行フォルダを別の場所へ渡すときは、実行ファイルに付属する `Resources`、設定、DLL も一緒にコピーしてください。

DirectXTexとImGuiはソリューション内の静的ライブラリプロジェクトとしてビルドし、プロジェクト参照でリンクします。添付版の ImGui 1.93.2 WIP は、`FKAlpha` と `CG3` の Debug・Development・Release すべてで有効です。

新しいC++ファイルは担当する`Source`配下に置いてプロジェクトへ登録し、ソリューションエクスプローラーでも同じフォルダのフィルターへ追加してください。

## JSON を使う

`FKEngine`、`FKAlpha`、`MyGame`、`CG3` では、全構成で nlohmann JSON 3.12.0 を使えます。`externals/json/include` にヘッダーを同梱しています。追加のリンク設定は不要です。

```cpp
#include <nlohmann/json.hpp>

void Example()
{
    const nlohmann::json settings = {{"speed", 320.0f}};
    const auto text = settings.dump(2);
    const auto loaded = nlohmann::json::parse(text);
    const float speed = loaded.value("speed", 320.0f);
}
```

配布時は `externals/json/LICENSE.MIT` の著作権表示と許諾文を同梱してください。

## Blender 5.1 から FK Editor に送る

1. `FKAlpha` をビルドして起動し、ヒエラルキーの「Blender → 連携・再読み込み」を選びます。
2. 「Blender を起動」を押します。標準の `C:\Program Files\Blender Foundation\Blender 5.1\blender.exe` で、実行ファイル横の `Blender/FKLink.py` を読み込みます。ユーザー設定や起動ファイルは変更しません。
3. Blender でモデルを開き、オブジェクトモードで送りたいメッシュをまとめて選択します。3D ビューで N を押し、「FKEngine → 選択メッシュを送信」を押します。
4. FK Editor は約0.5秒ごとに更新を確認します。初回は受信モデルだけを表示します。サンプルと重ねるには「Blender モデルだけを表示」をオフにします。左のオブジェクト名から表示・位置・回転・スケール・ベースカラーを編集できます。

**再送すると選択一式が前回の受信内容を置き換えます。** エディター側の調整は Blender には書き戻しません。「自動受信」をオフにすると「再読み込み」を押したときだけ反映します。受信に失敗した場合は直前のモデルを維持します。

受け渡し先は起動した構成の `FKAlpha.exe` と同じ場所にある `Blender/scene.fkmesh` と、その隣の画像です。別の構成ではその構成から Blender を起動してください。ファイルを移す場合は画像も含めてコピーします。外部通信はありません。Blender を別の場所にインストールした場合は、その Blender の起動引数に `--python "FKAlpha.exe のあるフォルダ\Blender\FKLink.py"` を指定します。

- 送信対象は選択した静的メッシュです。モディファイア評価後の形状・法線・アクティブ UV・マテリアルごとの色、Principled BSDF の Base Color に直接接続した PNG/JPEG を扱います。
- Blender の座標 (X, Y, Z) は FK の (X, Z, Y) に変換します。ワールド回転とスケールは頂点に適用し、原点の位置を別に保持します。親子関係、リグ、アニメーション、複雑なシェーダーノードは転送しません。
- 1回あたりマテリアル別の描画単位は最大256個、頂点データは128 MiBまでです。画像は内容ごとに保存するため、差し替え前の画像ファイルも残ります。
- 送信後に `FKAlpha.exe --smoke-test --blender-test` を実行すると、描画・再読み込み・無効ファイルの拒否を検証できます。

## UI画像をドラッグ＆ドロップで配置する

1. `FKAlpha` を起動し、タイトルで Enter を押してゲーム画面に進みます。
2. エクスプローラーから PNG・JPEG・BMP をゲーム画面にドロップします。透過素材には PNG を使います。画像の中心がドロップ位置に来るように配置し、端では画面内に収めます。大きな画像は縦横比を保って縮小します。
3. 「シーン編集 → スプライト」でファイル名の付いた項目を開き、位置・サイズ・回転・透明度を調整します。複製や削除もできます。

複数の画像を同時に追加できます。スプライトは既存分を含めて最大256枚です。配置は現在のゲームシーン内のプレビュー用です。シーンを離れるとリセットされ、元画像や `MyGame` の素材は変更されません。

## 自作ゲームを作る

1. Visual Studio で `FKAlpha.slnx` を開き、`MyGame` を右クリックして「スタートアップ プロジェクトに設定」を選びます。
2. F5 で起動します。サンプルでは矢印キーで画面内のスプライトを動かせます。
3. `Source/MyGame/PlayScene.cpp` の `UpdateInput` で操作、`Update` でゲームの進行、`Draw` で描画を変更します。画像は `GameResources/Player.png` を差し替えて再ビルドします。

`FKAlpha` と `MyGame` はそれぞれ独立した実行プロジェクトです。どちらも `Source/Engine` から作る共通ライブラリ `FKEngine.lib` を参照します。描画や入力などの共通機能は `FKEngine` で開発し、既存のシーンや調整画面を使うときは `FKAlpha` を起動します。両方のコンパイル設定は `Config/Engine.props` で共有します。

`MyGame` の作業ディレクトリは実行ファイルのあるフォルダです。共通シェーダーは `Resources/Shaders` からコピーされるため、ゲーム固有の素材は `GameResources` 内の `Shaders` 以外に置きます。

## GE3・CG3とmainの使い分け

`main` を共通の作業基点とします。`FKAlpha.slnx` を開き、ソリューション エクスプローラーで起動したいプロジェクトをスタートアップ プロジェクトに設定します。`FKAlpha` は GE3 のクラス化されたエンジンとサンプルシーンです。`CG3` は glTF モデルとブラックホール演出を含む評価課題1のデモです。

1. 作業前にmainを最新にし、新しい作業はmainから分けたブランチで進めます。
2. 既存のGE3・CG3で続きを作る場合は、最初にmainをその作業ブランチへマージします。これにより整理後のファイル配置とクラス経由の呼び出しを引き継げます。
3. 変更をコミットしたらmainへマージし、競合は両方の機能が残るように解消します。
4. Debug・Development・Releaseをビルドし、実行時に使うHLSLも確認してからmainをpushします。

`Source/App/main.cpp` の `WinMain` は `Game` を作って `Run()` を呼びます。エンジン層の `Source/Engine/Core/FPFramework` はウィンドウ、DirectX、入力、ImGui、共有スプライト設定、音声デバイスとフレームループを管理します。アプリ層の `Game` は `FPFramework` を継承し、起動オプションの解釈とスモークテストの終了判定を担当します。ImGuiのシーン設定とスモークテストはそれぞれ`GameSceneImGui.cpp`と`GameSceneSmoke.cpp`にあります。パーティクルの発生・更新・描画は`Source/Engine/Graphics/ParticleSystem`が担当します。シェーダーは`Resources/Shaders`を使います。`Archive`内の旧コピーを編集しても実行結果には反映されません。

### アプリとシーン

`FKAlpha.vcxproj` は GE3 の `Source/App/main.cpp` を入口とし、最初に `TitleScene` を表示します。Enter で `GameScene` に進み、Esc でタイトルに戻ります。`TitleScene` はタイトル用の 2D スプライトを描画し、`GameScene` はゲームプレイのスプライト、3D オブジェクト、パーティクル、BGM・SE と ImGui の操作を担当します。

各シーンは `RequestSceneChange()` に `SceneId::Title` や `SceneId::Gameplay` を渡して切り替えを予約します。`SceneManager::ChangeScene()` はエンジン層の `AbstractSceneFactory` を通じて、アプリ層の `SceneFactory` に生成を依頼します。ID の定義とクラスへの対応付けはアプリ層の `SceneId.h` と `SceneFactory.cpp` にあります。

`FPFramework` が `SceneManager` を所有します。`SceneManager` はファクトリーと実行中・予約中のシーンを所有します。存在しない ID やファクトリーでの生成失敗を検出すると、エラーをログに記録して実行中のシーンと既存の予約を維持します。生成に成功した場合は、次のフレームの更新前に旧シーンを終了・破棄し、新シーンを初期化します。

`CG3.vcxproj` は `Source/CG3/Cg3DemoMain.cpp` を入口とする評価課題1の実行プロジェクトです。`Archive` には旧版の資料や提出物を保管しています。

### シーン編集画面

上部の CPU・GPU は FKAlpha プロセスの使用率です。CPU は全論理コア合計が 100% です。GPU は描画に使用するアダプター上の GPU エンジン別の使用率のうち最大値です。約1秒ごとに別スレッドで計測し、計測開始前や取得できない場合は「—」を表示します。対応する Windows 環境では `FKAlpha.exe --smoke-test --usage-test` で両方の値を検証できます。

タイトル画面の「ゲームを始める」（Enter）でゲーム画面に進みます。「シーン編集」上部の「シーン → タイトルに戻る」（Esc）でタイトルに戻ります。再びゲームを始めると、シーン内で編集した値は初期状態に戻ります。

`FKAlpha` で Enter を押してゲーム画面に進むと、「シーン編集」ウィンドウが表示されます。上部のタブで分類を切り替え、項目を開くとその直下で設定を編集できます。「エフェクト」から「CosmicMist」を選ぶと、SDKが有効な環境で再生位置を設定してプレビューできます。

### 平行光の影

「シーン編集 → カメラ・照明 → ライティング」で平行光の向き、影の濃さ、影の柔らかさを調整できます。影の濃さを 0 にすると影用の描画を省きます。影の方向は平行光の向きに追従します。環境光とポイントライト、スポットライトは影の中でも独立して加算されます。

ゲーム画面では、表示中の3Dモデルを平行光の視点から2048×2048の深度テクスチャに描きます。投影範囲は原点を中心に光の向きに対して幅・高さ各32ワールド単位です。

「影の品質」で影を受けるピクセルごとの比較サンプラーの呼び出し回数を選べます。初期値は「バランス」（4回）です。「軽量」（1回）は輪郭がくっきりし、「高品質」（9回）は従来の描画になります。「影の柔らかさ」が 0 の場合も同じ位置の比較は1回にまとめます。ポイントライトとスポットライトは消灯時と照射範囲外で減衰や反射の計算を省きます。

### 音声ファイルの再生

`Sound::Load()` は WAV と MP3 を Media Foundation で読み込み、PCM を XAudio2 へ渡します。非圧縮 WAV は元のサンプルレート、チャンネル構成、ビット深度を使います。圧縮音声の出力は、デコーダーが対応する場合に 32-bit float を使い、それ以外はデコーダーが提供する整数 PCM を使います。読み込んだ音声は PCM に展開してメモリに保持します。

通常起動では `Resources/Alarm01.mp3` を SE として再生し、Space で再度鳴らせます。BGM と SE を追加するときは、たとえば `Resources/Audio/Bgm.mp3` と `Resources/Audio/Jump.mp3` に置き、それぞれ別の `Sound` に読み込みます。BGM は `PlayBgm(audio.Get())` でループし、SE はイベント時に `PlaySe(audio.Get())` で1回再生します。同じ SE を再度鳴らすとその音源の再生が先頭に戻ります。`StopBgm()` と `StopSe()` で個別に停止できます。

実行ファイルのあるフォルダーで `--bgm` を指定すると BGM がループ再生され、`--sound` で SE を差し替えられます。

「オーディオ」タブで「BGM」または「効果音」を開き、再生・停止できます。音源を追加するには、プロジェクトの `Resources/Audio` に MP3 を置いてビルドします。実行フォルダーの `Resources` に直接置いた場合は「音源一覧を更新」を押すと一覧に反映されます。

BGM と SE の「低音ブースト」は個別に 0〜12 dB で設定でき、XAudio2 の FXEQ で 80 Hz 付近を強調します。初期値は 0 dB で、再生中のボイスにも反映します。イコライザーを適用できない出力環境では、元の音で再生します。

「オーディオ → 効果音」で「3D効果音を使う」を有効にすると、使用中のカメラが聞き手になります。「効果音」で「音源の位置」と「減衰が始まる距離」を変更し、「再生」または Space で聞こえ方を確認できます。音源の方向に応じてスピーカーへの配分が変わり、設定距離を超えると音量が下がります。ステレオ素材も1点の音源として扱い、BGMは通常のチャンネル配置で再生します。起動時から有効にするには `--spatial-se` を指定します。

```powershell
.\FKAlpha.exe --bgm 'C:\Music\bgm.mp3' --sound 'C:\Music\jump.mp3'
```

### Effekseer

`FKAlpha` と `CG3` は `Source/Engine/Graphics/EffekseerSceneEffect` にある DirectX 12 の再生処理を共有します。SDK を準備すると、対応する構成で両プロジェクトの Effekseer が有効になります。

1. Effekseer の C++ SDK ソースを展開し、`.\SetupEffekseer.ps1 -SdkSource 'C:\path\to\EffekseerForCpp'` を実行します。Debug・Release 用のライブラリが `x64\EffekseerSDK` に配置されます。
2. `FKAlpha` をビルドして起動し、Enter でゲーム画面に入って F3 を押すと、同梱の CosmicMist を再生できます。

別のシーンから使う場合は、`Initialize` にエフェクトのパスと倍率、`Play` に再生位置を渡します。シーンの更新時にカメラ行列を渡して `Update` を呼び、3D 描画の後で `Draw` を呼びます。続けて Sprite や ImGui を描くときは、エンジン側のディスクリプターヒープを再設定します。`GameScene.cpp` に呼び出し例があります。

SDK の場所は MSBuild の `EffekseerSdkDir` で指定できます。SDK がない環境や `EnableEffekseer=false` を指定したビルドでも、両プロジェクトを起動できます。

### パーティクルのテクスチャグループ

「エフェクト」タブで「Planeパーティクル」を選ぶと、`plane.obj` に設定された画像（現在は `uvChecker.png`）をプレビューできます。「発生数」と「発生位置」を調整し、「パーティクルを追加」を押すと、その画像を使った粒子が発生します。Plane の自動発生は初期状態でオフで、円と Plane の粒子は同時に表示できます。発生数と表示上限はそれぞれのグループに適用され、上限は100個です。

粒子はグループごとに連続したメモリへ確保し、寿命を迎えた要素は末尾と入れ替えて削除します。`ParticleSystem::Update()` はフレーム間の経過時間を秒で受け取り、発生間隔・移動・寿命に使います。

起動と描画の確認には`FKAlpha.exe --smoke-test`も使えます。タイトルを1フレーム、ゲームプレイを3フレーム描画し、タイトルに戻って1フレーム描画してから終了します。確認結果は実行ファイル横の`Logs`に残ります。このモードでは確認中の音声再生を省きます。

## GitHub Actionsの自動ビルド

コミットをpushすると、GitHubの新しいWindows環境でDebug・Development・Releaseをそれぞれビルドします。プルリクエストでも同じ確認を実行します。これらの設定を含むmainから作業ブランチを作成するか、既存のGE3・CG3へmainをマージしてから使ってください。

1. ファイルを編集し、必要なソース・モデル・画像などをコミットしてpushします。
2. GitHubの[Actions](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions)で結果を確認します。
3. 成功するとREADME先頭のバッジが`passing`、失敗すると`failing`になります。バッジをクリックすると該当構成の実行履歴を開けます。

各実行では、プロジェクト参照ファイルの存在、競合マーカーの残存、C++のビルド、全HLSLのコンパイル、実行フォルダへの素材のコピーを確認します。ローカルの生成済みファイルは使いません。必要なファイルを`.gitignore`で除外したままpushすると、この確認で検出できます。実機での描画確認にはPC側の`--smoke-test`を使ってください。

成功した実行のページ下部のArtifactsから、構成別の実行ファイル・素材一式とビルドログを取得できます。保存期間は7日です。

共通処理は`.github/workflows/windows-build.yml`と`Tools/Build-CI.ps1`にあり、構成ごとのワークフローから呼び出します。実行環境は`windows-2025-vs2026`（Visual Studio 2026 / v145）です。

ローカルでもPowerShell 7から同じ確認ができます。

```powershell
./Tools/Build-CI.ps1 -Configuration Debug -OutputRoot C:\FKEngine_Build\CI-Local
```

バッジの表示方法は[GitHub公式ドキュメント](https://docs.github.com/en/actions/how-tos/monitor-workflows/add-a-status-badge)に従っています。初回の実行が完了するまでは、バッジに結果が表示されないことがあります。

## 不要なファイルの検査

| ブランチ | 不要ファイル検査 |
| --- | --- |
| GE3 | [![Repository file check](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/check-repository-files.yml/badge.svg?branch=GE3&event=push)](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/check-repository-files.yml?query=branch%3AGE3) |
| main | [![Repository file check](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/check-repository-files.yml/badge.svg?branch=main&event=push)](https://github.com/k025g0006-creator/FKEngine_CG3_GE3/actions/workflows/check-repository-files.yml?query=branch%3Amain) |

`main`・`GE3`へのpushと、`main`向けのプルリクエストで、Gitの管理対象に不要なファイルが混ざっていないか確認します。mainのバッジは、この設定をmainへマージして実行した後に結果が表示されます。

- `.pdb`・`.obj`などのビルド生成物、実行ファイル、DLL、個人用のVisual Studio設定を検出します。
- `Build`・`x64`・`.vs`・`logs`・NuGetキャッシュなどの出力フォルダも検出します。
- `.gitignore`で除外されているのに、すでにGitで追跡されているファイルも検出します。
- `Resources`内のモデル用`.obj`は許可します。Assimpの静的ライブラリは`Config/RepositoryFilePolicy.json`に理由付きで登録しています。`Source/Engine/Debug`はソースフォルダなので許可します。

手元で確認する場合は、リポジトリのルートで次を実行します。

```powershell
./Tools/Check-RepositoryFiles.ps1
```

不要な生成物を誤ってGitに追加していた場合は、`.gitignore`へ登録したうえで、対象を`git rm --cached -- 対象のパス`でGitの管理から外してコミットします。`--cached`を指定すると、手元のファイルは残ります。必要なモデル・画像・外部ライブラリは削除せず、生成物との違いを確認してください。

検査はファイルを変更・削除せず、見つけたパスと理由を表示して失敗します。GitHubの実行ページのArtifactsからJSON形式の検査結果を取得できます。検出ルールの動作確認も、使い捨てのGitリポジトリで自動実行します。

Gitの除外規則と追跡済みファイルの確認には、[git ls-filesの公式仕様](https://git-scm.com/docs/git-ls-files)を使っています。

### スプライトのクラス構成

- Source/Engine/Graphics/SpriteBase：共通のRootSignature、PSO、専用シェーダー、画面サイズ。アプリ側で1つ生成します。
- Source/Engine/Graphics/Sprite：1枚分の頂点・インデックス・定数バッファ、位置、サイズ、回転、基準点、色・透明度、UV。画像ごとに生成します。

TextureManager::InitializeとSpriteBase::Initialize後に、Sprite::Initializeへ共通設定と画像ファイルパスを渡します。画像はTextureManagerが共有・保持します。SRVの割り当てはSRVInformationManagerが担当します。Spriteはシーンの更新時にUpdateを呼び、3D/Particleの描画後にSpriteBase::SetCommonRenderStateを1回呼んでからDrawします。各インスタンスのComPtrがバッファを解放するので、手動のReleaseは不要です。

初期状態は同じSpriteBaseから2枚の画像を表示します。「スプライト」タブから対象を開き、位置・サイズ・回転・色・透明度・基準点・UVを個別に変更できます。初期UVは左上(0,0)、右下(1,1)です。
SpriteBaseの初期化は、Initialize → CreateGraphicsPipelineState → CreateRootSignatureの順に呼び出し、RootSignatureの完成後にPSOを生成します。描画時はDirectXBase::PreDraw → SRVInformationManager::PreDraw → 3D/Particle描画 → SpriteBase::SetCommonRenderState → 各Sprite::Drawの順です。DirectXBaseは非所有ポインタで参照し、GetDirectXBaseから取得できます。

Spriteの初期化はCreateVertexData、CreateMaterialData、CreateTransformationMatrixDataに分割しています。VertexData（位置・UV・法線）、Material（色・照明フラグ・UV行列）、TransformationMatrix（WVP・World）はSprite内の構造体で、対応するGPUバッファも各インスタンスが所有します。Sprite専用シェーダーも同じレイアウトに揃えています。
数学の共有型はSource/Engine/MathのVector2.h、Vector3.h、Vector4.h、Matrix4x4.h、Transform.hへ分離しています。変形情報はFKEngine::Transform、行列などの自由関数はMath名前空間です。Matrix4x4の演算子は型と同じスコープに置き、Mathの計算へ委譲します。

「スプライトの管理」では、UVチェッカー・モンスターボール画像・円形画像・草・フェンスを選んで1～20枚ずつ生成できます（最大256枚）。選択した1枚の位置・回転・色と透明度・サイズは、Spriteのsetter/getterを通じて編集します。複製は設定を引き継ぎ、少し位置をずらして追加します。個別削除・全削除後も再生成できます。可変リストはstd::vector<std::unique_ptr<Sprite>>で所有し、削除時と終了時に自動解放します。共通のSpriteBaseは変更しません。
描画のsmoke-testは、13枚への追加・複製、個別削除と全削除、空の状態から1枚への再生成を3フレームで確認します。通常起動ではこの自動操作を行いません。

### テクスチャ管理

TextureManagerはGetInstanceで取得し、mainが所有するSRVInformationManagerをInitializeへ渡します。LoadTextureは画像を読み込んでキャッシュへ格納し、同じ画像の再読み込み要求は既存データを再利用します。GetSrvHandleGPUで描画用ハンドル、GetMetadataで元画像の幅・高さ等を取得できます。パスの相対・絶対、./、区切り文字、Windowsの大小文字を正規化します。
SRVInformationManagerは512枠の共有ヒープを持ち、ImGui・テクスチャ・Particleが必要な番号をAllocateで確保します。テクスチャ番号は従来どおり画像の識別に使い、共有ヒープ内の番号はGetSrvIndexで取得します。ImGuiはコールバックで不要なSRVを返却し、番号を再利用します。上限を超える要求はエラーで通知します。
画像のデコードとMipMap生成はTextureManager、GPUリソースの生成・転送はDirectXBaseの役割です。シーン切り替えなどでテクスチャを解放する場合は、描画側の参照を外してから `UnloadTexture(textureIndex)` を呼びます。登録はその時点で外れ、転送用UploadHeap・画像リソース・SRVは `DirectXBase::PostDraw` のGPU完了待ち後に `ReleaseCompletedResources()` で回収します。解放したSRV枠は再利用できます。終了順は、GPU完了 → 全Sprite解放 → TextureManager::Finalize → SRVInformationManager::Finalize → DirectXBase解放です。

ImGui は Windows のフォントフォルダーからメイリオ、游ゴシックの順に探し、どちらも読み込めない場合は ImGui の内蔵フォントを使います。ImGui 描画直前には共有SRVヒープを設定します。
対象のスプライトを開くと、「画像」の欄で表示する画像を切り替えられます。「読み込み済み画像」はキャッシュ枚数であり、Spriteを複製しても増えません。「元画像サイズに合わせる」で画像の解像度を表示サイズへ反映します。smoke-testはパス違いでの重複読込防止、読込失敗時のキャッシュ不変、転送完了後のUploadHeap解放も確認します。

### アンカー・反転・画像の切り出し

SpriteのSetAnchorPoint/GetAnchorPointで基準点を指定します。(0,0)は左上、(0.5,0.5)は中央、(1,1)は右下です。SetFlipX/GetFlipX、SetFlipY/GetFlipYで左右・上下を反転します。反転・回転は基準点を中心に行うため、中央を固定したい場合はアンカーを(0.5,0.5)にします。SpriteBaseの両面描画設定を利用するので、反転しても表示されます。
SetTextureLeftTop/GetTextureLeftTopは元画像内の左上座標、SetTextureSize/GetTextureSizeは切り出す幅・高さで、どちらもピクセル単位です。TextureManagerのメタデータで割ってUVへ変換します。範囲は画像内、切り出しサイズは最低1ピクセルに制限します。表示サイズのSetSizeとは独立です。既存の詳細UV変形は、この切り出しUVへ追加で適用されます。
画像を指定したSprite初期化の最後にAdjustTextureSizeを呼び、切り出し範囲と表示サイズを元画像の全体に合わせます。アプリ側でSetSizeすれば任意の表示サイズにできます。画像切り替え時は切り出しだけを全体へ戻し、現在の表示サイズを保持します。
ImGuiでは「画像の基準点」「左右反転」「上下反転」「切り出し左上(px)」「切り出しサイズ(px)」を各Spriteごとに操作できます。「画像全体を使う」は範囲のみをリセットし、「切り出しサイズで表示」は表示サイズを切り出しサイズへ合わせます。複製時も反転・範囲を引き継ぎます。TextureManagerはGetTextureIndexByFilePath、番号指定のGetMetadata/GetSrvHandleGPUにも対応し、範囲外の番号はReleaseでも拒否します。

### 番号指定・画像未指定のSprite初期化

Sprite::Initializeはファイルパス指定に加え、Initialize(SpriteBase*, uint32_t textureIndex = UINT32_MAX)にも対応しています。番号はTextureManager::GetTextureIndexByFilePathで取得します。番号を省略したSpriteは画像なしで初期化され、Updateは可能ですがDrawはスキップされます。後からSetTextureまたはSetTextureIndexで画像を割り当てられ、SetTextureIndex(UINT32_MAX)で解除できます。通常の番号が範囲外ならエラーとし、設定済みの画像は保持します。
TextureManager::GetTextureBuffer(index)は管理中のID3D12Resourceへの非所有ポインタを返します。Spriteの初期サイズ、切り出し範囲、ピクセル→UVの計算はこのリソースのGetDesc().Width/Heightを使用します。UVの計算は、左=切り出しX/幅、右=(切り出しX+切り出し幅)/幅、上=切り出しY/高さ、下=(切り出しY+切り出し高さ)/高さです。TextureManagerの所有権は変えません。
ImGuiの画像選択に「画像なし」を追加しています。画像なしで生成・複製したSpriteにも位置やサイズを設定でき、後から画像を選ぶと描画されます。画像がない間は元画像の情報表示と切り出し操作を無効にします。smoke-testは番号初期化の画像サイズ一致、画像未指定からの設定・描画・解除、不正番号の拒否も確認します。

### Sprite更新と検索の最適化

Spriteは頂点・座標変換・マテリアルを別々のダーティフラグで管理します。同じ値のsetterや、クランプ後に同じ範囲となる指定ではフラグを立てません。Updateは未変更なら即座に戻り、位置と回転の変更では変換バッファだけ、サイズ・基準点・反転では頂点バッファだけ、色や切り出し・UV変形ではマテリアルだけを更新します。GetUVTransformはUpdate後の合成UV行列、IsDirtyは更新が必要かどうかを返します。
直交射影行列はSpriteBaseで共有します。SetScreenSizeで論理解像度を変更した場合だけ再計算し、リビジョン番号で全Spriteに変換行列の再更新を通知します。GPUのviewportやウィンドウ自体のサイズ変更とは別の設定です。画像の実サイズもテクスチャ変更時にGetDescから取得して保持します。
頂点のUVは0～1で固定し、ピクセル切り出しを表す行列と追加UV変形をSprite::UpdateMaterialで合成します。適用順は「固定UV → 切り出し → UV倍率・回転・移動」で、以前の表示と同等です。従来の頂点側での切り出しは廃止しています。
TextureManagerはテクスチャ番号と正規化パスをそれぞれハッシュ表で管理します。個別解放の前後で他のテクスチャ番号は有効で、解放した番号は失効します。同じファイルを再度読み込むと新しい番号が発行されます。smoke-testではパス違いの共有、読み込み失敗時の状態、GPU完了後のSRV再利用を確認します。

### 3Dオブジェクトとモデル

- Model：見た目を所有します。OBJ/MTLの読込、ModelData・VertexData・Material、頂点バッファとVBV、マテリアルの定数バッファ、テクスチャ番号、見た目のDrawをObject3DBaseから移しました。
- ModelBase：全Modelから借りるDirectXBase参照を保持します。Modelより長く保持し、Initialize後にModelへ渡します。
- Object3DBase：配置・変換行列・カメラ・ライトと共通のRootSignature/PSOを担当します。SetModelでModelを借り、Drawで配置・ライトのCBVを設定してModel::Drawへ委譲します。SetModel(nullptr)なら描画をスキップします。

初期化順はDirectXBase → TextureManager／ModelBase → Model → Object3DBaseです。使用例：

```cpp
ModelBase modelBase;
modelBase.Initialize(directXBase);
Model model;
model.Initialize(&modelBase, "Resources", "plane.obj");
Object3DBase object;
object.Initialize(directXBase);
object.SetModel(&model);
object.SetTranslate({ 0.0f, 1.0f, 0.0f });
```

同じModelを複数のObject3DBaseへSetModelでき、頂点・材質・画像を共有しながらTransformを個別に変更できます。SetScale/GetScale、SetRotate/GetRotate、SetTranslate/GetTranslateを用意しています。Modelの材質や画像を変更すると、そのModelを参照するすべての配置へ反映されます。mainでは1つの球Modelを2つのObject3DBaseへ割り当て、異なる位置に同時表示しています。

ViewCameraがワールド・ビュー・投影・ビュー投影行列を計算します。Object3DBaseはSetCameraでカメラを参照し、World・WVP・法線用逆転置行列を個別に保持します。カメラ未指定時はWVPにWorldを使います。描画順はDirectXBase::PreDraw → SRVInformationManager::PreDraw → Object3DBase::SetCommonRenderState → 各Object3DBase::Draw（Model::Drawを呼出）→ Particle → Spriteです。

GPU完了後にParticleSystemとObject3DBaseをFinalizeし、手続き生成Model → ModelManager → TextureManager → DirectXBaseの順に解放します。ModelManagerが管理するModelとModelBaseは内部で解放されます。SetModelは所有権を移さないため、参照中のModelを先に破棄しないでください。ParticleSystemは描画時にModelの頂点を借り、インスタンスのバッファと専用パイプラインを所有します。

MaltiCameraは複数のViewCameraを所有し、描画に使う1台を選びます。F2で標準・斜め・俯瞰を切り替えられます。「カメラ・照明」タブでカメラを開くと、設定を編集でき、「このカメラを使う」で表示にも反映できます。F1でデバッグカメラを切り替えます。デバッグカメラは回転を加えるたびに基底を正規直交化します。描画前に選択中のカメラを更新し、3DオブジェクトとParticleでビュー投影行列を共有します。

smoke-testでは同じModelの共有と配置の独立性、Transformのsetter/getter、ModelなしのUpdate/Draw、非均一スケールの法線変換、カメラ行列、読込失敗後の再初期化を検証し、3フレーム描画します。

### モデルマネージャー

ModelManagerはシングルトンで、ModelBaseと読み込んだOBJのModelを所有します。Initialize(directXBase)の前にTextureManagerを初期化してください。LoadModelで読み込み、FindModelで非所有ポインタを取得できます。読み込んだモデルはFinalizeまで保持し、追加読込で既存のポインタが無効になることはありません。

```cpp
auto* models = ModelManager::GetInstance();
models->Initialize(directXBase);
models->LoadModel("plane.obj");
models->LoadModel("terrain.obj");
object.SetModel("plane.obj"); // 読み込み済みのModelを割り当てる
object.SetModel("terrain.obj"); // 同じ配置で別の見た目に切り替える
```

ファイル名だけならResources内を探し、ディレクトリ付き・絶対パスなら指定された場所を使います。相対／絶対パス、./、区切り文字、Windowsの大小文字の表記違いは正規化して重複読込を防ぎます。FindModelは未登録ならnullptrを返し、パス指定のSetModelも未登録ならモデルの割当を解除します。SetModelは自動読込しないため、先にLoadModelを呼んでください。読込失敗時はキャッシュに登録しません。

「3D」タブで「モンスターボール 2」を開くと、「モデル」で球・plane・terrainを切り替えられます。手続き生成した球は従来のModelData初期化を使い、Managerが所有するModelBaseを借りています。smoke-testはキャッシュの重複防止、未登録検索、失敗時のキャッシュ不変性、モデルの差し替えと3フレーム描画を確認します。

終了時はGPU完了 → 全Objectと手続き生成Modelの解放 → ModelManager::Finalize → TextureManager::Finalize → SRVInformationManager::Finalize → DirectXBaseの終了の順です。Finalize後にGetInstanceを呼ぶと新しい未初期化インスタンスが生成されるため、終了処理では呼びません。

`ModelManager` と `TextureManager` は、それぞれのインスタンスを `std::unique_ptr` で所有します。`GetInstance()` は借用ポインタを返し、`Finalize()` の `reset()` でデストラクタが呼ばれます。生成にはクラス内だけで作れる `ConstructorKey` を渡す Passkey Idiom を使っています。
