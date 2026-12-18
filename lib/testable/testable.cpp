#include "testable.h"

int hourIsInRange(int hour, int start, int stop) {
    if (start > 24 || stop > 24 ) return false;
    bool ret = false;
    if (start < stop) {
        // no ret over midnight eg stp:22 start:6 -
        if (hour >= start && hour <= stop)
            ret = true;
        else
            ret = false;
    } else {
        if (hour <= start && hour >= stop)
            ret = false;
        else
            ret = true;
    }
    return ret;
}

bool alarmState(unsigned threshold, unsigned hysteresis, bool previous, long value){
    if (previous) {
        if (value > threshold - hysteresis)
            return true;
        else
            return false;
    }
    if (value >= threshold + hysteresis)
        return true;
    else
        return false;
}

bool isPrivateIPv4(const char *address) {
    if (!address) return false;
    unsigned octets[4] = {};
    for (unsigned i = 0; i < 4; ++i) {
        const char *start = address;
        while (*address >= '0' && *address <= '9') {
            octets[i] = octets[i] * 10 + (*address++ - '0');
            if (octets[i] > 255) return false;
        }
        // Reject empty octets and ambiguous octal notation.
        if (start == address || (*start == '0' && address - start > 1)) return false;
        if (i < 3 && *address++ != '.') return false;
    }
    return *address == '\0' &&
           (octets[0] == 10 ||
            (octets[0] == 172 && octets[1] >= 16 && octets[1] <= 31) ||
            (octets[0] == 192 && octets[1] == 168));
}
