// The device's own web page: the captive setup page in setup mode, and the settings page
// at http://flightdisplay.local (or its IP) on the home network. Polled from loop().
#pragma once

void portalBegin();
void portalLoop();
void portalSetCaptive(bool on);  // DNS catch-all + OS captive-portal probes -> setup page
