// The body of a system error report is one msgpack map. This turns it into a line of text for the log.
//
// Reports also hold things about the console and its owner (serial number, networks, the account). Values are therefore only written for
// fields whose names say that they are about the crash; of all others just the name.
#ifndef BG3_REPORT_TEXT_H
#define BG3_REPORT_TEXT_H
#include <stddef.h>
#include <stdint.h>
// names: also the names of the other fields. Returns how many fields it found; -1: this isn't a map. A body that ends too early gives
// the fields up to there.
int report_text(const uint8_t *body, size_t size, int names, char *out, size_t room);
#endif
