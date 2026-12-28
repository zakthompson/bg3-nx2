// Tries the connection to Steam on a computer, without signing in: asks for a sign-in by QR code, prints what came and leaves it at that.
#include "steam_net.h"
#include <stdio.h>
#include <string.h>
int main(void) {
    char error[200] = "";
    SteamLine *s = steam_open(NULL, error, sizeof error);
    if (!s) { printf("%s\n", error); return 1; }
    printf("connected\n");
    Bytes device = {0}, ask = {0}, answer = {0};
    pb_str(&device, 1, "Handheld"), pb_u64(&device, 2, 1);
    pb_bytes(&ask, 3, device.p, device.len), pb_str(&ask, 4, "Client");
    const int result = steam_call(s, "Authentication.BeginAuthSessionViaQR#1", &ask, &answer, 20);
    printf("result %d, %zu bytes %s\n", result, answer.len, result < 0 ? steam_error(s) : "");
    PbIn in = pb_in(answer.p, answer.len);
    char text[300];
    for (PbField f; pb_next(&in, &f);) // the address is for one use and shown only by its beginning
        if (f.field == 2 && pb_text(&f, text, sizeof text)) printf("address for the QR code: %zu characters, %.16s...\n", strlen(text), text);
        else if (f.field == 4) { const uint32_t bits = (uint32_t)f.v; float t; memcpy(&t, &bits, 4), printf("ask again every %.1f s\n", (double)t); }
    bytes_free(&device), bytes_free(&ask), bytes_free(&answer), steam_close(s);
    return result != 1;
}
