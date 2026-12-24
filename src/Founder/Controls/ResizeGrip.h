#pragma once
#include "ResizeGrip.g.h"

namespace winrt::Founder::implementation
{
    struct ResizeGrip : ResizeGripT<ResizeGrip>
    {
        ResizeGrip();
    };
}

namespace winrt::Founder::factory_implementation
{
    struct ResizeGrip : ResizeGripT<ResizeGrip, implementation::ResizeGrip> {};
}
