# [맥/윈 한영전환] Mac/Win Hangul Switcher (`wmhangulkeyfix` v1.2.0)

<p align="center">
  <img src="icon.png" width="140" alt="Mac/Win Hangul Switcher Icon" />
</p>

> **"GitHub에는 뭐 천재들 많은데 나까지 서버 돌려서 지구온난화에 숟가락 얹을까?"** 싶어서 안 올렸는데...  
> 맥 사용자를 위한 **[맥/윈 한영전환 어플]**을 하나 만들었습니다.

---

## 🇰🇷 한국어 소개 (Korean)

### 한 줄 요약
Synergy나 크롬 리모트(Chrome Remote Desktop)로 맥에서 윈도우로 넘어가면, 그냥 하드웨어적으로 **맥 키보드**라고 인식을 하니까 윈도우 한글키가 안 먹힙니다.  
그래서 그냥 하드웨어 신호를 **"맥 키보드 아니다, 윈도우용 키보드다!"** 로 바꿔줍니다.  
**끝!**

### 주요 특징
- **맥 키보드를 윈도우 키보드처럼 인식**: 맥의 **오른쪽 Command** (또는 **오른쪽 Option**, **`Shift + Space`**)만 누르면 윈도우 표준 하드웨어 한/영 키(`E0 38`) 신호로 즉시 바꿔줍니다.
- **기존 단축키는 그대로**: 단독으로 톡 누를 때만 한/영이 바뀌고, `Win + E`, `Win + D`, `Alt + Tab`, `Alt + F4`처럼 다른 키와 같이 누르면 원래 윈도우 단축키로 그대로 동작합니다.
- **어디서나 동작**: **Synergy**, **크롬 리모트(Chrome Remote Desktop)**, 로컬 키보드, 최신 Windows 10/11 앱(Chrome, VS Code, 탐색기 등) 모두 호환됩니다.
- **초경량 순수 C 네이티브 앱**: 무거운 런타임 설치 없이 단일 `.exe` 파일 하나로 트레이에서 조용히 돌아갑니다.

### 사용 및 설치 방법

#### 방법 1. 압축 풀어서 바로 쓰기 (무설치 포터블)
1. 이 저장소 상단의 초록색 **`<> Code` → `Download ZIP`** 버튼을 눌러 압축을 아무 폴더에나 풉니다.
2. **`synergy_hangul.exe`** 를 더블클릭해 실행합니다.
3. 작업 표시줄 오른쪽 시스템 트레이에 **`한 ⇄ A`** 키캡 아이콘이 뜨면 준비 완료!
4. 이제 맥 키보드의 **오른쪽 Command** 키로 한글 ↔ 영문을 편하게 전환하세요.

#### 방법 2. 정식 Windows 어플리케이션으로 등록해서 쓰기 (권장)
1. 압축 푼 폴더에서 **`install_app.bat`** 을 더블클릭합니다. (또는 `synergy_hangul.exe --install` 실행)
2. 자동으로 다음 항목이 등록됩니다:
   - `%LOCALAPPDATA%\Programs\SynergyHangulFix` 정식 경로 설치
   - **Windows 시작 메뉴** (`Synergy Hangul Fix`) 등록
   - **Windows [설정 → 앱 → 설치된 앱]** 등록
   - **부팅 시 자동 실행** 등록
3. 나중에 지우고 싶을 때는 **`uninstall_app.bat`** 을 실행하거나, Windows **[설정 → 앱 → 설치된 앱]** 에서 바로 제거하면 깔끔하게 삭제됩니다.

### 출판사는 이런 것도 합니다 📚
출판사라고 책만 만드는 게 아니라 필요하면 직접 C로 유틸리티도 뚝딱 만듭니다.  
**책을 쓰고 싶은 분은 [argo9.com](https://argo9.com) 홈페이지에 오셔서 MCP 등록하시면 됩니다!**

> 기술적인 동작 원리와 개발 상세 내역은 [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) 에서 확인하실 수 있습니다.

---

## 🇺🇸 English Guide (영문 안내)

> *"There are already plenty of geniuses on GitHub—why add my own spoonful of carbon to global warming?"*  
> ...is why I didn't push this to GitHub, **but** I built a lightweight **[Mac/Win Hangul Switcher]** app for Mac users working on Windows.

### What It Does (Simply Put)
When you control a Windows PC from a Mac (via **Synergy** or **Chrome Remote Desktop**), Windows treats your input like a Mac keyboard—so the Windows Korean/English (`한/영`) key simply doesn't work.  
This app tells Windows at the hardware scan-code level: **"Nope, this isn't a Mac keyboard—it's a Windows Korean keyboard!"**  
**Done!**

### Key Features
- **Makes Your Mac Keyboard Feel Native on Windows**: Tap **Right Command** (or **Right Option** / **`Shift + Space`**) to emit a genuine Windows Korean hardware scan code (`E0 38`) for instant Korean ↔ English switching.
- **Preserves All Shortcuts**: Only a solo tap toggles Korean/English. Combos like `Win + E`, `Win + D`, `Alt + Tab`, and `Alt + F4` continue working normally.
- **Works Everywhere**: Fully compatible with **Synergy**, **Chrome Remote Desktop**, and all modern Windows 10/11 TSF apps (Chrome, Electron, VS Code, Explorer).
- **Tiny Pure-C Executable**: Single `.exe` (~180 KB), zero external runtimes, sits quietly in the Windows System Tray.

### How to Use & Install

#### Option 1. Unzip & Run (Portable Mode)
1. Click the green **`<> Code` → `Download ZIP`** button at the top of this repo and extract it to any folder.
2. Double-click **`synergy_hangul.exe`**.
3. Look for the **`한 ⇄ A`** keycap icon in your Windows System Tray—you're ready to go!

#### Option 2. Register as a Windows Application (Recommended)
1. Double-click **`install_app.bat`** (or run `synergy_hangul.exe --install`).
2. It automatically installs to `%LOCALAPPDATA%\Programs\SynergyHangulFix`, adds a **Start Menu** shortcut, registers under **Windows Settings → Installed Apps**, and enables **Auto-Start at login**.
3. To remove it anytime, run **`uninstall_app.bat`** or uninstall directly from **Windows Settings → Installed Apps**.

### Yes, a Publishing House Built This 📚
Publishers do things like this, too!  
**Want to write and publish a book? Visit [argo9.com](https://argo9.com) and register our MCP!**
