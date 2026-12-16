/*
 * Synergy Hangul Fix - macOS Companion Agent (Pure C / Carbon + CoreFoundation)
 *
 * Windows(synergy_hangul.exe)에서 마우스가 Windows 화면으로 넘어왔을 때
 * UDP 포트 49223으로 전송하는 "FORCE_MAC_ENG" 신호를 수신해
 * macOS의 입력 소스를 즉시 영문(ABC / US)으로 전환합니다.
 *
 * 장점:
 *  - 손쉬운 사용(Accessibility) / 입력 모니터링 권한이 전혀 필요 없음
 *  - 맥이 한글 상태였더라도 윈도우로 넘어오는 순간 맥이 영문(ABC)으로 자동 전환되어
 *    Synergy 키 매핑 꼬임 / Caps Lock 먹통 문제를 원천 차단
 *
 * 빌드:
 *   clang -O2 -Wall -Wextra synergy_hangul_mac.c -o synergy_hangul_mac \
 *         -framework Carbon -framework CoreFoundation
 *
 * 실행:
 *   ./synergy_hangul_mac          (기본 포트 49223)
 *   ./synergy_hangul_mac 49223    (포트 지정)
 */

#include <Carbon/Carbon.h>
#include <CoreFoundation/CoreFoundation.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_PORT 49223

static void log_msg(const char *msg) {
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    printf("[%02d:%02d:%02d] %s\n", tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec, msg);
    fflush(stdout);
}

static int is_english_id(CFStringRef id) {
    if (!id) return 0;
    return (CFStringCompare(id, CFSTR("com.apple.keylayout.ABC"), 0) == kCFCompareEqualTo ||
            CFStringCompare(id, CFSTR("com.apple.keylayout.US"), 0) == kCFCompareEqualTo ||
            CFStringCompare(id, CFSTR("com.apple.keylayout.USInternational-PC"), 0) == kCFCompareEqualTo);
}

static void switch_mac_to_english(void) {
    /* 이미 영문(ABC/US)이면 불필요한 전환 생략 */
    TISInputSourceRef current = TISCopyCurrentKeyboardInputSource();
    if (current) {
        CFStringRef curId = (CFStringRef)TISGetInputSourceProperty(current, kTISPropertyInputSourceID);
        int alreadyEng = is_english_id(curId);
        CFRelease(current);
        if (alreadyEng) {
            return;
        }
    }

    CFArrayRef sources = TISCreateInputSourceList(NULL, false);
    if (!sources) {
        log_msg("[WARN] TISCreateInputSourceList failed");
        return;
    }

    CFIndex count = CFArrayGetCount(sources);
    TISInputSourceRef fallbackUS = NULL;
    int switched = 0;

    for (CFIndex i = 0; i < count; i++) {
        TISInputSourceRef src = (TISInputSourceRef)CFArrayGetValueAtIndex(sources, i);
        CFStringRef id = (CFStringRef)TISGetInputSourceProperty(src, kTISPropertyInputSourceID);
        if (!id) continue;

        if (CFStringCompare(id, CFSTR("com.apple.keylayout.ABC"), 0) == kCFCompareEqualTo) {
            OSStatus st = TISSelectInputSource(src);
            if (st == noErr) {
                log_msg("[OK] Switched macOS input source -> ABC (English)");
                switched = 1;
                break;
            }
        } else if (!fallbackUS &&
                   CFStringCompare(id, CFSTR("com.apple.keylayout.US"), 0) == kCFCompareEqualTo) {
            fallbackUS = src;
        }
    }

    if (!switched && fallbackUS) {
        if (TISSelectInputSource(fallbackUS) == noErr) {
            log_msg("[OK] Switched macOS input source -> US (English)");
            switched = 1;
        }
    }

    if (!switched) {
        log_msg("[WARN] Could not find ABC or US English input source");
    }

    CFRelease(sources);
}

static void udp_read_callback(CFSocketRef s, CFSocketCallBackType type,
                              CFDataRef address, const void *data, void *info) {
    (void)type;
    (void)address;
    (void)data;
    (void)info;

    int fd = CFSocketGetNative(s);
    char buf[128];
    struct sockaddr_in from;
    socklen_t fromLen = sizeof(from);

    ssize_t n = recvfrom(fd, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &fromLen);
    if (n <= 0) {
        return;
    }
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\r' || buf[n - 1] == '\n' || buf[n - 1] == ' ')) {
        buf[--n] = '\0';
    }

    if (strcmp(buf, "FORCE_MAC_ENG") == 0) {
        switch_mac_to_english();
    }
}

int main(int argc, char **argv) {
    int port = DEFAULT_PORT;
    if (argc >= 2) {
        int p = atoi(argv[1]);
        if (p > 0 && p <= 65535) {
            port = p;
        }
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        perror("socket");
        return 1;
    }

    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons((uint16_t)port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(fd);
        return 1;
    }

    CFSocketRef cfSock = CFSocketCreateWithNative(
        kCFAllocatorDefault, fd, kCFSocketReadCallBack, udp_read_callback, NULL);
    if (!cfSock) {
        fprintf(stderr, "Failed to create CFSocket\n");
        close(fd);
        return 1;
    }

    CFRunLoopSourceRef rls = CFSocketCreateRunLoopSource(kCFAllocatorDefault, cfSock, 0);
    CFRunLoopAddSource(CFRunLoopGetMain(), rls, kCFRunLoopCommonModes);
    CFRelease(rls);

    printf("==================================================\n");
    printf(" Synergy Hangul Fix - macOS Agent Running\n");
    printf(" Listening UDP 0.0.0.0:%d (FORCE_MAC_ENG)\n", port);
    printf(" Press Ctrl+C to quit.\n");
    printf("==================================================\n");
    fflush(stdout);

    CFRunLoopRun();

    CFRelease(cfSock);
    close(fd);
    return 0;
}
