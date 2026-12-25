#include "place.h"

uint64_t place_find(uint64_t at, uint64_t size, uint64_t end, const PlaceRegion *region, int regions, PlaceFree is_free) {
    for (; at < end && size <= end - at; at += PLACE_STEP) {
        int i = 0;
        while (i < regions && (at + size <= region[i].at || at >= region[i].at + region[i].size)) i++;
        if (i == regions && is_free(at, size)) return at;
    }
    return 0;
}
