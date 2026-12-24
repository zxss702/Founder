#pragma once
#include "GetInfoWindow.g.h"
#include <vector>

namespace winrt::Founder::implementation
{
    struct GetInfoWindow : GetInfoWindowT<GetInfoWindow>
    {
        GetInfoWindow();
        ~GetInfoWindow();

        void ApplyLocalization();
        void LoadFile(std::wstring const& filePath);
        std::wstring FilePath() const { return m_filePath; }

        void OnAddTagInputKeyDown(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e);
        void OnTagPickerFlyoutOpening(winrt::Windows::Foundation::IInspectable const& sender, winrt::Windows::Foundation::IInspectable const& e);
        void OnOpenWithComboChanged(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const& e);
        void OnChangeAllOpenWithClick(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnAttributesCheckClick(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnNameEditKeyDown(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e);
        void OnNameEditLostFocus(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnNativePropertiesClick(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnToggleSectionClick(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);

    private:
        void RefreshTagPills();
        void PopulateOpenWithHandlers(std::wstring const& defaultAppName);
        void CommitRename();
        void AutoFitWindowHeight();
        void StartLiveMetadataTimer();
        void StopLiveMetadataTimer();
        void RefreshFolderStatsAsync();

        std::wstring m_filePath;
        std::wstring m_originalName;
        std::vector<winrt::com_ptr<IAssocHandler>> m_openWithHandlers;
        size_t m_settingsSubId{ 0 };
        bool m_loading{ false };
        bool m_isVirtual{ false };
        bool m_isDirectory{ false };
        uint64_t m_lastModifiedTicks{ 0 };
        uint64_t m_lastSizeBytes{ 0 };
        std::atomic<bool> m_cancelSize{ false };
        std::atomic<bool> m_statsBusy{ false };
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_liveTimer{ nullptr };
    };
}

namespace winrt::Founder::factory_implementation
{
    struct GetInfoWindow : GetInfoWindowT<GetInfoWindow, implementation::GetInfoWindow> {};
}
