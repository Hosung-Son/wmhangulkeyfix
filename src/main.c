/*
 * Synergy & Chrome Remote Hangul Fix (Windows C / Win32)
 * Version 1.2.0
 *
 * macOS에서 Synergy 또는 Chrome Remote Desktop(크롬 원격 데스크톱)으로
 * Windows에 접속했을 때 키 매핑 차이로 한/영 전환이 먹히지 않는 문제를 해결하는
 * 정식 Windows 백그라운드 어플리케이션입니다.
 *
 * 주요 기능:
 *  - Synergy & Chrome Remote Desktop 완벽 호환:
 *      * 오른쪽 Command (CRD: VK_RWIN 0x5C / Synergy: VK_LWIN 0x5B) 단독 탭 -> 한/영 전환
 *      * 오른쪽 Option/Alt (VK_RMENU 0xA5) 단독 탭 -> 한/영 전환
 *      * 다른 키와 조합(Win+E, Win+D, Alt+F4 등) 시에는 원래 단축키 그대로 동작!
 *      * 크롬 리모트가 보내는 불완전한 VK_HANGUL(0x15) 신호도 kbd101a.dll 하드웨어 스캔코드(E0 38)로 자동 보정
 *      * 보조 단축키 Shift+Space / Ctrl+Space / Caps Lock 지원
 *  - 원격 세션 연결/해제/잠금 해제(WM_WTSSESSION_CHANGE, WM_DISPLAYCHANGE) 시 키보드 훅 자동 복구
 *  - Windows 진입 시 macOS 입력 소스를 영문(ABC)으로 자동 전환하는 UDP 신호 전송 (포트 49223)
 *  - 정식 Windows 앱 설치/제거 내장 (--install / --uninstall):
 *      * %LOCALAPPDATA%\Programs\SynergyHangulFix 설치
 *      * 시작 메뉴 바로가기(.lnk), Windows [설치된 앱] 등록, 부팅 시 자동 실행 등록
 */

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wtsapi32.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <shobjidl.h>
#include <shlguid.h>
#include <imm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <wchar.h>
#include <share.h>
#include "resource.h"

/* -------------------------------------------------------------------------- */
/* 상수 및 메시지 정의                                                         */
/* -------------------------------------------------------------------------- */

#define APP_NAME              L"Synergy Hangul Fix"
#define APP_DISPLAY_NAME      L"Synergy Hangul Fix (Synergy & Chrome Remote 한영 전환)"
#define APP_VERSION           L"1.2.0"
#define APP_PUBLISHER         L"SynergyHangulFix"
#define APP_CLASS_NAME        L"SynergyHangulFixHiddenWnd"
#define APP_MUTEX_NAME        L"Local\\SynergyHangulFix_SingleInstance_Mutex"
#define INSTALL_SUBDIR        L"Programs\\SynergyHangulFix"
#define EXE_FILE_NAME         L"synergy_hangul.exe"
#define CONFIG_FILE_NAME      L"synergy_hangul.ini"
#define SHORTCUT_REL_PATH     L"Microsoft\\Windows\\Start Menu\\Programs\\Synergy Hangul Fix.lnk"

#define RUN_REG_SUBKEY        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_REG_VALUE_NAME    L"SynergyHangulFix"
#define UNINSTALL_REG_SUBKEY  L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SynergyHangulFix"

#define DEFAULT_UDP_PORT      49222
#define DEFAULT_MAC_UDP_PORT  49223

/* 자체 SendInput 이벤트 식별용 매직값 ("SYNH") */
#define SYNERGY_HANGUL_MAGIC  ((ULONG_PTR)0x53594E48UL)

/* 사용자 정의 윈도우 메시지 */
#define WM_APP_TRAY           (WM_APP + 1)
#define WM_APP_TOGGLE_IME     (WM_APP + 2)
#define WM_APP_SET_IME        (WM_APP + 3) /* wParam: 0=ENG, 1=KOR, 2=TOGGLE */
#define WM_APP_NOTIFY_MAC_ENG (WM_APP + 4)

#define IME_TARGET_ENG        0
#define IME_TARGET_KOR        1
#define IME_TARGET_TOGGLE     2

/* 트레이 메뉴 커맨드 ID */
#define ID_TRAY_ICON          1001
#define IDM_ENABLED           2001
#define IDM_TRIG_CAPSLOCK     2002
#define IDM_TRIG_RALT         2003
#define IDM_TRIG_CTRL_SPACE   2004
#define IDM_TRIG_SHIFT_SPACE  2005
#define IDM_ONLY_INJECTED     2006
#define IDM_METHOD_SENDINPUT  2007
#define IDM_METHOD_IMM        2008
#define IDM_DEBUG_CONSOLE     2009
#define IDM_RELOAD_CONFIG     2010
#define IDM_AUTOSTART         2011
#define IDM_RESET_CAPSLOCK    2012
#define IDM_UDP_ENABLED       2013
#define IDM_TRIG_RWIN         2014
#define IDM_TRIG_LWIN_TAP     2015
#define IDM_NOTIFY_MAC_ENG    2016
#define IDM_REINSTALL_HOOKS   2017
#define IDM_INSTALL_APP       2018
#define IDM_EXIT              2099

/* IME 전환 방식 */
#define IME_METHOD_SENDINPUT  0  /* 한/영 하드웨어 스캔코드 E0 38 전송 (권장) */
#define IME_METHOD_IMM        1  /* WM_IME_CONTROL(IMC_SETCONVERSIONMODE) 직접 전환 */

#ifndef IMC_GETCONVERSIONMODE
#define IMC_GETCONVERSIONMODE 0x0001
#endif
#ifndef IMC_SETCONVERSIONMODE
#define IMC_SETCONVERSIONMODE 0x0002
#endif

/* -------------------------------------------------------------------------- */
/* 설정 구조체 및 전역 상태                                                    */
/* -------------------------------------------------------------------------- */

typedef struct {
    BOOL enabled;
    BOOL triggerLeftWinTap;    /* Synergy: 맥 좌/우 Cmd -> VK_LWIN 단독 탭 */
    BOOL triggerRightWin;      /* Chrome Remote Desktop: 맥 우측 Cmd -> VK_RWIN 단독 탭 */
    BOOL triggerRightAlt;      /* Chrome Remote / 로컬: 우측 Option/Alt -> VK_RMENU 단독 탭 */
    BOOL normalizeVkHangul;    /* Chrome Remote가 보내는 불완전한 VK_HANGUL(0x15) 스캔코드 보정 */
    BOOL triggerCapsLock;
    BOOL triggerCtrlSpace;
    BOOL triggerShiftSpace;
    BOOL shiftCapsLockRealCaps;
    BOOL onlyInjected;
    int  imeMethod;
    UINT customTriggerVK;
    BOOL udpEnabled;
    int  udpPort;
    BOOL notifyMacEnglish;
    char macHost[64];
    int  macPort;
    BOOL debugConsole;
} AppConfig;

static AppConfig        g_cfg = {
    .enabled               = TRUE,
    .triggerLeftWinTap     = TRUE,
    .triggerRightWin       = TRUE,
    .triggerRightAlt       = TRUE,
    .normalizeVkHangul     = TRUE,
    .triggerCapsLock       = FALSE,
    .triggerCtrlSpace      = FALSE,
    .triggerShiftSpace     = TRUE,
    .shiftCapsLockRealCaps = TRUE,
    .onlyInjected          = FALSE,
    .imeMethod             = IME_METHOD_SENDINPUT,
    .customTriggerVK       = 0,
    .udpEnabled            = TRUE,
    .udpPort               = DEFAULT_UDP_PORT,
    .notifyMacEnglish      = TRUE,
    .macHost               = "255.255.255.255",
    .macPort               = DEFAULT_MAC_UDP_PORT,
    .debugConsole          = FALSE
};

/* 단독 탭 vs 단축키 조합 구분 상태 머신 */
typedef struct {
    BOOL pending;
    BOOL passedThrough;
} ModifierTapState;

