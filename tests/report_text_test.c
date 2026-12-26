// The text of an error report: what is about the crash is told, what is about the console's owner isn't, and damaged reports do no harm.
#include "../platform/switch2/report_text.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t b[4096];
static size_t n;
static void raw(const void *p, size_t size) { memcpy(b + n, p, size), n += size; }
static void byte(int v) { b[n++] = (uint8_t)v; }
static void str(const char *s) {
    const size_t len = strlen(s);
    if (len < 32) byte(0xa0 | (int)len);
    else byte(0xd9), byte((int)len);
    raw(s, len);
}
int main(void) {
    char out[2000];
    byte(0xde), byte(0), byte(11);
    str("ErrorCode"), str("2168-0002");
    str("SerialNumber"), str("SECRET1");
    str("ProgramId"), str("0100000000001000");
    str("CrashReportFlag"), byte(0xc3);
    str("GatewayIPAddress"), str("SECRET2");
    str("FaultAddress"), byte(0xcf), raw("\0\0\0\x12\x34\x56\x78\x9a", 8);
    str("AbortType"), byte(0xd1), byte(0xff), byte(0xfe);
    str("RegisterTest"), byte(0x92), byte(5), byte(0xcd), byte(1), byte(0);
    str("ProgramMappedAddrBase"), byte(0xc4), byte(3), raw("\1\2\xff", 3);
    str("AccessPointSSID"), byte(0xc4), byte(7), raw("SECRET3", 7);
    str("ResultBacktrace"), byte(0xc0);
    assert(report_text(b, n, 1, out, sizeof out) == 11);
    puts(out);
    assert(!strcmp(out, "ErrorCode=2168-0002; SerialNumber; ProgramId=0100000000001000; CrashReportFlag=yes; GatewayIPAddress; FaultAddress=0x123456789a; "
                        "AbortType=-2; RegisterTest=[5 256]; ProgramMappedAddrBase=0102ff; AccessPointSSID; ResultBacktrace=nil; "));
    assert(report_text(b, n, 0, out, sizeof out) == 11 && !strstr(out, "SerialNumber") && strstr(out, "yes; FaultAddress=0x123456789a; "));
    for (size_t cut = 0; cut < n; cut++) { // every place where it could end, each in memory of exactly that size
        uint8_t *part = malloc(cut ? cut : 1);
        memcpy(part, b, cut);
        assert(report_text(part, cut, 1, out, sizeof out) < 11 && !strstr(out, "SECRET"));
        free(part);
    }
    for (size_t room = 0; room < 300; room++) { // little room
        char *small = malloc(room ? room : 1);
        report_text(b, n, 1, small, room);
        assert(!room || memchr(small, 0, room));
        free(small);
    }
    srand(1);
    for (int i = 0; i < 300000; i++) { // anything at all
        uint8_t *any = malloc(64);
        for (int k = 0; k < 64; k++) any[k] = (uint8_t)rand();
        any[0] = 0x8f;
        if (i & 1) any[1] = 0xa1;
        report_text(any, 64, i >> 1 & 1, out, sizeof out);
        free(any);
    }
    assert(report_text((const uint8_t *)"\x05", 1, 1, out, sizeof out) == -1);
    puts("ok");
}
