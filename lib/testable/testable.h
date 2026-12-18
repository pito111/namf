/*
 * Independent code from hardware suitable for unit testing in 'native' platformio env
 */

//check if given hour is inside range
int hourIsInRange(int hour, int start, int stop);
//calculate switch state with hysteresis
bool alarmState(unsigned threshold, unsigned hysteresis, bool previous, long value);

// Only canonical, dotted-decimal RFC 1918 addresses are permitted as local targets.
bool isPrivateIPv4(const char *address);