static HINSTANCE        g_hInst            = NULL;
static HWND             g_hWnd             = NULL;
static HHOOK            g_hKbdHook         = NULL;
static HHOOK            g_hMouseHook       = NULL;
static NOTIFYICONDATAW  g_nid              = {0};
static UINT             g_uTaskbarCreated  = 0;
static BOOL             g_consoleAllocated = FALSE;
static WCHAR            g_exePath[MAX_PATH]    = {0};
static WCHAR            g_configPath[MAX_PATH] = {0};
static WCHAR            g_logPath[MAX_PATH]    = {0};
static FILE            *g_logFile              = NULL;

/* UDP 수신/송신 상태 */
static HANDLE           g_hUdpThread           = NULL;
static volatile LONG    g_udpRunning           = 0;
static SOCKET           g_udpSock              = INVALID_SOCKET;
static SOCKET           g_udpSendSock          = INVALID_SOCKET;
static ULONGLONG        g_lastSynergyMouseTick = 0;
static ULONGLONG        g_lastMacNotifyTick    = 0;

/* 키 상태 추적 */
static ULONGLONG        g_lastCapsDownTick     = 0;
static ULONGLONG        g_lastCapsToggleTick   = 0;
static ModifierTapState g_lwinTap              = {0};
static ModifierTapState g_rwinTap              = {0};
static ModifierTapState g_raltTap              = {0};
static BOOL             g_vkHangulSwallowed    = FALSE;
static BOOL             g_spaceSwallowedDown   = FALSE;
static BOOL             g_customSwallowedDown  = FALSE;

/* -------------------------------------------------------------------------- */
/* 디버그 콘솔 및 로깅                                                         */
/* -------------------------------------------------------------------------- */

static void DebugLog(const char *fmt, ...) {
    if (!g_consoleAllocated && !g_logFile) {
        return;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);

    char msgBuf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msgBuf, sizeof(msgBuf), fmt, ap);
    va_end(ap);

    if (g_consoleAllocated) {
        printf("[%02u:%02u:%02u.%03u] %s\n",
               st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msgBuf);
        fflush(stdout);
    }
    if (g_logFile) {
        fprintf(g_logFile, "[%02u:%02u:%02u.%03u] %s\n",
                st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msgBuf);
        fflush(g_logFile);
    }
}

static void SetDebugConsole(BOOL enable) {
    if (enable && !g_consoleAllocated) {
        if (!g_logFile && g_logPath[0] != L'\0') {
            g_logFile = _wfsopen(g_logPath, L"w", _SH_DENYNO);
        }
        if (AllocConsole()) {
            FILE *fpOut = NULL;
            FILE *fpErr = NULL;
            freopen_s(&fpOut, "CONOUT$", "w", stdout);
            freopen_s(&fpErr, "CONOUT$", "w", stderr);
            SetConsoleOutputCP(CP_UTF8);
            SetConsoleTitleW(L"Synergy & Chrome Remote Hangul Fix - Debug Monitor");
            g_consoleAllocated = TRUE;
            g_cfg.debugConsole = TRUE;

            HWND hCon = GetConsoleWindow();
            if (hCon) {
                HMENU hSysMenu = GetSystemMenu(hCon, FALSE);
                if (hSysMenu) {
                    EnableMenuItem(hSysMenu, SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
                }
            }

            DebugLog("=== Synergy & Chrome Remote Hangul Fix v1.2.0 Debug Monitor ===");
            DebugLog("Config: LWinTap=%d, RWinTap=%d, RAltTap=%d, NormHangul=%d, Shift+Space=%d, CapsLock=%d",
                     g_cfg.triggerLeftWinTap, g_cfg.triggerRightWin, g_cfg.triggerRightAlt,
                     g_cfg.normalizeVkHangul, g_cfg.triggerShiftSpace, g_cfg.triggerCapsLock);
            DebugLog("UDP Sync Receiver: %s (port=%d) | Mac Notify: %s (%s:%d)",
                     g_cfg.udpEnabled ? "ENABLED" : "DISABLED", g_cfg.udpPort,
                     g_cfg.notifyMacEnglish ? "ENABLED" : "DISABLED", g_cfg.macHost, g_cfg.macPort);
        }
    } else if (!enable && g_consoleAllocated) {
        g_consoleAllocated = FALSE;
        g_cfg.debugConsole = FALSE;
        if (g_logFile) {
            fclose(g_logFile);
            g_logFile = NULL;
        }
        FreeConsole();
    }
}

static const char *VkName(DWORD vk) {
    switch (vk) {
        case VK_CAPITAL:  return "VK_CAPITAL (CapsLock)";
        case VK_HANGUL:   return "VK_HANGUL (0x15)";
        case VK_HANJA:    return "VK_HANJA (0x19)";
        case VK_RMENU:    return "VK_RMENU (RightAlt/Option)";
        case VK_LMENU:    return "VK_LMENU (LeftAlt/Option)";
        case VK_RWIN:     return "VK_RWIN (RightWin/Cmd)";
        case VK_LWIN:     return "VK_LWIN (LeftWin/Cmd)";
        case VK_SPACE:    return "VK_SPACE";
        case VK_LCONTROL: return "VK_LCONTROL";
        case VK_RCONTROL: return "VK_RCONTROL";
        case VK_LSHIFT:   return "VK_LSHIFT";
        case VK_RSHIFT:   return "VK_RSHIFT";
        default:          return "";
    }
}

/* -------------------------------------------------------------------------- */
/* 경로 및 INI 설정 관리                                                       */
/* -------------------------------------------------------------------------- */

static void InitPaths(void) {
    DWORD len = GetModuleFileNameW(NULL, g_exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        wcscpy_s(g_configPath, MAX_PATH, CONFIG_FILE_NAME);
        wcscpy_s(g_logPath, MAX_PATH, L"debug.log");
        return;
    }

    wcscpy_s(g_configPath, MAX_PATH, g_exePath);
    WCHAR *lastSlash = wcsrchr(g_configPath, L'\\');
    if (lastSlash) {
        *(lastSlash + 1) = L'\0';
        wcscpy_s(g_logPath, MAX_PATH, g_configPath);
        wcscat_s(g_configPath, MAX_PATH, CONFIG_FILE_NAME);
        wcscat_s(g_logPath, MAX_PATH, L"debug.log");
    } else {
        wcscpy_s(g_configPath, MAX_PATH, CONFIG_FILE_NAME);
        wcscpy_s(g_logPath, MAX_PATH, L"debug.log");
    }
}

static void SaveConfig(void) {
    WCHAR buf[32];

    WritePrivateProfileStringW(L"General", L"Enabled",
                               g_cfg.enabled ? L"1" : L"0", g_configPath);
    WritePrivateProfileStringW(L"General", L"OnlyInjected",
                               g_cfg.onlyInjected ? L"1" : L"0", g_configPath);
    swprintf_s(buf, 32, L"%d", g_cfg.imeMethod);
    WritePrivateProfileStringW(L"General", L"ImeMethod", buf, g_configPath);

    WritePrivateProfileStringW(L"Triggers", L"LeftWinTap",
                               g_cfg.triggerLeftWinTap ? L"1" : L"0", g_configPath);
    WritePrivateProfileStringW(L"Triggers", L"RightWin",
                               g_cfg.triggerRightWin ? L"1" : L"0", g_configPath);
    WritePrivateProfileStringW(L"Triggers", L"RightAlt",
                               g_cfg.triggerRightAlt ? L"1" : L"0", g_configPath);
    WritePrivateProfileStringW(L"Triggers", L"NormalizeVkHangul",
                               g_cfg.normalizeVkHangul ? L"1" : L"0", g_configPath);
    WritePrivateProfileStringW(L"Triggers", L"CapsLock",
                               g_cfg.triggerCapsLock ? L"1" : L"0", g_configPath);
    WritePrivateProfileStringW(L"Triggers", L"CtrlSpace",
                               g_cfg.triggerCtrlSpace ? L"1" : L"0", g_configPath);
    WritePrivateProfileStringW(L"Triggers", L"ShiftSpace",
                               g_cfg.triggerShiftSpace ? L"1" : L"0", g_configPath);
    WritePrivateProfileStringW(L"Triggers", L"ShiftCapsLockRealCaps",
                               g_cfg.shiftCapsLockRealCaps ? L"1" : L"0", g_configPath);

    swprintf_s(buf, 32, L"0x%02X", g_cfg.customTriggerVK);
    WritePrivateProfileStringW(L"Triggers", L"CustomTriggerVK", buf, g_configPath);

    WritePrivateProfileStringW(L"Network", L"UdpEnabled",
                               g_cfg.udpEnabled ? L"1" : L"0", g_configPath);
    swprintf_s(buf, 32, L"%d", g_cfg.udpPort);
    WritePrivateProfileStringW(L"Network", L"UdpPort", buf, g_configPath);

    WritePrivateProfileStringW(L"MacSync", L"NotifyMacEnglish",
                               g_cfg.notifyMacEnglish ? L"1" : L"0", g_configPath);
    WCHAR hostW[64] = {0};
    MultiByteToWideChar(CP_UTF8, 0, g_cfg.macHost, -1, hostW, 64);
    WritePrivateProfileStringW(L"MacSync", L"MacHost", hostW, g_configPath);
    swprintf_s(buf, 32, L"%d", g_cfg.macPort);
    WritePrivateProfileStringW(L"MacSync", L"MacPort", buf, g_configPath);
}

static void LoadConfig(void) {
    DWORD attr = GetFileAttributesW(g_configPath);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        SaveConfig();
        return;
    }

    g_cfg.enabled               = GetPrivateProfileIntW(L"General", L"Enabled", 1, g_configPath) != 0;
    g_cfg.onlyInjected          = GetPrivateProfileIntW(L"General", L"OnlyInjected", 0, g_configPath) != 0;
    g_cfg.imeMethod             = GetPrivateProfileIntW(L"General", L"ImeMethod", IME_METHOD_SENDINPUT, g_configPath);
    if (g_cfg.imeMethod != IME_METHOD_SENDINPUT && g_cfg.imeMethod != IME_METHOD_IMM) {
        g_cfg.imeMethod = IME_METHOD_SENDINPUT;
    }

    g_cfg.triggerLeftWinTap     = GetPrivateProfileIntW(L"Triggers", L"LeftWinTap", 1, g_configPath) != 0;
    g_cfg.triggerRightWin       = GetPrivateProfileIntW(L"Triggers", L"RightWin", 1, g_configPath) != 0;
    g_cfg.triggerRightAlt       = GetPrivateProfileIntW(L"Triggers", L"RightAlt", 1, g_configPath) != 0;
    g_cfg.normalizeVkHangul     = GetPrivateProfileIntW(L"Triggers", L"NormalizeVkHangul", 1, g_configPath) != 0;
    g_cfg.triggerCapsLock       = GetPrivateProfileIntW(L"Triggers", L"CapsLock", 0, g_configPath) != 0;
    g_cfg.triggerCtrlSpace      = GetPrivateProfileIntW(L"Triggers", L"CtrlSpace", 0, g_configPath) != 0;
    g_cfg.triggerShiftSpace     = GetPrivateProfileIntW(L"Triggers", L"ShiftSpace", 1, g_configPath) != 0;
    g_cfg.shiftCapsLockRealCaps = GetPrivateProfileIntW(L"Triggers", L"ShiftCapsLockRealCaps", 1, g_configPath) != 0;

    WCHAR customBuf[32] = {0};
    GetPrivateProfileStringW(L"Triggers", L"CustomTriggerVK", L"0x00", customBuf, 32, g_configPath);
    g_cfg.customTriggerVK = (UINT)wcstoul(customBuf, NULL, 0);

    g_cfg.udpEnabled            = GetPrivateProfileIntW(L"Network", L"UdpEnabled", 1, g_configPath) != 0;
    g_cfg.udpPort               = GetPrivateProfileIntW(L"Network", L"UdpPort", DEFAULT_UDP_PORT, g_configPath);
    if (g_cfg.udpPort <= 0 || g_cfg.udpPort > 65535) {
        g_cfg.udpPort = DEFAULT_UDP_PORT;
    }

    g_cfg.notifyMacEnglish      = GetPrivateProfileIntW(L"MacSync", L"NotifyMacEnglish", 1, g_configPath) != 0;
    WCHAR hostW[64] = {0};
    GetPrivateProfileStringW(L"MacSync", L"MacHost", L"255.255.255.255", hostW, 64, g_configPath);
    WideCharToMultiByte(CP_UTF8, 0, hostW, -1, g_cfg.macHost, sizeof(g_cfg.macHost), NULL, NULL);
    g_cfg.macPort               = GetPrivateProfileIntW(L"MacSync", L"MacPort", DEFAULT_MAC_UDP_PORT, g_configPath);
    if (g_cfg.macPort <= 0 || g_cfg.macPort > 65535) {
        g_cfg.macPort = DEFAULT_MAC_UDP_PORT;
    }
}

