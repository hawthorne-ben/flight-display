#pragma once
// Health reports: an hourly note to a monitoring address (Healthchecks.io or anything that takes
// a POST), so someone can be told when the display goes quiet. Off until an address is set on the
// settings page, which also says what's sent and turns it off. The address is kept in NVS, never
// in the firmware. Sends the version, uptime, why it last started, Wi-Fi signal, free memory and
// whether flights are loading; not the network's name, the location or the flights.
#include <ArduinoJson.h>

void healthBegin();
// The flight task, between polls (the only TLS session open is this one).
void healthPoll();
// https:// address, or "" to turn it off. False if it isn't one.
bool healthSetUrl(const char* url);
// For /api/state: {on, host, at, ok}. Never the whole address.
void healthStateJson(JsonObject out);
