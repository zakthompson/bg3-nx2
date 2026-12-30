// What the system noted down about crashes.
//
// A fault never reaches a program's own handler on this console, so the program can't say where it crashed. Tried with a crash on purpose
// (logs 72 and 73): the loader would pass it on to our handler, but isn't called; and no other thread gets to write a line afterwards.
// Asking for the process's state (svcGetProcessInfo) ends the program, too. The system keeps error reports, though, and a program may read them: the next start
// writes the newest ones about crashes into its log. The service is erpt:r. Its list has the number of reports first and then, from byte 8 on, 0x70 bytes for
// each, the newest first: type, 20 bytes of id, and at 0x40 when it was made, in seconds.
// It is refused (0xe93) unless the buffer has room for exactly 50.
#include "switch2.h"
#include "report_text.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <switch.h>

enum { ENTRY = 0x70, ID = 4, WHEN = 0x40, MOST = 50, LIST = 8 + MOST * ENTRY, BODY = 64 << 10, TEXT = 40000 };
typedef struct { u8 byte[20]; } Id;

static int read_one(Service *reports, Id id, u8 *body, u32 *size) {
    Service one;
    if (R_FAILED(serviceDispatch(reports, 0, .out_num_objects = 1, .out_objects = &one))) return 0;
    const int ok = R_SUCCEEDED(serviceDispatchIn(&one, 0, id)) &&
                   R_SUCCEEDED(serviceDispatchOut(&one, 1, *size, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out}, .buffers = {{body, BODY}}));
    serviceDispatch(&one, 4);
    serviceClose(&one);
    return ok;
}
void switch2_error_reports(int newest, int all_names) { // looks at so many reports
    static u8 list[LIST], body[BODY];
    static char text[TEXT];
    Service reports, manager;
    Result rc = smGetService(&reports, "erpt:r");
    if (R_FAILED(rc)) {
        fprintf(stderr, "[reports] the system's error reports can't be read: 0x%x\n", rc);
        return;
    }
    rc = serviceDispatch(&reports, 1, .out_num_objects = 1, .out_objects = &manager);
    if (R_SUCCEEDED(rc)) {
        const u32 any = 2;
        rc = serviceDispatchIn(&manager, 0, any, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out}, .buffers = {{list, sizeof list}});
        serviceClose(&manager);
    }
    u32 count = 0;
    if (R_SUCCEEDED(rc)) memcpy(&count, list, sizeof count);
    fprintf(stderr, "[reports] %u error reports of the system (0x%x)\n", count, rc);
    for (u32 i = 0; i < count && i < MOST && (int)i < newest; i++) {
        Id id;
        s64 when;
        u32 size = 0;
        memcpy(&id, list + 8 + i * ENTRY + ID, sizeof id), memcpy(&when, list + 8 + i * ENTRY + WHEN, sizeof when);
        time_t t = (time_t)when;
        struct tm at;
        char date[32] = "?";
        if (gmtime_r(&t, &at)) strftime(date, sizeof date, "%Y-%m-%d %H:%M:%S", &at);
        if (!read_one(&reports, id, body, &size)) {
            fprintf(stderr, "[reports] %s UTC: can't be read\n", date);
            continue;
        }
        const int fields = report_text(body, size < BODY ? size : BODY, all_names, text, sizeof text);
        if (!strstr(text, "CrashReportFlag=yes")) {
            const char *code = strstr(text, "ErrorCode="), *program = strstr(text, "ProgramId=");
            if (all_names) fprintf(stderr, "[reports] %s UTC, no crash: %.*s %.*s\n", date, code ? (int)strcspn(code, ";") : 0, code ? code : "", program ? (int)strcspn(program, ";") : 0, program ? program : "");
            continue;
        }
        fprintf(stderr, "[reports] %s UTC, %u bytes, %d fields: %s\n", date, size, fields, text);
    }
    serviceClose(&reports);
}