/* -------------------------------------------------------------------------- */
/* Windows 시작 프로그램 및 정식 어플리케이션 설치/제거 관리                   */
/* -------------------------------------------------------------------------- */

static BOOL GetInstallPaths(WCHAR *outDir, WCHAR *outExe, WCHAR *outIni, WCHAR *outShortcut) {
    WCHAR localAppData[MAX_PATH] = {0};
    WCHAR appData[MAX_PATH]      = {0};

    if (FAILED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localAppData))) {
        return FALSE;
    }
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appData))) {
        return FALSE;
    }

    if (outDir) {
        swprintf_s(outDir, MAX_PATH, L"%s\\%s", localAppData, INSTALL_SUBDIR);
    }
    if (outExe) {
        swprintf_s(outExe, MAX_PATH, L"%s\\%s\\%s", localAppData, INSTALL_SUBDIR, EXE_FILE_NAME);
    }
    if (outIni) {
        swprintf_s(outIni, MAX_PATH, L"%s\\%s\\%s", localAppData, INSTALL_SUBDIR, CONFIG_FILE_NAME);
    }
    if (outShortcut) {
        swprintf_s(outShortcut, MAX_PATH, L"%s\\%s", appData, SHORTCUT_REL_PATH);
    }
    return TRUE;
}

static BOOL IsRunningFromInstalledLocation(void) {
    WCHAR instExe[MAX_PATH] = {0};
    if (!GetInstallPaths(NULL, instExe, NULL, NULL)) {
        return FALSE;
    }
    return (_wcsicmp(g_exePath, instExe) == 0);
}

static BOOL IsAutoStartEnabled(void) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_REG_SUBKEY, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return FALSE;
    }
    DWORD type = 0;
    DWORD size = 0;
    LONG res = RegQueryValueExW(hKey, RUN_REG_VALUE_NAME, NULL, &type, NULL, &size);
    RegCloseKey(hKey);
    return (res == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ));
}

static void SetAutoStartForPath(BOOL enable, const WCHAR *targetExePath) {
    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_REG_SUBKEY, 0, KEY_WRITE, &hKey) != ERROR_SUCCESS) {
        return;
    }
    if (enable && targetExePath) {
        WCHAR cmd[MAX_PATH + 4];
        swprintf_s(cmd, MAX_PATH + 4, L"\"%s\"", targetExePath);
        RegSetValueExW(hKey, RUN_REG_VALUE_NAME, 0, REG_SZ,
                       (const BYTE *)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(WCHAR)));
    } else {
        RegDeleteValueW(hKey, RUN_REG_VALUE_NAME);
    }
    RegCloseKey(hKey);
}

static BOOL CreateStartMenuShortcut(const WCHAR *targetExe, const WCHAR *workDir, const WCHAR *lnkPath) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BOOL needUninit = SUCCEEDED(hr);

    IShellLinkW *pLink = NULL;
    hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IShellLinkW, (void **)&pLink);
    if (FAILED(hr) || !pLink) {
        if (needUninit) CoUninitialize();
        return FALSE;
    }

    IShellLinkW_SetPath(pLink, targetExe);
    IShellLinkW_SetWorkingDirectory(pLink, workDir);
    IShellLinkW_SetIconLocation(pLink, targetExe, 0);
    IShellLinkW_SetDescription(pLink, APP_DISPLAY_NAME);

    IPersistFile *pFile = NULL;
    hr = IShellLinkW_QueryInterface(pLink, &IID_IPersistFile, (void **)&pFile);
    if (SUCCEEDED(hr) && pFile) {
        hr = IPersistFile_Save(pFile, lnkPath, TRUE);
        IPersistFile_Release(pFile);
    }
    IShellLinkW_Release(pLink);

    if (needUninit) CoUninitialize();
    return SUCCEEDED(hr);
}

