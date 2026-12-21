#include "FastForwardProcessor.h"
#ifdef _WIN32
#include <memory>
#include <new>
#include <windows.h>
#endif

namespace R2SEGA8::Systems
{
#ifdef _WIN32
    static ProcessorClasses availableClasses(const GROUP_AFFINITY &allowed) noexcept
    {
        DWORD size = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &size);
        if (!size)
            return {};
        std::unique_ptr<unsigned char[]> buffer(new (std::nothrow) unsigned char[size]);
        if (!buffer || !GetLogicalProcessorInformationEx(RelationProcessorCore,
                                                         reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.get()), &size))
            return {};

        ProcessorClasses classes;
        for (DWORD pos = 0; pos < size;)
        {
            const auto *record = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *>(buffer.get() + pos);
            if (!record->Size || record->Size > size - pos)
                return {};
            const auto &core = record->Processor;
            for (unsigned i = 0; i < core.GroupCount; ++i)
                if (core.GroupMask[i].Group == allowed.Group)
                    classes.add(core.EfficiencyClass, core.GroupMask[i].Mask & allowed.Mask);
            pos += record->Size;
        }
        return classes;
    }
#endif

    void FastForwardProcessor::setActive(bool active) noexcept
    {
#ifdef _WIN32
        if (active == changed_)
            return;
        const auto thread = GetCurrentThread();
        if (!active)
        {
            PROCESSOR_NUMBER previous{group_, previous_, 0};
            if (SetThreadIdealProcessorEx(thread, &previous, nullptr))
                changed_ = false;
            return;
        }
        GROUP_AFFINITY allowed{};
        PROCESSOR_NUMBER ideal{};
        if (!GetThreadGroupAffinity(thread, &allowed) || !GetThreadIdealProcessorEx(thread, &ideal) ||
            ideal.Group != allowed.Group || ideal.Number >= 64)
            return;
        const auto preferred = availableClasses(allowed).preferred();
        if (!preferred || (preferred & (std::uint64_t{1} << ideal.Number)))
            return;

        // Prefira o núcleo atual se já for rápido, sem fixar a afinidade da thread.
        PROCESSOR_NUMBER target{};
        GetCurrentProcessorNumberEx(&target);
        if (target.Group != allowed.Group || target.Number >= 64 ||
            !(preferred & (std::uint64_t{1} << target.Number)))
        {
            target = {allowed.Group, 0, 0};
            while (!(preferred & (std::uint64_t{1} << target.Number)))
                ++target.Number;
        }
        if (SetThreadIdealProcessorEx(thread, &target, &ideal))
        {
            group_ = ideal.Group;
            previous_ = ideal.Number;
            changed_ = true;
        }
#else
        (void)active;
#endif
    }
}