#include "Systems/Engine.h"

#ifdef R2SEGA8_WINDOWS_GUI_SUBSYSTEM
#include <SDL3/SDL_main.h>
#endif

int main(int, char *[])
{
    R2SEGA8::Systems::Engine engine;
    return engine.run();
}