// Night color (features/night_colour.h), offline: the asserts of NightColour::SelfTest. Read-only, prints one line.
#undef NDEBUG
#define NIGHT_COLOUR_SELF_TEST
#include <cstdio>
#include "features/night_colour.h"

int main() {
    NightColour::SelfTest();
    std::puts("night colour: ok");
    return 0;
}
