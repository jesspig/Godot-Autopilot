# Godot Autopilot

[![라이선스](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![최신 릴리스](https://img.shields.io/github/v/release/jesspig/Godot-Autopilot)](https://github.com/jesspig/Godot-Autopilot/releases)
[![빌드](https://github.com/jesspig/Godot-Autopilot/actions/workflows/ci.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions)
[![릴리스 워크플로](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml)
![Godot](https://img.shields.io/badge/Godot-4.7%2B-478CBF?logo=godotengine&logoColor=white)
![플랫폼](https://img.shields.io/badge/platform-Windows%7CLinux%7CmacOS-lightgrey)
[![CLI](https://img.shields.io/badge/CLI-gda-네이티브-blue)](docs/wiki/modules/cli.md)

> **AI 에이전트가 에디터 안에서 Godot 게임을 빌드하고, 플레이테스트하고, 디버깅하게 하세요.**

[English](README.md) | [简体中文](README.zh-CN.md) | [繁體中文](README.zh-TW.md) | [日本語](README.ja.md) | **한국어**

> 이 번역은 영문 [README.md](README.md)를 기준으로 합니다.

Godot Autopilot(GDA)은 Godot 에디터 내부에서 실행되는 **GDExtension 플러그인**이며, 단일 로컬 `gda` CLI를 통해 실행 중인 프로젝트를 AI 에이전트에 노출합니다. 에이전트는 UI 클릭에만 의존하지 않고 엔진 수준에서 작업합니다. 씬과 노드, 속성, 스크립트, 리소스, 물리, 렌더링, 오디오, 내비게이션, 실행 중인 게임이 대상입니다. 프로토콜이나 엔드포인트를 설정할 필요가 없습니다. 플러그인이 프로젝트를 로컬에 등록하고, 그래픽 에디터를 열어 둔 동안 CLI가 이를 발견합니다. 브리지 프로세스도, HTTP 서버도 없으며 오류를 채팅창에 복사해 붙여넣을 필요도 없습니다.

![Demo 001](assets/demo-001.gif)

## GDA를 쓰는 이유

- **엔진 수준 제어. 취약한 UI 자동화에 의존하지 않습니다.** 네이티브 API로 씬과 노드 편집, 속성 변경, 리소스와 스크립트 관리, 에디터 상태 점검을 수행합니다.
- **실행 중인 게임을 플레이테스트하고 디버그.** 입력 전송, 스크린샷, GDScript 평가, 게임 프로세스 로그 읽기가 가능합니다.
- **클라이언트 설정 제로.** 플러그인이 프로젝트를 로컬에 등록하고 단일 로컬 `gda` CLI가 발견합니다. 포트, 프로토콜, 엔드포인트, 서버를 설정할 필요가 없습니다.
- **기본이 안전.** 루프백/Unix 소켓 전용, 인스턴스별 토큰 인증, 고위험 도구 `--confirm`, 로그 마스킹, 내보내기 중 가드.
- **에이전트 중심.** `gda tool list`로 도구를 찾고, 엔진 문서를 오프라인 조회하고, `gda tool call`로 호출하며 결과는 JSON 봉투입니다. 내장 스킬북이 있으며 Claude Code, Cursor, Codex, OpenCode, Copilot 등 CLI를 실행할 수 있는 에이전트를 지원합니다.

## 빠른 시작

**Godot 4.7+**와 그래픽 에디터 세션이 필요합니다.

1. **설치** — Godot 프로젝트 루트에서 원클릭 스크립트를 실행하거나, 수동 릴리스 설치 및 소스 빌드 경로는 [INSTALL.md](INSTALL.md)를 따르세요.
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

   스크립트는 `gda` CLI를 설치하고, `project.godot`을 감지하고, 플러그인을 설치하며, 선택적으로 스킬북을 설치합니다.
2. **프로젝트 열기** — 그래픽 에디터 세션에서는 플러그인이 프로젝트를 등록하고 로컬 IPC 엔드포인트(Windows는 루프백 TCP, POSIX는 Unix 소켓)를 시작합니다. 헤드리스/커맨드라인 에디터 세션에서는 프로젝트가 노출되지 않습니다.
3. **CLI로 연결** — `gda ping`과 `gda status --format json`을 실행해 프로젝트가 활성 상태인지 확인하세요. 포트나 클라이언트 설정은 필요하지 않으며, 모든 명령은 JSON 봉투를 출력합니다. [CLI 레퍼런스](docs/wiki/modules/cli.md)를 참고하세요.
4. **요청하기** — 예: “달리고 점프할 수 있는 플레이어 캐릭터를 만들고, 플레이테스트한 뒤 이상해 보이는 부분을 고쳐 줘.”

## 안전 참고 사항

플러그인은 루프백 또는 로컬 Unix 소켓에서만 수신하며, 각 연결은 인스턴스별 토큰으로 인증됩니다. 로컬이 아닌 주소는 거부되고 HTTP 서비스는 없습니다. 고위험 도구(`destructive`, `process`, `code_execute`, `game_runtime`)는 `--confirm`이 필요하며 전역 허용 목록은 없습니다. 로그와 trace는 기본적으로 마스킹되고, 에디터 내보내기 중에는 도구 호출이 거부됩니다. [보안 계약](docs/wiki/security_contract.md)을 참고하세요.

## 문서

- [INSTALL.md](INSTALL.md) — 설치, 수동 릴리스 설치, 소스 빌드.
- [docs/wiki/](docs/wiki/index.md) — 아키텍처, 모듈, 테스트, 규칙.
- [CLI 레퍼런스](docs/wiki/modules/cli.md) — 명령, 봉투, 종료 코드.
- [도구 면](docs/wiki/tool_surface_baseline.md) — 도구, 별칭, schema.
- [스킬](docs/wiki/modules/skills.md) — 내장 스킬북과 `gda install skills`.

## 개발

플러그인은 godot-cpp를 대상으로 CMake로 빌드하고, CLI는 CMake로 빌드하는 단일 C++17 바이너리입니다(`--target gda_cli`). 저장소 devtools로 빌드, 테스트, 패키징을 수행합니다. [docs/wiki/build.md](docs/wiki/build.md)와 [tests/README.md](tests/README.md)를 참고하세요. 에이전트용 저장소 규칙은 [AGENTS.md](AGENTS.md)에 있습니다.

## 라이선스

MIT
