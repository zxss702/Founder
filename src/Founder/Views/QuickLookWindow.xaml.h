#pragma once
#include "QuickLookWindow.g.h"
#include <functional>
#include <optional>
#include <atomic>
#include <memory>
#include <string>

namespace winrt::Founder::implementation
{
    struct QuickLookWindow : QuickLookWindowT<QuickLookWindow>
    {
        QuickLookWindow();
        ~QuickLookWindow();

        void ShowForPath(
            std::wstring const& filePath,
            HWND ownerHwnd,
            std::function<void(int)> onStepCallback,
            std::function<void()> onHiddenCallback,
            std::optional<RECT> originRect = std::nullopt);
        void UpdatePath(std::wstring const& filePath);
        void HideQuickLook();
        void ForceClose();
        void ApplyLocalization();
        bool IsOpen() const { return m_isOpen; }
        std::wstring CurrentPath() const { return m_filePath; }

        void OnOpenWithClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnShareClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnMaximizeCaptionClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnCloseCaptionClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnTitleBarPointerPressed(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnTitleBarDoubleTapped(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);
        void OnRootPreviewKeyDown(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e);
        void OnImageViewerSizeChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::SizeChangedEventArgs const&);
        void OnImageDoubleTapped(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);
        void OnImagePointerWheelChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnMediaHostSizeChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::SizeChangedEventArgs const&);

    private:
        enum class ContentMode
        {
            Image,
            Media,
            Markdown,
            Text,
            Pdf,
            Docx,
            Spreadsheet,
            Pptx,
            Folder,
            Fallback
        };

        void ConfigureCaptionPresenter();
        void UpdateMaximizeGlyph();
        void UpdateImageFitBounds();
        void UpdateVideoFitBounds();
        void ApplyVideoDimensions(uint32_t vw, uint32_t vh, bool resizeWindow);
        void LoadPathContent(std::wstring const& filePath, bool resizeWindow);
        winrt::fire_and_forget LoadPdfAsync(std::wstring filePath, uint64_t gen);
        winrt::fire_and_forget LoadVideoDimensionsAsync(std::wstring filePath, uint64_t gen);
        void LoadMarkdownContent(std::wstring const& filePath);
        void LoadDocxAsync(std::wstring filePath, uint64_t gen);
        void LoadSpreadsheetAsync(std::wstring filePath, std::wstring ext, uint64_t gen);
        void LoadPptxAsync(std::wstring filePath, uint64_t gen);
        void PositionAndSizeWindow(float desiredWDip, float desiredHDip, float minWDip = 460.0f, float minHDip = 320.0f);
        void StopMedia();
        void CancelFolderStats();
        HWND GetHwnd() const;

        bool m_isOpen{ false };
        bool m_forceClose{ false };
        bool m_isDirectory{ false };
        ContentMode m_mode{ ContentMode::Fallback };
        HWND m_ownerHwnd{ nullptr };
        std::wstring m_filePath;
        std::function<void(int)> m_onStep;
        std::function<void()> m_onHidden;
        std::shared_ptr<std::atomic<bool>> m_statsCancel;
        uint64_t m_loadGeneration{ 0 };
        bool m_isVideoMedia{ false };
        double m_videoNaturalW{ 0.0 };
        double m_videoNaturalH{ 0.0 };
        winrt::event_token m_mediaOpenedToken{};
    };
}

namespace winrt::Founder::factory_implementation
{
    struct QuickLookWindow : QuickLookWindowT<QuickLookWindow, implementation::QuickLookWindow> {};
}
