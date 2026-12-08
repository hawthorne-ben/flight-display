#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "Print.h"
#define PROGMEM
#define pgm_read_byte(a) (*(const uint8_t*)(a))
#define pgm_read_word(a) (*(const uint16_t*)(a))
#define pgm_read_dword(a) (*(const uint32_t*)(a))
#define pgm_read_pointer(a) (*(void* const*)(a))
typedef bool boolean;
#include <stdarg.h>
struct FakeSerial { void println(const char* s){ puts(s);} void printf(const char* f, ...){ va_list a; va_start(a,f); vprintf(f,a); va_end(a);} };
extern FakeSerial Serial;
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define radians(d) ((d)*M_PI/180.0)
struct String { const char* s=""; unsigned int length() const {return strlen(s);} const char* c_str() const {return s;} void toCharArray(char* b, unsigned int n) const { strncpy(b,s,n); } };