static void WriteRegSz(HKEY hKey, const WCHAR *name, const WCHAR *val) {
    RegSetValueExW(hKey, name, 0, REG_SZ,
                   (const BYTE *)val, (DWORD)((wcslen(val) + 1) * sizeof(WCHAR)));
}

static void WriteRegDword(HKEY hKey, const WCHAR *name, DWORD val) {
    RegSetValueExW(hKey, name, 0, REG_DWORD, (const BYTE *)&val, sizeof(DWORD));
}

static void RegisterUninstallEntry(const WCHAR *instDir, const WCHAR *instExe) {
    HKEY hKey = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, UNINSTALL_REG_SUBKEY, 0, NULL,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) != ERROR_SUCCESS) {
        return;
    }

    WCHAR iconPath[MAX_PATH + 8];
    WCHAR uninstallCmd[MAX_PATH + 32];
    swprintf_s(iconPath, MAX_PATH + 8, L"%s,0", instExe);
    swprintf_s(uninstallCmd, MAX_PATH + 32, L"\"%s\" --uninstall", instExe);

    WriteRegSz(hKey, L"DisplayName", APP_DISPLAY_NAME);
    WriteRegSz(hKey, L"DisplayIcon", iconPath);
    WriteRegSz(hKey, L"DisplayVersion", APP_VERSION);
    WriteRegSz(hKey, L"Publisher", APP_PUBLISHER);
    WriteRegSz(hKey, L"InstallLocation", instDir);
    WriteRegSz(hKey, L"UninstallString", uninstallCmd);
    WriteRegDword(hKey, L"NoModify", 1);
    WriteRegDword(hKey, L"NoRepair", 1);
    WriteRegDword(hKey, L"EstimatedSize", 220);

    RegCloseKey(hKey);
}

static void StopExistingRunningInstance(void) {
    for (int i = 0; i < 15; i++) {
        HWND hExisting = FindWindowW(APP_CLASS_NAME, NULL);
        if (!hExisting) {
            break;
        }
        PostMessageW(hExisting, WM_CLOSE, 0, 0);
        Sleep(100);
    }
}

static int PerformInstall(BOOL silent, BOOL launchAfter) {
    WCHAR instDir[MAX_PATH]  = {0};
    WCHAR instExe[MAX_PATH]  = {0};
    WCHAR instIni[MAX_PATH]  = {0};
    WCHAR lnkPath[MAX_PATH]  = {0};

    if (!GetInstallPaths(instDir, instExe, instIni, lnkPath)) {
        if (!silent) {
            MessageBoxW(NULL, L"설치 경로(%LOCALAPPDATA%)를 확인할 수 없습니다.",
                        APP_NAME, MB_OK | MB_ICONERROR);
        }
        return 1;
    }

    /* 이미 실행 중인 인스턴스 정상 종료 */
    StopExistingRunningInstance();

    /* 설치 디렉터리 생성 (%LOCALAPPDATA%\Programs\SynergyHangulFix) */
    SHCreateDirectoryExW(NULL, instDir, NULL);

    /* 다른 위치에서 실행 중일 때만 실행 파일 복사 */
    if (_wcsicmp(g_exePath, instExe) != 0) {
        BOOL copied = FALSE;
        for (int retry = 0; retry < 10; retry++) {
            if (CopyFileW(g_exePath, instExe, FALSE)) {
                copied = TRUE;
                break;
            }
            Sleep(150);
        }
        if (!copied) {
            if (!silent) {
                MessageBoxW(NULL, L"실행 파일을 설치 폴더로 복사하지 못했습니다.\n실행 중인 프로세스를 종료 후 다시 시도해 주세요.",
                            APP_NAME, MB_OK | MB_ICONERROR);
            }
            return 1;
        }
    }

    /* 기존 설정 파일이 있으면 복사(이미 설치 폴더에 설정이 있으면 보존) */
    if (GetFileAttributesW(instIni) == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW(g_configPath) != INVALID_FILE_ATTRIBUTES) {
        CopyFileW(g_configPath, instIni, TRUE);
    }

    /* 시작 메뉴 바로가기(.lnk), Windows 설치된 앱, 부팅 자동 실행 등록 */
    CreateStartMenuShortcut(instExe, instDir, lnkPath);
    RegisterUninstallEntry(instDir, instExe);
    SetAutoStartForPath(TRUE, instExe);

    if (launchAfter) {
        ShellExecuteW(NULL, L"open", instExe, NULL, instDir, SW_SHOWNORMAL);
    }

    if (!silent) {
        WCHAR msg[512];
        swprintf_s(msg, 512,
                   L"Windows 어플리케이션 등록 및 설치가 완료되었습니다!\n\n"
                   L"• 설치 경로: %s\n"
                   L"• 시작 메뉴: Synergy Hangul Fix 등록 완료\n"
                   L"• Windows 시작 시 자동 실행: 활성화됨\n"
                   L"• Synergy & Chrome Remote Desktop 한/영 전환 지원",
                   instExe);
        MessageBoxW(NULL, msg, APP_NAME, MB_OK | MB_ICONINFORMATION);
    }
    return 0;
}

static int PerformUninstall(BOOL silent) {
    WCHAR instDir[MAX_PATH] = {0};
    WCHAR instExe[MAX_PATH] = {0};
    WCHAR instIni[MAX_PATH] = {0};
    WCHAR lnkPath[MAX_PATH] = {0};

    if (!GetInstallPaths(instDir, instExe, instIni, lnkPath)) {
        return 1;
    }

    if (!silent) {
        int ans = MessageBoxW(NULL,
                              L"Synergy Hangul Fix를 Windows에서 제거하시겠습니까?",
                              APP_NAME, MB_YESNO | MB_ICONQUESTION);
        if (ans != IDYES) {
            return 0;
        }
    }

    StopExistingRunningInstance();
    SetAutoStartForPath(FALSE, NULL);
    RegDeleteKeyW(HKEY_CURRENT_USER, UNINSTALL_REG_SUBKEY);
    DeleteFileW(lnkPath);

    /* 자기 자신이 설치 폴더에서 실행 중이면 cmd 지연 삭제 예약 */
    if (_wcsicmp(g_exePath, instExe) == 0) {
        WCHAR cmdArgs[MAX_PATH * 3];
        swprintf_s(cmdArgs, MAX_PATH * 3,
                   L"/c ping 127.0.0.1 -n 2 >nul & del /f /q \"%s\" \"%s\" >nul 2>&1 & rmdir \"%s\" >nul 2>&1",
                   instExe, instIni, instDir);
        ShellExecuteW(NULL, L"open", L"cmd.exe", cmdArgs, L"C:\\", SW_HIDE);
    } else {
        DeleteFileW(instExe);
        DeleteFileW(instIni);
        RemoveDirectoryW(instDir);
    }

    if (!silent) {
        MessageBoxW(NULL, L"Synergy Hangul Fix가 제거되었습니다.",
                    APP_NAME, MB_OK | MB_ICONINFORMATION);
    }
    return 0;
}

/* -------------------------------------------------------------------------- */
/* 한/영 IME 조회 및 전환 실행                                                 */
/* -------------------------------------------------------------------------- */

static BOOL GetForegroundImeKoreanState(BOOL *outIsKorean, HWND *outImeWnd, DWORD_PTR *outConvMode) {
    HWND hFg = GetForegroundWindow();
    if (!hFg) {
        return FALSE;
    }
    HWND hIme = ImmGetDefaultIMEWnd(hFg);
    if (!hIme) {
        return FALSE;
    }
    DWORD_PTR convMode = 0;
    if (!SendMessageTimeoutW(hIme, WM_IME_CONTROL, IMC_GETCONVERSIONMODE, 0,
                             SMTO_ABORTIFHUNG, 200, &convMode)) {
        return FALSE;
    }
    if (outIsKorean) *outIsKorean = (convMode & IME_CMODE_NATIVE) != 0;
    if (outImeWnd)   *outImeWnd   = hIme;
    if (outConvMode) *outConvMode = convMode;
    return TRUE;
}

