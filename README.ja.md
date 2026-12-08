# Godot Autopilot

[![ライセンス](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![最新リリース](https://img.shields.io/github/v/release/jesspig/Godot-Autopilot)](https://github.com/jesspig/Godot-Autopilot/releases)
[![ビルド](https://github.com/jesspig/Godot-Autopilot/actions/workflows/ci.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions)
[![リリースワークフロー](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml)
![Godot](https://img.shields.io/badge/Godot-4.7%2B-478CBF?logo=godotengine&logoColor=white)
![プラットフォーム](https://img.shields.io/badge/platform-Windows%7CLinux%7CmacOS-lightgrey)
[![CLI](https://img.shields.io/badge/CLI-gda-ネイティブ-blue)](docs/wiki/modules/cli.md)

> **AIエージェントがGodotゲームのビルド、プレイテスト、デバッグをエディターの内部から行います。**

[English](README.md) | [简体中文](README.zh-CN.md) | [繁體中文](README.zh-TW.md) | **日本語** | [한국어](README.ko.md)

> 本翻訳は英語版 [README.md](README.md) を正とします。

Godot Autopilot (GDA) は、Godot エディター内で動作する **GDExtension プラグイン**で、単一のローカル `gda` CLI を通じて実行中のプロジェクトを AI エージェントに公開します。エージェントは UI のクリックだけに頼らず、エンジンレベルで操作します。シーンとノード、プロパティ、スクリプト、リソース、物理、レンダリング、オーディオ、ナビゲーション、実行中のゲームが対象です。プロトコルやエンドポイントの設定は不要です。プラグインがプロジェクトをローカルに登録し、グラフィカルなエディターを開いている間、CLI がそれを検出します。ブリッジプロセスも HTTP サーバーもなく、エラーをチャット欄にコピー＆ペーストする必要もありません。

![デモ 001](assets/demo-001.gif)

## GDA を選ぶ理由

- **エンジンレベル制御。脆い UI 自動化に依存しません。** ネイティブ API でシーンとノードの編集、プロパティ変更、リソースとスクリプトの管理、エディター状態の検査を行います。
- **実行中のゲームをプレイテストしてデバッグ。** 入力送信、スクリーンショット、GDScript 評価、ゲームプロセスのログ読み取りが可能です。
- **クライアント設定はゼロ。** プラグインがプロジェクトをローカルに登録し、単一のローカル `gda` CLI が検出します。ポート、プロトコル、エンドポイント、サーバーの設定は不要です。
- **既定で安全。** ループバック/Unix ソケットのみ、インスタンスごとのトークン認証、高リスクツールの `--confirm`、ログのマスク、エクスポート中のガード。
- **エージェント向け。** `gda tool list` でツールを探し、エンジンドキュメントをオフライン検索し、`gda tool call` で呼び出します。結果は JSON エンベロープです。同梱のスキルブックがあり、Claude Code、Cursor、Codex、OpenCode、Copilot など CLI を実行できるエージェントに対応します。

## クイックスタート

**Godot 4.7+** とグラフィカルなエディターセッションが必要です。

1. **インストール** — Godot プロジェクトのルートでワンクリックスクリプトを実行するか、手動でのリリースインストールとソースビルドの手順については [INSTALL.md](INSTALL.md) に従ってください。
   - macOS/Linux:

     ```bash
     curl -fsSL https://raw.githubusercontent.com/jesspig/Godot-Autopilot/master/scripts/install.sh \
       | bash -s -- --project "$PWD" --skills
     ```

   - Windows PowerShell:

     ```powershell
     & ([scriptblock]::Create((irm https://raw.githubusercontent.com/jesspig/Godot-Autopilot/master/scripts/install.ps1))) `
       -Project (Get-Location).Path -Skills
     ```

   スクリプトは `gda` CLI をインストールし、`project.godot` を検出してプラグインをインストールし、必要に応じてスキルブックもインストールします。
2. **プロジェクトを開く** — グラフィカルなエディターセッションでは、プラグインがプロジェクトを登録し、ローカル IPC エンドポイント（Windows はループバック TCP、POSIX は Unix ソケット）を起動します。ヘッドレス／コマンドラインのエディターセッションではプロジェクトは公開されません。
3. **CLI で接続する** — `gda ping` と `gda status --format json` を実行して、プロジェクトが稼働中であることを確認します。ポートやクライアントの設定は不要で、すべてのコマンドは JSON エンベロープを出力します。[CLI リファレンス](docs/wiki/modules/cli.md)を参照してください。
4. **何かを作ってもらう** — 例：「走ってジャンプできるプレイヤーキャラクターを作って、プレイテストして、おかしいところを直して」。

## 安全上の注意

プラグインはループバックまたはローカルの Unix ソケットでのみ待ち受け、各接続はインスタンスごとのトークンで認証されます。ローカル以外のアドレスは拒否され、HTTP サービスはありません。高リスクツール（`destructive`、`process`、`code_execute`、`game_runtime`）には `--confirm` が必要で、グローバルな許可リストはありません。ログと trace は既定でマスクされ、エディターのエクスポート中はツール呼び出しが拒否されます。[セキュリティ契約](docs/wiki/security_contract.md)を参照してください。

## ドキュメント

- [INSTALL.md](INSTALL.md) — インストール、手動リリースインストール、ソースビルド。
- [docs/wiki/](docs/wiki/index.md) — アーキテクチャ、モジュール、テスト、規約。
- [CLI リファレンス](docs/wiki/modules/cli.md) — コマンド、エンベロープ、終了コード。
- [ツール面](docs/wiki/tool_surface_baseline.md) — ツール、エイリアス、schema。
- [スキル](docs/wiki/modules/skills.md) — 同梱スキルブックと `gda install skills`。

## 開発

プラグインは godot-cpp に対して CMake でビルドし、CLI は CMake でビルドする単一の C++17 バイナリです（`--target gda_cli`）。リポジトリの devtools でビルド、テスト、パッケージングを行います。[docs/wiki/build.md](docs/wiki/build.md) と [tests/README.md](tests/README.md) を参照してください。エージェント向けのリポジトリルールは [AGENTS.md](AGENTS.md) にあります。

## ライセンス

MIT
