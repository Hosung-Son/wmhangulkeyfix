# 개발 문서 (Development & Architecture Guide) — `wmhangulkeyfix`

## 🇰🇷 한국어 기술 문서 (Korean)

### 1. 왜 맥에서 윈도우로 넘어가면 한/영 전환이 안 될까?
1. **하드웨어/레이아웃 인식 차이 (`kbd101a.dll`)**
   - 한국어 Windows 10/11의 기본 키보드 드라이버(`kbd101a.dll`, 한국어 101키 종류 1)는 물리적인 한/영 키를 **확장 하드웨어 스캔코드 `E0 38`** 로 인식합니다.
   - 반면 맥(macOS)에서 **Synergy**나 **Chrome Remote Desktop(크롬 리모트)** 를 통해 키를 누르면:
     - 맥의 `Caps Lock`은 macOS 시스템 입력기가 먼저 가로채 버리거나 단순 `VK_CAPITAL(0x14)`로 전달되어 대문자만 켜집니다.
     - 맥의 오른쪽 `Command`는 Synergy에서는 `VK_LWIN(0x5B)`, 크롬 리모트에서는 `VK_RWIN(0x5C)`으로 들어와 **Windows 시작 메뉴**만 열립니다.
     - 맥의 오른쪽 `Option`은 스캔코드 변환 없이 `VK_RMENU(0xA5)` 가상키로 주입되어 한/영 전환이 무시됩니다.
2. **최신 Windows 11 TSF(Text Services Framework) 환경의 함정**
   - 구형 `WM_IME_CONTROL`(`IMC_SETCONVERSIONMODE`) 메시지는 레거시 IMM32 상태 비트만 바꾸고 Chrome, Electron, VS Code 같은 최신 TSF 앱의 실제 입력 언어는 바꾸지 못하는 경우가 발생합니다.
   - 단순 `SendInput(VK_HANGUL, wScan=0)` 역시 `kbd101a.dll`에서 무시됩니다.

### 2. 어떻게 해결했나? ("맥 키보드 아니다, 윈도우용 키보드다!")
- **저수준 전역 키보드 훅 (`WH_KEYBOARD_LL`) + 자체 주입 식별 매직값 (`0x53594E48`)**
  - Synergy와 크롬 리모트가 주입하는 원격 키(`LLKHF_INJECTED`)를 가로채되, 본 프로그램이 직접 주입한 이벤트는 매직값으로 구분해 무한 루프를 방지합니다.
- **단독 탭(Tap) vs 단축키 조합(Combo) 상태 머신**
  - `VK_RWIN`(크롬 리모트 우측 Cmd), `VK_LWIN`(Synergy Cmd), `VK_RMENU`(우측 Option)가 눌렸을 때 즉시 시작 메뉴를 띄우지 않고 대기합니다.
  - 다른 키 없이 바로 떼면 **한/영 전환**을 실행하고, 누른 채로 다른 키(`E`, `D`, `R`, `Tab`, `F4` 등)를 누르면 즉시 원래 수식키 `DOWN` 신호를 복원해 **`Win+E`, `Win+D`, `Alt+Tab`, `Alt+F4` 단축키를 100% 보존**합니다.
- **실제 윈도우 한글 키보드 하드웨어 스캔코드(`E0 38`) 주입**
  - `SendInput`에 `KEYEVENTF_SCANCODE | KEYEVENTF_EXTENDEDKEY`와 `wScan = 0x38`을 담아 전송함으로써, Windows 커널과 TSF가 **실제 윈도우용 물리 키보드의 한/영 키를 누른 것과 100% 동일하게 처리**하도록 만들었습니다.
- **원격 세션 재접속 훅 자동 복구 (`WTSRegisterSessionNotification`)**
  - 크롬 리모트 재접속이나 화면 잠금 해제(`WM_WTSSESSION_CHANGE`) 시 자동으로 훅을 재설치해 끊김을 방지합니다.
- **(선택) macOS 보조 에이전트 (`mac/synergy_hangul_mac.c`)**
  - 맥이 한글 상태일 때 마우스가 윈도우로 넘어오면 UDP(`49223`) `FORCE_MAC_ENG` 신호를 보내 Carbon `TISSelectInputSource`로 맥을 즉시 영문(`ABC`)으로 전환합니다.

---

## 🇺🇸 English Architecture Summary

### 1. Root Cause
- Korean Windows 10/11 defaults to the **`kbd101a.dll`** (Korean 101-key Type 1) driver, which expects the physical Hangul toggle key as **extended hardware scan code `E0 38`**.
- Over **Synergy** or **Chrome Remote Desktop** from macOS:
  - `Caps Lock` is intercepted by macOS itself or sent as `VK_CAPITAL (0x14)`.
  - `Right Command` arrives as `VK_LWIN (0x5B)` (Synergy) or `VK_RWIN (0x5C)` (Chrome Remote Desktop), popping up the Windows Start Menu instead of toggling Korean.
  - `Right Option` arrives as virtual key `VK_RMENU (0xA5)` without hardware scan-code translation.
  - Legacy `WM_IME_CONTROL` (`IMC_SETCONVERSIONMODE`) only flips the shadow IMM32 bit and is ignored by modern Windows 11 TSF apps (Chrome, Electron, VS Code).

### 2. How `wmhangulkeyfix` Solves It
- **Global `WH_KEYBOARD_LL` Hook with Magic Tag (`0x53594E48`)**: Intercepts `LLKHF_INJECTED` events from Synergy / Chrome Remote Desktop while ignoring its own synthesized inputs.
- **Tap-vs-Combo Modifier State Machine**: Solo-tapping `VK_RWIN`, `VK_LWIN`, or `VK_RMENU` suppresses the Start Menu and triggers Hangul toggle; holding the modifier with another key (`Win+E`, `Win+D`, `Alt+Tab`, `Alt+F4`) replays the modifier press so all native shortcuts remain intact.
- **Hardware Scan-Code Synthesis (`E0 38`)**: Emits `wScan = 0x38` with `KEYEVENTF_SCANCODE | KEYEVENTF_EXTENDEDKEY`, making the Windows kernel and TSF treat the input identically to a native Windows Korean hardware keyboard.
- **Remote Session Resilience**: Subscribes to `WM_WTSSESSION_CHANGE` via `WTSRegisterSessionNotification` to automatically refresh input hooks across Chrome Remote Desktop reconnects and session unlocks.