static void SendHangulKey(void) {
    INPUT inputs[2] = {0};

    /* Windows 한국어 101키 종류 1 (kbd101a.dll) 실제 한/영 하드웨어 스캔코드: E0 38
     * Synergy 및 Chrome Remote Desktop 접속 중 Chrome/Electron/VSCode/탐색기 등
     * 모든 Windows 10/11 TSF 앱에서 영문 <-> 한글 양방향 100% 전환됨 */
    inputs[0].type           = INPUT_KEYBOARD;
    inputs[0].ki.wVk         = 0;
    inputs[0].ki.wScan       = 0x38;
    inputs[0].ki.dwFlags     = KEYEVENTF_SCANCODE | KEYEVENTF_EXTENDEDKEY;
    inputs[0].ki.dwExtraInfo = SYNERGY_HANGUL_MAGIC;

    inputs[1].type           = INPUT_KEYBOARD;
    inputs[1].ki.wVk         = 0;
    inputs[1].ki.wScan       = 0x38;
    inputs[1].ki.dwFlags     = KEYEVENTF_SCANCODE | KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
    inputs[1].ki.dwExtraInfo = SYNERGY_HANGUL_MAGIC;

    UINT sent = SendInput(2, inputs, sizeof(INPUT));
    DebugLog("  -> SendInput(SCANCODE E0 38 / Hangul) sent=%u", sent);
}

static void ToggleImeViaImm(void) {
    HWND hIme = NULL;
    DWORD_PTR convMode = 0;
    BOOL isKor = FALSE;

    if (!GetForegroundImeKoreanState(&isKor, &hIme, &convMode)) {
        SendHangulKey();
        return;
    }

    DWORD_PTR newMode = convMode ^ IME_CMODE_NATIVE;
    DWORD_PTR dummy = 0;
    SendMessageTimeoutW(hIme, WM_IME_CONTROL, IMC_SETCONVERSIONMODE, (LPARAM)newMode,
                        SMTO_ABORTIFHUNG, 200, &dummy);

    DebugLog("  -> IMM toggled: 0x%IX -> 0x%IX (%s)",
             (size_t)convMode, (size_t)newMode,
             (newMode & IME_CMODE_NATIVE) ? "KOREAN" : "ENGLISH");
}

static void ExecuteHangulToggle(void) {
    if (g_cfg.imeMethod == IME_METHOD_IMM) {
        ToggleImeViaImm();
    } else {
        SendHangulKey();
    }
}

static void ExecuteSetImeState(int target) {
    if (target == IME_TARGET_TOGGLE) {
        ExecuteHangulToggle();
        return;
    }

    BOOL wantKorean = (target == IME_TARGET_KOR);
    BOOL isKorean = FALSE;
    HWND hIme = NULL;
    DWORD_PTR convMode = 0;

    if (GetForegroundImeKoreanState(&isKorean, &hIme, &convMode)) {
        if (isKorean == wantKorean) {
            return;
        }
        ExecuteHangulToggle();
    } else {
        SendHangulKey();
    }
}

static void ResetCapsLockIfOn(void) {
    if ((GetKeyState(VK_CAPITAL) & 0x0001) != 0) {
        INPUT inputs[2] = {0};
        inputs[0].type           = INPUT_KEYBOARD;
        inputs[0].ki.wVk         = VK_CAPITAL;
        inputs[0].ki.dwExtraInfo = SYNERGY_HANGUL_MAGIC;

        inputs[1].type           = INPUT_KEYBOARD;
        inputs[1].ki.wVk         = VK_CAPITAL;
        inputs[1].ki.dwFlags     = KEYEVENTF_KEYUP;
        inputs[1].ki.dwExtraInfo = SYNERGY_HANGUL_MAGIC;

        SendInput(2, inputs, sizeof(INPUT));
        DebugLog("Reset CapsLock state from ON -> OFF");
    }
}

/* -------------------------------------------------------------------------- */
/* UDP 네트워크 동기화 (macOS <-> Windows)                                     */
/* -------------------------------------------------------------------------- */

static DWORD WINAPI UdpReceiverThread(LPVOID lpParam) {
    (void)lpParam;

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return 1;
    }

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        return 1;
    }

    BOOL opt = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));

    struct sockaddr_in addr = {0};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons((u_short)g_cfg.udpPort);

    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        WSACleanup();
        return 1;
    }

    g_udpSock = s;
    DebugLog("[UDP] Listening on 0.0.0.0:%d", g_cfg.udpPort);

    char buf[128];
    while (InterlockedCompareExchange(&g_udpRunning, 0, 0) != 0) {
        struct sockaddr_in from = {0};
        int fromLen = sizeof(from);
        int n = recvfrom(s, buf, (int)(sizeof(buf) - 1), 0, (struct sockaddr *)&from, &fromLen);
        if (n <= 0) {
            if (InterlockedCompareExchange(&g_udpRunning, 0, 0) == 0) {
                break;
            }
            continue;
        }
        buf[n] = '\0';
        while (n > 0 && (buf[n - 1] == '\r' || buf[n - 1] == '\n' || buf[n - 1] == ' ')) {
            buf[--n] = '\0';
        }

        if (!g_cfg.enabled || !g_cfg.udpEnabled) {
            continue;
        }

        if (strcmp(buf, "SET_KOR") == 0) {
            PostMessageW(g_hWnd, WM_APP_SET_IME, IME_TARGET_KOR, 0);
        } else if (strcmp(buf, "SET_ENG") == 0) {
            PostMessageW(g_hWnd, WM_APP_SET_IME, IME_TARGET_ENG, 0);
        } else if (strcmp(buf, "TOGGLE") == 0) {
            PostMessageW(g_hWnd, WM_APP_SET_IME, IME_TARGET_TOGGLE, 0);
        }
    }

    if (g_udpSock != INVALID_SOCKET) {
        closesocket(g_udpSock);
        g_udpSock = INVALID_SOCKET;
    }
    WSACleanup();
    return 0;
}

static void StartUdpReceiver(void) {
    if (g_hUdpThread) return;
    InterlockedExchange(&g_udpRunning, 1);
    g_hUdpThread = CreateThread(NULL, 0, UdpReceiverThread, NULL, 0, NULL);
}

static void StopUdpReceiver(void) {
    if (!g_hUdpThread) return;
    InterlockedExchange(&g_udpRunning, 0);
    if (g_udpSock != INVALID_SOCKET) {
        closesocket(g_udpSock);
        g_udpSock = INVALID_SOCKET;
    }
    WaitForSingleObject(g_hUdpThread, 1000);
    CloseHandle(g_hUdpThread);
    g_hUdpThread = NULL;
}

static void NotifyMacForceEnglish(const char *reason) {
    if (!g_cfg.enabled || !g_cfg.notifyMacEnglish) {
        return;
    }

    ULONGLONG now = GetTickCount64();
    if (now - g_lastMacNotifyTick < 400) {
        return;
    }
    g_lastMacNotifyTick = now;

    if (g_udpSendSock == INVALID_SOCKET) {
        g_udpSendSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (g_udpSendSock == INVALID_SOCKET) {
            return;
        }
        BOOL bcast = TRUE;
        setsockopt(g_udpSendSock, SOL_SOCKET, SO_BROADCAST, (const char *)&bcast, sizeof(bcast));
    }

    struct sockaddr_in dst = {0};
    dst.sin_family = AF_INET;
    dst.sin_port   = htons((u_short)g_cfg.macPort);
    if (inet_pton(AF_INET, g_cfg.macHost, &dst.sin_addr) != 1) {
        dst.sin_addr.s_addr = INADDR_BROADCAST;
    }

    const char *msg = "FORCE_MAC_ENG";
    int sent = sendto(g_udpSendSock, msg, (int)strlen(msg), 0,
                      (struct sockaddr *)&dst, sizeof(dst));
    DebugLog("[MAC-SYNC] Sent \"%s\" to %s:%d (reason=%s, bytes=%d)",
             msg, g_cfg.macHost, g_cfg.macPort, reason ? reason : "auto", sent);
}

