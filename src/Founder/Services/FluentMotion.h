#pragma once
#include <winrt/Microsoft.UI.Xaml.h>

namespace FounderCore
{
    class FluentMotion
    {
    public:
        static bool AreAnimationsEnabled();

        // Quick Look open: smooth Fluent GPU scale (0.94 -> 1.0) + opacity (0 -> 1)
        static void AnimateQuickLookOpen(winrt::Microsoft::UI::Xaml::UIElement const& element);

        // Subtle cross-fade for Quick Look arrow-key switch, Gallery stage, TabBar, PathBar
        static void AnimateCrossFade(winrt::Microsoft::UI::Xaml::UIElement const& element, int durationMs = 140);

        // View switch / folder navigation entrance: subtle vertical slide + fade
        static void AnimateViewEntrance(winrt::Microsoft::UI::Xaml::UIElement const& element, float offsetY = 10.0f, int durationMs = 165);

        // Miller Column cascade / Sidebar slide-in: smooth horizontal offset + fade
        static void AnimateSlideInHorizontal(winrt::Microsoft::UI::Xaml::UIElement const& element, float fromOffsetX = 24.0f, int durationMs = 190);
    };
}
