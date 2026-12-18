// Wi-Fi state machine.
//
//   Connecting --(joined)--> Online --(lost)--> Connecting
//   Connecting --(no credentials, or SETUP_AFTER_MS without the network)--> Setup
//   Several networks can be saved; each try takes the next one, the last one used first.
//   Setup: runs the "Flight Display-XXXX" hotspot + captive setup page, and keeps
//          retrying the old network in the background (only while no phone is joined,
//          because retries can move the radio's channel and drop the phone).
//          Old network returns -> Online. New credentials that work -> saved + restart.
#pragma once
#include <stdint.h>

enum class NetMode : uint8_t { Connecting, Online, Setup };

struct NetInfo {
  NetMode mode;
  char apSsid[33];     // setup hotspot name and password (shown on screen and in the QR code)
  char apPass[17];
  uint8_t apClients;   // phones joined to the hotspot
  bool joining;        // trying credentials from the setup page
  char message[72];    // one line of status for the screen and the page, may be empty
  char trying[33];     // the saved network it's connecting to, may be empty
  char ip[16];         // station IP when online
  bool manual;         // setup hotspot opened from the button (the saved network still works)
};

void netBegin();
void netLoop();
NetInfo netInfo();
uint32_t netVersion();  // changes whenever netInfo() would render differently

// Start trying new credentials (from the setup/settings page). On success they're saved
// and the device restarts; on failure the old network is resumed and `message` explains.
bool netJoin(const char* ssid, const char* pass);

// Open the setup hotspot on request (button), keeping the saved network: it stays
// up until closed, new Wi-Fi is saved, or MANUAL_SETUP_IDLE_MS passes with no phone.
void netOpenSetup();
// Close a hotspot opened with netOpenSetup() and go back to normal.
void netCloseSetup();