/* -------------------------------------------------------------------------- */
/* Low-Level Mouse & Keyboard Hooks (Synergy + Chrome Remote Desktop 지원)    */
/* -------------------------------------------------------------------------- */

static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    (void)wParam;
    if (nCode == HC_ACTION && g_cfg.enabled && g_cfg.notifyMacEnglish) {
        const MSLLHOOKSTRUCT *ms = (const MSLLHOOKSTRUCT *)lParam;
        if ((ms->flags & LLMHF_INJECTED) != 0) {
            ULONGLONG now = GetTickCount64();
            if (g_lastSynergyMouseTick == 0 || (now - g_lastSynergyMouseTick) > 1200) {
                PostMessageW(g_hWnd, WM_APP_NOTIFY_MAC_ENG, 0, 0);
            }
            g_lastSynergyMouseTick = now;
        }
    }
    return CallNextHookEx(g_hMouseHook, nCode, wParam, lParam);
}

/* 수식키(Win/Cmd, Right Alt/Option) 단독 탭 vs 단축키 조합 공통 처리기 */
static BOOL HandleModifierTapOrCombo(ModifierTapState *st, WORD modVk, BOOL isExtended,
                                     DWORD incomingVk, BOOL isDown, BOOL isUp,
                                     const char *label, LRESULT *outResult,
                                     int nCode, WPARAM wParam, LPARAM lParam) {
    if (incomingVk == modVk) {
        if (isDown) {
            if (!st->pending) {
                st->pending       = TRUE;
                st->passedThrough = FALSE;
            }
            *outResult = 1;
            return TRUE;
        }
        if (isUp && st->pending) {
            BOOL wasCombo = st->passedThrough;
            st->pending       = FALSE;
            st->passedThrough = FALSE;
            if (!wasCombo) {
                DebugLog("  -> %s TAP matched, posting IME toggle", label);
                PostMessageW(g_hWnd, WM_APP_TOGGLE_IME, 0, 0);
                *outResult = 1;
                return TRUE;
            }
            *outResult = CallNextHookEx(g_hKbdHook, nCode, wParam, lParam);
            return TRUE;
        }
    } else if (st->pending && !st->passedThrough && isDown) {
        /* 수식키를 누른 채 다른 키를 눌렀으므로 수식키 DOWN을 복원해 단축키(Win+E, Alt+F4 등) 유지 */
        st->passedThrough = TRUE;
        INPUT modDown = {0};
        modDown.type           = INPUT_KEYBOARD;
        modDown.ki.wVk         = modVk;
        modDown.ki.dwFlags     = isExtended ? KEYEVENTF_EXTENDEDKEY : 0;
        modDown.ki.dwExtraInfo = SYNERGY_HANGUL_MAGIC;
        SendInput(1, &modDown, sizeof(INPUT));
    }
    return FALSE;
}

static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION || !g_cfg.enabled) {
        return CallNextHookEx(g_hKbdHook, nCode, wParam, lParam);
    }

    const KBDLLHOOKSTRUCT *kb = (const KBDLLHOOKSTRUCT *)lParam;

    if (kb->dwExtraInfo == SYNERGY_HANGUL_MAGIC) {
        return CallNextHookEx(g_hKbdHook, nCode, wParam, lParam);
    }

    BOOL isDown     = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
    BOOL isUp       = (wParam == WM_KEYUP   || wParam == WM_SYSKEYUP);
    BOOL isInjected = (kb->flags & LLKHF_INJECTED) != 0;

    if ((g_consoleAllocated || g_logFile) && (isDown || isUp)) {
        DebugLog("[%s] %-4s vk=0x%02lX scan=0x%02lX flags=0x%02lX %s",
                 isInjected ? "INJECTED" : "PHYSICAL",
                 isDown ? "DOWN" : "UP",
                 (unsigned long)kb->vkCode,
                 (unsigned long)kb->scanCode,
                 (unsigned long)kb->flags,
                 VkName(kb->vkCode));
    }

    if (g_cfg.onlyInjected && !isInjected) {
        return CallNextHookEx(g_hKbdHook, nCode, wParam, lParam);
    }

    LRESULT hookRes = 0;

    /* 1) Left Win / Command 단독 탭 (Synergy에서 맥 좌/우 Cmd가 VK_LWIN 0x5B로 들어옴) */
    if (g_cfg.triggerLeftWinTap &&
        HandleModifierTapOrCombo(&g_lwinTap, VK_LWIN, TRUE, kb->vkCode, isDown, isUp,
                                 "LeftWin/Cmd(0x5B)", &hookRes, nCode, wParam, lParam)) {
        return hookRes;
    }

    /* 2) Right Win / Command 단독 탭 (Chrome Remote Desktop에서 맥 우측 Cmd가 VK_RWIN 0x5C로 들어옴) */
    if (g_cfg.triggerRightWin &&
        HandleModifierTapOrCombo(&g_rwinTap, VK_RWIN, TRUE, kb->vkCode, isDown, isUp,
                                 "RightWin/Cmd(0x5C)", &hookRes, nCode, wParam, lParam)) {
        return hookRes;
    }

    /* 3) Right Alt / Option 단독 탭 (Chrome Remote Desktop / 원격에서 우측 Option이 VK_RMENU 0xA5로 들어옴) */
    if (g_cfg.triggerRightAlt &&
        HandleModifierTapOrCombo(&g_raltTap, VK_RMENU, TRUE, kb->vkCode, isDown, isUp,
                                 "RightAlt/Option(0xA5)", &hookRes, nCode, wParam, lParam)) {
        return hookRes;
    }

    /* 4) Chrome Remote Desktop 등이 보내는 불완전한 VK_HANGUL(0x15) 스캔코드를 E0 38로 보정 */
    if (g_cfg.normalizeVkHangul && kb->vkCode == VK_HANGUL) {
        BOOL alreadyHardwareE038 = (kb->scanCode == 0x38) && ((kb->flags & LLKHF_EXTENDED) != 0);
        if (!alreadyHardwareE038) {
            if (isDown) {
                if (!g_vkHangulSwallowed) {
                    g_vkHangulSwallowed = TRUE;
                    DebugLog("  -> Normalized injected VK_HANGUL(scan=0x%02lX) -> E0 38",
                             (unsigned long)kb->scanCode);
                    PostMessageW(g_hWnd, WM_APP_TOGGLE_IME, 0, 0);
                }
                return 1;
            }
            if (isUp && g_vkHangulSwallowed) {
                g_vkHangulSwallowed = FALSE;
                return 1;
            }
        }
    }

    /* 5) Caps Lock -> 한/영 전환 (선택 옵션) */
    if (g_cfg.triggerCapsLock && kb->vkCode == VK_CAPITAL) {
        BOOL shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        ULONGLONG now = GetTickCount64();

        if (g_cfg.shiftCapsLockRealCaps && shiftDown &&
            (g_lastCapsDownTick == 0 || (now - g_lastCapsDownTick) > 500)) {
            return CallNextHookEx(g_hKbdHook, nCode, wParam, lParam);
        }

        if (isDown) {
            g_lastCapsDownTick = now;
            if (now - g_lastCapsToggleTick > 120) {
                g_lastCapsToggleTick = now;
                PostMessageW(g_hWnd, WM_APP_TOGGLE_IME, 0, 0);
            }
            return 1;
        }
        if (isUp) {
            if ((g_lastCapsDownTick == 0 || (now - g_lastCapsDownTick) >= 500) &&
                (now - g_lastCapsToggleTick > 120)) {
                g_lastCapsToggleTick = now;
                g_lastCapsDownTick = 0;
                PostMessageW(g_hWnd, WM_APP_TOGGLE_IME, 0, 0);
            }
            return 1;
        }
    }

    /* 6) Ctrl + Space 또는 Shift + Space -> 한/영 전환 */
    if (kb->vkCode == VK_SPACE && (g_cfg.triggerCtrlSpace || g_cfg.triggerShiftSpace)) {
        BOOL ctrlDown  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        BOOL shiftDown = (GetAsyncKeyState(VK_SHIFT)   & 0x8000) != 0;
        BOOL altDown   = (GetAsyncKeyState(VK_MENU)    & 0x8000) != 0;

        BOOL matchCtrl  = g_cfg.triggerCtrlSpace  && ctrlDown  && !altDown;
        BOOL matchShift = g_cfg.triggerShiftSpace && shiftDown && !ctrlDown && !altDown;

        if (isDown && (matchCtrl || matchShift)) {
            if (!g_spaceSwallowedDown) {
                g_spaceSwallowedDown = TRUE;
                PostMessageW(g_hWnd, WM_APP_TOGGLE_IME, 0, 0);
            }
            return 1;
        }
        if (isUp && g_spaceSwallowedDown) {
            g_spaceSwallowedDown = FALSE;
            return 1;
        }
    }

    /* 7) 사용자 지정 VK 코드 */
    if (g_cfg.customTriggerVK != 0 && kb->vkCode == g_cfg.customTriggerVK) {
        if (isDown) {
            if (!g_customSwallowedDown) {
                g_customSwallowedDown = TRUE;
                PostMessageW(g_hWnd, WM_APP_TOGGLE_IME, 0, 0);
            }
            return 1;
        }
        if (isUp && g_customSwallowedDown) {
            g_customSwallowedDown = FALSE;
            return 1;
        }
    }

    return CallNextHookEx(g_hKbdHook, nCode, wParam, lParam);
}

