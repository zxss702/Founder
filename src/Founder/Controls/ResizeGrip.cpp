#include "pch.h"
#include "ResizeGrip.h"
#include "ResizeGrip.g.cpp"

namespace winrt::Founder::implementation
{
    ResizeGrip::ResizeGrip()
    {
        ProtectedCursor(winrt::Microsoft::UI::Input::InputSystemCursor::Create(
            winrt::Microsoft::UI::Input::InputSystemCursorShape::SizeWestEast));
    }
}
