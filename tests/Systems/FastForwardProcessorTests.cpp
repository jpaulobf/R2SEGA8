#include "Systems/FastForwardProcessor.h"
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

int main()
{
    using namespace R2SEGA8::Systems;
    ProcessorClasses cpu;
    cpu.add(0, 3);
    cpu.add(0, 12);
    cpu.add(1, 0);
    if (cpu.preferred())
        throw std::runtime_error("Single class or restricted affinity");
    cpu.add(1, 16);
    cpu.add(2, 32);
    cpu.add(2, 64);
    if (cpu.preferred() != 96)
        throw std::runtime_error("Multiple performance classes");
    ProcessorClasses uniform;
    uniform.add(2, 255);
    if (uniform.preferred())
        throw std::runtime_error("Uniform nonzero class");

#ifdef _WIN32
    PROCESSOR_NUMBER before{}, after{};
    GROUP_AFFINITY original{}, current{};
    const auto thread = GetCurrentThread();
    if (!GetThreadIdealProcessorEx(thread, &before) || !GetThreadGroupAffinity(thread, &original))
        throw std::runtime_error("Cannot query thread");
#endif
    for (bool explicitStop : {true, false})
    {
        {
            FastForwardProcessor hint;
            hint.setActive(true);
            hint.setActive(true);
#ifdef _WIN32
            if (!GetThreadGroupAffinity(thread, &current) || current.Mask != original.Mask || current.Group != original.Group)
                throw std::runtime_error("Affinity changed");
#endif
            if (explicitStop)
                hint.setActive(false);
        }
#ifdef _WIN32
        if (!GetThreadIdealProcessorEx(thread, &after) || after.Number != before.Number || after.Group != before.Group)
            throw std::runtime_error("Previous processor not restored");
#endif
    }
}