static void ResetModifierStates(void) {
    ZeroMemory(&g_lwinTap, sizeof(g_lwinTap));
    ZeroMemory(&g_rwinTap, sizeof(g_rwinTap));
    ZeroMemory(&g_raltTap, sizeof(g_raltTap));
    g_vkHangulSwallowed   = FALSE;
    g_spaceSwallowedDown  = FALSE;
    g_customSwallowedDown = FALSE;
}

static BOOL InstallInputHooks(void) {
    if (g_hKbdHook) {
        UnhookWindowsHookEx(g_hKbdHook);
        g_hKbdHook = NULL;
    }
    if (g_hMouseHook) {
        UnhookWindowsHookEx(g_hMouseHook);
        g_hMouseHook = NULL;
    }
    ResetModifierStates();

    g_hKbdHook   = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, g_hInst, 0);
    g_hMouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, g_hInst, 0);

    DebugLog("Hooks (re)installed: kbd=%p mouse=%p", (void *)g_hKbdHook, (void *)g_hMouseHook);
    return (g_hKbdHook != NULL);
}

/* -------------------------------------------------------------------------- */
/* 시스템 트레이 아이콘 및 메뉴                                                */
/* -------------------------------------------------------------------------- */

static void UpdateTrayTooltip(void) {
    swprintf_s(g_nid.szTip, sizeof(g_nid.szTip) / sizeof(WCHAR),
               L"%s v%s (%s | Synergy & Chrome Remote)", APP_NAME, APP_VERSION,
               g_cfg.enabled ? L"ON" : L"OFF");
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void AddTrayIcon(HWND hWnd) {
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize           = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd             = hWnd;
    g_nid.uID              = ID_TRAY_ICON;
    g_nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon            = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(IDI_APPICON),
                                               IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON),
                                               GetSystemMetrics(SM_CYSMICON),
                                               LR_DEFAULTCOLOR);
    if (!g_nid.hIcon) {
        g_nid.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    }
    swprintf_s(g_nid.szTip, sizeof(g_nid.szTip) / sizeof(WCHAR),
               L"%s v%s (%s | Synergy & Chrome Remote)", APP_NAME, APP_VERSION,
               g_cfg.enabled ? L"ON" : L"OFF");

    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void RemoveTrayIcon(void) {
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
}

static void ShowTrayMenu(HWND hWnd) {
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) {
        return;
    }

    AppendMenuW(hMenu, MF_STRING | (g_cfg.enabled ? MF_CHECKED : 0),
                IDM_ENABLED, L"활성화 (Synergy & Chrome Remote 한/영)");
    AppendMenuW(hMenu, MF_STRING | (g_cfg.notifyMacEnglish ? MF_CHECKED : 0),
                IDM_NOTIFY_MAC_ENG, L"윈도우 진입 시 맥 영문(ABC) 자동 전환 (UDP:49223)");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

    AppendMenuW(hMenu, MF_STRING | (g_cfg.triggerRightWin ? MF_CHECKED : 0),
                IDM_TRIG_RWIN, L"오른쪽 Win/Cmd 단독 탭 (VK_RWIN - 크롬 리모트)");
    AppendMenuW(hMenu, MF_STRING | (g_cfg.triggerLeftWinTap ? MF_CHECKED : 0),
                IDM_TRIG_LWIN_TAP, L"왼쪽/공통 Win/Cmd 단독 탭 (VK_LWIN - Synergy)");
    AppendMenuW(hMenu, MF_STRING | (g_cfg.triggerRightAlt ? MF_CHECKED : 0),
                IDM_TRIG_RALT, L"오른쪽 Alt/Option 단독 탭 (VK_RMENU - 크롬 리모트)");
    AppendMenuW(hMenu, MF_STRING | (g_cfg.triggerShiftSpace ? MF_CHECKED : 0),
                IDM_TRIG_SHIFT_SPACE, L"Shift + Space -> 한/영 전환");
    AppendMenuW(hMenu, MF_STRING | (g_cfg.triggerCtrlSpace ? MF_CHECKED : 0),
                IDM_TRIG_CTRL_SPACE, L"Ctrl + Space -> 한/영 전환");
    AppendMenuW(hMenu, MF_STRING | (g_cfg.triggerCapsLock ? MF_CHECKED : 0),
                IDM_TRIG_CAPSLOCK, L"Caps Lock -> 한/영 전환");
    AppendMenuW(hMenu, MF_STRING | (g_cfg.onlyInjected ? MF_CHECKED : 0),
                IDM_ONLY_INJECTED, L"원격 입력(Injected)만 변환");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

    AppendMenuW(hMenu, MF_STRING | (g_cfg.imeMethod == IME_METHOD_SENDINPUT ? MF_CHECKED : 0),
                IDM_METHOD_SENDINPUT, L"전환 방식: 한/영 스캔코드 E0 38 전송 (권장)");
    AppendMenuW(hMenu, MF_STRING | (g_cfg.imeMethod == IME_METHOD_IMM ? MF_CHECKED : 0),
                IDM_METHOD_IMM, L"전환 방식: WM_IME_CONTROL 직접 전환");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

    AppendMenuW(hMenu, MF_STRING, IDM_REINSTALL_HOOKS, L"키보드 훅 새로고침 (원격 재접속 시)");
    AppendMenuW(hMenu, MF_STRING, IDM_RESET_CAPSLOCK, L"Caps Lock 상태 강제 해제 (OFF)");
    AppendMenuW(hMenu, MF_STRING | (g_consoleAllocated ? MF_CHECKED : 0),
                IDM_DEBUG_CONSOLE, L"디버그 콘솔 열기/닫기");
    AppendMenuW(hMenu, MF_STRING, IDM_RELOAD_CONFIG, L"설정 파일(ini) 다시 읽기");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

    if (!IsRunningFromInstalledLocation()) {
        AppendMenuW(hMenu, MF_STRING, IDM_INSTALL_APP, L"Windows 정식 어플리케이션으로 설치/등록...");
    }
    AppendMenuW(hMenu, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0),
                IDM_AUTOSTART, L"Windows 시작 시 자동 실행");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

    AppendMenuW(hMenu, MF_STRING, IDM_EXIT, L"종료 (Exit)");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hWnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                   pt.x, pt.y, 0, hWnd, NULL);
    PostMessageW(hWnd, WM_NULL, 0, 0);
    DestroyMenu(hMenu);
}

/* -------------------------------------------------------------------------- */
/* 윈도우 프로시저 (원격 세션 변경 시 훅 자동 복구 포함)                       */
/* -------------------------------------------------------------------------- */

