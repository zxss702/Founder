#include "pch.h"
#include "FluentMotion.h"

using namespace winrt;
using namespace winrt::Microsoft::UI::Composition;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Hosting;
using namespace winrt::Windows::Foundation::Numerics;

namespace FounderCore
{
    namespace
    {
        CubicBezierEasingFunction MakeFluentDecelerate(Compositor const& c)
        {
            // Windows 11 Fluent decelerate curve (0.1, 0.9, 0.2, 1.0)
            return c.CreateCubicBezierEasingFunction(float2{ 0.1f, 0.9f }, float2{ 0.2f, 1.0f });
        }
    }

    bool FluentMotion::AreAnimationsEnabled()
    {
        try
        {
            winrt::Windows::UI::ViewManagement::UISettings uiSettings;
            return uiSettings.AnimationsEnabled();
        }
        catch (...)
        {
            return true;
        }
    }

    void FluentMotion::AnimateQuickLookOpen(UIElement const& element)
    {
        if (!element || !AreAnimationsEnabled()) return;
        try
        {
            auto visual = ElementCompositionPreview::GetElementVisual(element);
            auto compositor = visual.Compositor();
            auto ease = MakeFluentDecelerate(compositor);

            // Center point for scale zoom
            if (auto fe = element.try_as<FrameworkElement>())
            {
                float w = static_cast<float>(fe.ActualWidth() > 0 ? fe.ActualWidth() : 860.0);
                float h = static_cast<float>(fe.ActualHeight() > 0 ? fe.ActualHeight() : 620.0);
                visual.CenterPoint(float3{ w * 0.5f, h * 0.5f, 0.0f });
            }

            auto scaleAnim = compositor.CreateVector3KeyFrameAnimation();
            scaleAnim.InsertKeyFrame(0.0f, float3{ 0.92f, 0.92f, 1.0f });
            scaleAnim.InsertKeyFrame(1.0f, float3{ 1.0f, 1.0f, 1.0f }, ease);
            scaleAnim.Duration(std::chrono::milliseconds(160));

            auto opacityAnim = compositor.CreateScalarKeyFrameAnimation();
            opacityAnim.InsertKeyFrame(0.0f, 0.0f);
            opacityAnim.InsertKeyFrame(1.0f, 1.0f, ease);
            opacityAnim.Duration(std::chrono::milliseconds(150));

            visual.StartAnimation(L"Scale", scaleAnim);
            visual.StartAnimation(L"Opacity", opacityAnim);
        }
        catch (...) {}
    }

    void FluentMotion::AnimateCrossFade(UIElement const& element, int durationMs)
    {
        if (!element || !AreAnimationsEnabled()) return;
        try
        {
            auto visual = ElementCompositionPreview::GetElementVisual(element);
            auto compositor = visual.Compositor();
            auto ease = MakeFluentDecelerate(compositor);

            auto opacityAnim = compositor.CreateScalarKeyFrameAnimation();
            opacityAnim.InsertKeyFrame(0.0f, 0.25f);
            opacityAnim.InsertKeyFrame(1.0f, 1.0f, ease);
            opacityAnim.Duration(std::chrono::milliseconds(durationMs));

            visual.StartAnimation(L"Opacity", opacityAnim);
        }
        catch (...) {}
    }

    void FluentMotion::AnimateViewEntrance(UIElement const& element, float offsetY, int durationMs)
    {
        if (!element || !AreAnimationsEnabled()) return;
        try
        {
            ElementCompositionPreview::SetIsTranslationEnabled(element, true);
            auto visual = ElementCompositionPreview::GetElementVisual(element);
            auto compositor = visual.Compositor();
            auto ease = MakeFluentDecelerate(compositor);

            auto slideAnim = compositor.CreateVector3KeyFrameAnimation();
            slideAnim.InsertKeyFrame(0.0f, float3{ 0.0f, offsetY, 0.0f });
            slideAnim.InsertKeyFrame(1.0f, float3{ 0.0f, 0.0f, 0.0f }, ease);
            slideAnim.Duration(std::chrono::milliseconds(durationMs));

            auto opacityAnim = compositor.CreateScalarKeyFrameAnimation();
            opacityAnim.InsertKeyFrame(0.0f, 0.35f);
            opacityAnim.InsertKeyFrame(1.0f, 1.0f, ease);
            opacityAnim.Duration(std::chrono::milliseconds(durationMs));

            visual.StartAnimation(L"Translation", slideAnim);
            visual.StartAnimation(L"Opacity", opacityAnim);
        }
        catch (...) {}
    }

    void FluentMotion::AnimateSlideInHorizontal(UIElement const& element, float fromOffsetX, int durationMs)
    {
        if (!element || !AreAnimationsEnabled()) return;
        try
        {
            ElementCompositionPreview::SetIsTranslationEnabled(element, true);
            auto visual = ElementCompositionPreview::GetElementVisual(element);
            auto compositor = visual.Compositor();
            auto ease = MakeFluentDecelerate(compositor);

            auto slideAnim = compositor.CreateVector3KeyFrameAnimation();
            slideAnim.InsertKeyFrame(0.0f, float3{ fromOffsetX, 0.0f, 0.0f });
            slideAnim.InsertKeyFrame(1.0f, float3{ 0.0f, 0.0f, 0.0f }, ease);
            slideAnim.Duration(std::chrono::milliseconds(durationMs));

            auto opacityAnim = compositor.CreateScalarKeyFrameAnimation();
            opacityAnim.InsertKeyFrame(0.0f, 0.0f);
            opacityAnim.InsertKeyFrame(1.0f, 1.0f, ease);
            opacityAnim.Duration(std::chrono::milliseconds(durationMs));

            visual.StartAnimation(L"Translation", slideAnim);
            visual.StartAnimation(L"Opacity", opacityAnim);
        }
        catch (...) {}
    }
}
