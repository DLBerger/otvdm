# winevdm / otvdm on 64-bit Windows

[最新リリースをダウンロード](https://github.com/DLBerger/otvdm/releases)

64-bit Windows 上で 16-bit Windows（Windows 1.x, 2.x, 3.0, 3.1 など）を動作させるエミュレータ

[winevdm](https://github.com/otya128/winevdm)（16-bit Windows エミュレータ）を 64-bit Windows 向けに移植・改変したバージョンです。

# 実行方法

+ `VCRUNTIME140.dll` が見つからないというエラーが出る場合は、[Microsoft Visual C++ 再頒布可能パッケージ (32-bit)](https://aka.ms/vs/17/release/vc_redist.x86.exe) をインストールしてください。
+ Win16 実行ファイルを `otvdm.exe`（コンソールあり）または `otvdmw.exe`（コンソールなし）にドラッグ＆ドロップしてください。

# インストール方法

## 方法 1: スタンドアロンインストーラー (`otvdm-setup`, 推奨)

+ 最新リリースから `otvdm-setup-v<version>.exe`（またはビルド出力の `otvdm-setup.exe`）をダウンロードして実行します。
+ ウィザードでは以下の操作を行えます：
  + **OTVDM のインストール／アップグレード**（デフォルトは `%ProgramFiles(x86)%\otvdm` または既存のインストール先）。
  + **既存の `otvdm.ini` 設定の変更**: 現在の `otvdm.ini` を読み込み、カテゴリ別の詳細エディタで編集してインストール先へ保存します（`otvdm.ini.bak` を自動バックアップ）。
  + **16-bit アプリケーションのインストールと操作記録（`.otvdm` 再生ファイル）**: `.exe` および `.iso`（マウント、コピー展開、非 2048 バイトセクタ ISO の一時／恒久 2048 バイト変換）に対応し、`controlId`・キャプション・`childIndex`・UI Automation を用いた解像度非依存の操作記録・再生、アプリフォルダー指定時の事前アプリ別 `otvdm.ini` 作成（`-ini=` / `OTVDM_INI`）、**16-bit インストーラー付き 32-bit アプリ**（`WINDIR=%SystemRoot%`・`INIDir=%SystemRoot%`・`EnableRegistryRedirection=0`）をサポートします。
  + **16-bit アプリケーションのアンインストール**、**`.otvdm` 再生ファイルの読み込み・実行**（`.otvdm` ファイル関連付け対応）、および **OTVDM のアンインストール**。
+ `TEST16.EXE`（動作確認）および `otvdm.ini` の `[WinDirPrograms]` セクション（リダイレクトされた `WINDIR` 上の未存在実行ファイルを `winhlp32.exe` やネイティブの `%SystemRoot%\notepad.exe` 等へフォールバック）を備えています。

## 方法 2: ポータブル ZIP / 手動 INF

+ 最新リリース（`otvdm-v<version>.zip`）をダウンロードして展開するか、ソースからビルドします。
+ Win16 バイナリを直接実行できるように Windows へ統合するには、次のいずれかを実行します：
  + **コンソールウィンドウなし（推奨）:** `"install (no console)"` ショートカットを実行するか、`installw.inf` を右クリックして **インストール** を選択します。
  + **コンソールウィンドウあり（ログ・デバッグ用）:** `"install"` ショートカットを実行するか、`install.inf` を右クリックして **インストール** を選択します。
+ これで Win16 バイナリを直接実行できるようになります。

Windows Update によってレジストリが初期化された場合は、再度インストーラーまたは INF のインストール手順を実行してください。

Windows 統合をアンインストールするには、Windows の **設定 → アプリ → インストールされているアプリ** から **OTVDM (16-bit Windows Emulator)** を削除するか、`otvdm-setup.exe /uninstall`（手動 INF の場合は `uninstall.reg`）を実行してください。

# 設定

[otvdm.ini](otvdm.ini) を参照してください。`WINDIR` と `INIDir` では `%SystemRoot%` などの環境変数展開および必要ディレクトリ（`SYSTEM`, `SYSTEM32`, `dummydll`, `WIN.INI`, `SYSTEM.INI`）の自動作成（アプリ別 `otvdm.ini` の `WINDIR=.\WINDOWS` は自動的に隠しフォルダー化、`.ini` ファイルをアプリフォルダーに残す場合は `INIDir=.`）、`Desktop` の実デスクトップへのリダイレクト、`[WinDirPrograms]` による実行ファイルリダイレクトに対応しています。

# コンパイル方法 (Visual Studio + CMake)

+ C++ デスクトップ開発ツールを含む Visual Studio 2022 または Visual Studio 2026 をインストールします。
+ [MSYS2](https://www.msys2.org/)（`winget install msys2.msys2`）をインストールし、MSYS2 シェルを開いて `binutils`（`as.exe`, `objcopy.exe`）、`bison`、`flex` をインストールします：
  ```sh
  pacman -Syu
  pacman -S --needed mingw-w64-ucrt-x86_64-binutils bison flex
  ```
+ `C:\msys64\ucrt64\bin` と `C:\msys64\usr\bin` を `PATH` に追加します。
+ リポジトリをクローンしてビルドします（`Win32` / 32-bit ターゲット）：
  ```sh
  git clone https://github.com/DLBerger/otvdm.git
  cd otvdm
  cmake -S . -B build -G "Visual Studio 18 2026" -A Win32
  cmake --build build --config Release --parallel
  ```
  （VS 2022 を使用する場合は `"Visual Studio 17 2022"` を指定してください。）`Release` ビルドでは `build/otvdm-v<version>.zip`（`portable_layout`）、`build/otvdm-setup-v<version>.exe`（`otvdm-setup`）、およびインストーラー単体テスト群も生成されます。

## オプションの VM バックエンド CMake オプション

オプションのハイパーバイザーバックエンド（HAXM, GVM, WHPX）は、元のビルド動作に合わせて**デフォルトで有効**になっています。必要なドライバーやヘッダーがない場合（MSYS2/MinGW 環境など）は、個別に無効化できます：

| オプション               | デフォルト | 説明                                                       |
|--------------------------|------------|------------------------------------------------------------|
| `-DENABLE_HAXMVM=ON`     | 有効       | HAXM (Intel Hardware Accelerated Execution Manager)        |
| `-DENABLE_GVM=ON`        | 有効       | GVM (Google Virtual Machine)                               |
| `-DENABLE_WHPXVM=ON`     | 有効       | Windows Hypervisor Platform (WHPX)                         |

その他のビルド構成：
```sh
# Debug
cmake -S . -B build-debug -G "Visual Studio 18 2026" -A Win32
cmake --build build-debug --config Debug --parallel

# RelWithDebInfo
cmake -S . -B build-relwithdebinfo -G "Visual Studio 18 2026" -A Win32
cmake --build build-relwithdebinfo --config RelWithDebInfo --parallel
```

# 仕組み

本プログラムは以下の要素で構成されています：

+ CPU エミュレータ
  + 64-bit Windows では LDT を変更できないため（`NtSetInformationProcess(,ProcessLdtInformation,,)` は常にエラーを返します）
+ Wine ベースの Win16 → Win32 変換コード：
  ```c
  BOOL16 WINAPI DestroyWindow16( HWND16 hwnd )
  {
      return DestroyWindow( WIN_Handle32(hwnd) );
  }
  ```
  16-bit から 32-bit へのリレールーチンは `convspec` によって自動生成されます：
  ```spec
  53  pascal -ret16 DestroyWindow(word) DestroyWindow16
  ```
+ Win16 向け DOS エミュレーション
+ 16-bit <=> ネイティブ HANDLE 変換
+ 互換性問題の修正

## install.inf

64-bit Windows が 16-bit 実行ファイルやインストーラーを検出すると、`NtVdm64` レジストリ機構を使って代替の 32/64-bit ホストを起動します。
`install.inf` は `otvdm.exe` を `NtVdm64` に登録し（診断出力用のコンソールウィンドウ付きで 16-bit プログラムを実行）、アンインストール用に Windows の **インストールされているアプリ** へ **OTVDM (16-bit Windows Emulator)** エントリを追加します。

## installw.inf

`installw.inf` は `install.inf` と同じ `NtVdm64` および Windows **インストールされているアプリ** への登録を行いますが、`otvdm.exe` の代わりに `otvdmw.exe` をマッピングします。これによりコンソールウィンドウを開かずに Win16 アプリケーションやインストーラーを実行できるため、通常のデスクトップ利用に推奨されます（`"install (no console)"` ショートカットと同じ動作です）。

`install.inf` または `installw.inf` のいずれかをアンインストールすると（**設定 → アプリ → インストールされているアプリ** または `DefaultUninstall`）、`NtVdm64` と `Uninstall` のレジストリキーが削除され、展開したフォルダーを手動で削除するかどうかを案内するメッセージが表示されます。

## WINDOWS ディレクトリのリダイレクト

一部の Win16 プログラムは `%WINDIR%\<filename>.ini` に設定を保存しようとします。

最近の Windows では `%WINDIR%` への書き込みが許可されていないため、リダイレクトを行います。

# winevdm
```bat
winevdm.exe [--app-name app.exe] command line
winevdm.exe CALC.EXE
```
DOS 実行ファイルを実行することも可能です（DOS エミュレータ的な動作）。
`VDMDOSVER` 環境変数を設定すると DOS のバージョンを指定できます。

DOS エミュレーションは不完全であるため、DOSBox または [MS-DOS Player](http://takeda-toshiya.my.coocan.jp/msdos/) の使用を推奨します。

# convspec
convert wine spec file
winebuild から必要な部分を取り出し VC++ で動かせるようにし、関数名の扱いなどを変え出力された assembly を VC++ で扱えるようにした
```bat
convspec .specfile modulename > asm
convspec .specfile -DEF > def

convspec commdlg.dll16.spec COMMDLG > commdlg.dll16.asm
convspec commdlg.dll16.spec -DEF > commdlg.def
as --32 -o commdlg.dll16.obj commdlg.dll16.asm
```
# gdi
GDI.EXE
# krnl386
KRNL386.EXE
# user
USER.EXE
# vm86
CPU emulator
# wine
libwine
# wow32
wow32.dll