static LRESULT CALLBACK HiddenWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_uTaskbarCreated && g_uTaskbarCreated != 0) {
        AddTrayIcon(hWnd);
        return 0;
    }

    switch (msg) {
        case WM_APP_TOGGLE_IME:
            ExecuteHangulToggle();
            NotifyMacForceEnglish("toggle");
            return 0;

        case WM_APP_SET_IME:
            ExecuteSetImeState((int)wParam);
            return 0;

        case WM_APP_NOTIFY_MAC_ENG:
            NotifyMacForceEnglish("screen-enter");
            return 0;

        /* Chrome Remote Desktop / 원격 세션 연결, 잠금 해제, 해상도 전환 시 훅 자동 갱신 */
        case WM_WTSSESSION_CHANGE:
            if (wParam == WTS_CONSOLE_CONNECT ||
                wParam == WTS_REMOTE_CONNECT  ||
                wParam == WTS_SESSION_UNLOCK) {
                DebugLog("[SESSION] WTS event=%Iu -> refreshing input hooks", (size_t)wParam);
                InstallInputHooks();
            } else if (wParam == WTS_SESSION_LOCK ||
                       wParam == WTS_REMOTE_DISCONNECT) {
                ResetModifierStates();
            }
            return 0;

        case WM_DISPLAYCHANGE:
            DebugLog("[DISPLAY] Resolution changed -> refreshing modifier states");
            ResetModifierStates();
            return 0;

        case WM_APP_TRAY:
            if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                ShowTrayMenu(hWnd);
            } else if (lParam == WM_LBUTTONDBLCLK) {
                g_cfg.enabled = !g_cfg.enabled;
                SaveConfig();
                UpdateTrayTooltip();
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wParam)) {
                case IDM_ENABLED:
                    g_cfg.enabled = !g_cfg.enabled;
                    SaveConfig();
                    UpdateTrayTooltip();
                    break;

                case IDM_NOTIFY_MAC_ENG:
                    g_cfg.notifyMacEnglish = !g_cfg.notifyMacEnglish;
                    SaveConfig();
                    break;

                case IDM_UDP_ENABLED:
                    g_cfg.udpEnabled = !g_cfg.udpEnabled;
                    SaveConfig();
                    break;

                case IDM_TRIG_LWIN_TAP:
                    g_cfg.triggerLeftWinTap = !g_cfg.triggerLeftWinTap;
                    SaveConfig();
                    break;

                case IDM_TRIG_RWIN:
                    g_cfg.triggerRightWin = !g_cfg.triggerRightWin;
                    SaveConfig();
                    break;

                case IDM_TRIG_RALT:
                    g_cfg.triggerRightAlt = !g_cfg.triggerRightAlt;
                    SaveConfig();
                    break;

                case IDM_TRIG_CAPSLOCK:
                    g_cfg.triggerCapsLock = !g_cfg.triggerCapsLock;
                    SaveConfig();
                    break;

                case IDM_TRIG_CTRL_SPACE:
                    g_cfg.triggerCtrlSpace = !g_cfg.triggerCtrlSpace;
                    SaveConfig();
                    break;

                case IDM_TRIG_SHIFT_SPACE:
                    g_cfg.triggerShiftSpace = !g_cfg.triggerShiftSpace;
                    SaveConfig();
                    break;

                case IDM_ONLY_INJECTED:
                    g_cfg.onlyInjected = !g_cfg.onlyInjected;
                    SaveConfig();
                    break;

                case IDM_METHOD_SENDINPUT:
                    g_cfg.imeMethod = IME_METHOD_SENDINPUT;
                    SaveConfig();
                    break;

                case IDM_METHOD_IMM:
                    g_cfg.imeMethod = IME_METHOD_IMM;
                    SaveConfig();
                    break;

                case IDM_REINSTALL_HOOKS:
                    InstallInputHooks();
                    break;

                case IDM_RESET_CAPSLOCK:
                    ResetCapsLockIfOn();
                    break;

                case IDM_DEBUG_CONSOLE:
                    SetDebugConsole(!g_consoleAllocated);
                    break;

                case IDM_RELOAD_CONFIG:
                    LoadConfig();
                    UpdateTrayTooltip();
                    break;

                case IDM_INSTALL_APP:
                    /* 설치된 경로의 앱으로 교체 실행 */
                    if (PerformInstall(FALSE, TRUE) == 0) {
                        DestroyWindow(hWnd);
                    }
                    break;

                case IDM_AUTOSTART:
                    SetAutoStartForPath(!IsAutoStartEnabled(), g_exePath);
                    break;

                case IDM_EXIT:
                    DestroyWindow(hWnd);
                    break;
            }
            return 0;

        case WM_CLOSE:
            DestroyWindow(hWnd);
            return 0;

        case WM_DESTROY:
            WTSUnRegisterSessionNotification(hWnd);
            RemoveTrayIcon();
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

/* -------------------------------------------------------------------------- */
/* 진입점 (WinMain)                                                           */
/* -------------------------------------------------------------------------- */

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                    LPWSTR lpCmdLine, int nCmdShow) {
    (void)hPrevInstance;
    (void)nCmdShow;

    g_hInst = hInstance;
    InitPaths();

    /* 설치 / 제거 명령줄 모드 처리 (--install / --uninstall [--silent] [--no-launch]) */
    if (lpCmdLine) {
        BOOL silent   = (wcsstr(lpCmdLine, L"--silent") != NULL);
        BOOL noLaunch = (wcsstr(lpCmdLine, L"--no-launch") != NULL);

        if (wcsstr(lpCmdLine, L"--uninstall") != NULL) {
            return PerformUninstall(silent);
        }
        if (wcsstr(lpCmdLine, L"--install") != NULL) {
            LoadConfig();
            SaveConfig();
            return PerformInstall(silent, !noLaunch);
        }
    }

    HANDLE hMutex = CreateMutexW(NULL, TRUE, APP_MUTEX_NAME);
    if (!hMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) {
            CloseHandle(hMutex);
        }
        return 0;
    }

    LoadConfig();

    if (lpCmdLine && wcsstr(lpCmdLine, L"--debug") != NULL) {
        SetDebugConsole(TRUE);
    }

    g_uTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = {0};
    wc.cbSize        = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc   = HiddenWndProc;
    wc.hInstance     = hInstance;
    wc.hIcon         = LoadIconW(hInstance, MAKEINTRESOURCEW(IDI_APPICON));
    wc.hIconSm       = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APPICON),
                                         IMAGE_ICON,
                                         GetSystemMetrics(SM_CXSMICON),
                                         GetSystemMetrics(SM_CYSMICON),
                                         LR_DEFAULTCOLOR);
    wc.lpszClassName = APP_CLASS_NAME;

    if (!RegisterClassExW(&wc)) {
        CloseHandle(hMutex);
        return 1;
    }

    g_hWnd = CreateWindowExW(0, APP_CLASS_NAME, APP_NAME, 0,
                             0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    if (!g_hWnd) {
        CloseHandle(hMutex);
        return 1;
    }

    /* Chrome Remote Desktop / 원격 세션 이벤트 수신 등록 */
    WTSRegisterSessionNotification(g_hWnd, NOTIFY_FOR_THIS_SESSION);

    AddTrayIcon(g_hWnd);

    if (!InstallInputHooks()) {
        MessageBoxW(NULL, L"키보드 훅(WH_KEYBOARD_LL) 설치에 실패했습니다.",
                    APP_NAME, MB_OK | MB_ICONERROR);
        DestroyWindow(g_hWnd);
        CloseHandle(hMutex);
        return 1;
    }

    StartUdpReceiver();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    StopUdpReceiver();
    if (g_udpSendSock != INVALID_SOCKET) {
        closesocket(g_udpSendSock);
        g_udpSendSock = INVALID_SOCKET;
    }
    if (g_hMouseHook) {
        UnhookWindowsHookEx(g_hMouseHook);
        g_hMouseHook = NULL;
    }
    if (g_hKbdHook) {
        UnhookWindowsHookEx(g_hKbdHook);
        g_hKbdHook = NULL;
    }
    if (g_consoleAllocated) {
        FreeConsole();
    }
    CloseHandle(hMutex);
    return 0;
}
