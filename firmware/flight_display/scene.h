// The sky panel, stylised: always above the clouds. A banded sky with the sun
// or moon and stars, Mount Rainier and its foothills standing in a cloud sea that runs
// out to the horizon in true perspective and streams back past the plane along its track. The camera is
// the one the aircraft sprites were drawn from (12 degrees down, the plane
// heading toward the viewer's lower right), so plane and scenery agree.
//
// Two things vary: the time of day (palette, from the sun's elevation) and how full
// the cloud sea is, from the real cloud cover. Through the gaps is a made-up Puget
// Sound, not the ground actually below; there are always a few clouds. After dark the plane's lights come on: wingtips,
// strobes and a red beacon.
//
// The aircraft is a pre-drawn sprite per type and livery (tools/sprites, on the
// filesystem in /sprites), drawn at one sprite pixel per 2x2 screen block.
#pragma once
#include <stdint.h>

#include "planes.h"

// Load the sprites into memory. Call after logosBegin() (it mounts the filesystem).
void sceneBegin();
// Print any sprite on the SD card that differs from the filesystem's index (takes ~10 s).
void sceneCheckSprites();

// A dark glass panel over the scene (the text card): x, y, w, h in screen pixels
// (even), corner radius r, darkened 75% toward bg. w = 0 for none.
void sceneSetGlass(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t bg);
// Night tint for the scene as it goes out: green and blue lookup tables (64 and
// 32 entries), or null for none. Cheaper than tinting the screen afterwards.
void sceneSetTint(const uint8_t* g, const uint8_t* b);

// The plane moved along its own track, in deck units from where it sits: + toward
// the camera (flying past, off the lower right), - back toward the horizon. While
// nonzero sceneDraw leaves the plane out, and sceneDrawFlyer draws it over
// everything else (the card included), in perspective. 0 = in its place.
void sceneSetFly(float s);
// Where the flying plane is, screen pixels, and whether any of it is on screen.
bool sceneDrawFlyer(uint16_t* fb, int16_t fbW, int16_t fbH);

// The moon's phase for the next sceneDraw: 0 new, 90 first quarter, 180 full, 270 last quarter.
void sceneSetMoon(float deg);

// Draw the panel into fb (stride fbW), w x h from the top-left, with the plane and
// the centre of view at column planeX. With a typeCode
// (may be "") the plane is drawn too: the best sprite for the type and operator
// (ICAO airline code, may be ""), falling back to the type's white airframe, then
// to one for its family. cloudCover is 0-100, or -1 if unknown. speedKt sets how fast the clouds go by (0: a slow drift).
void sceneDraw(uint16_t* fb, int16_t fbW, int16_t w, int16_t h, int16_t planeX, float sunElevDeg, int cloudCover, uint32_t nowMs,
               float speedKt, const char* typeCode, const char* operatorIcao, PlaneFamily family);
