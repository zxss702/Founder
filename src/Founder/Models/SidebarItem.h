#pragma once
#include "SidebarItem.g.h"

namespace winrt::Founder::implementation
{
    struct SidebarItem : SidebarItemT<SidebarItem>
    {
        SidebarItem() = default;

        hstring Title() const { return m_title; }
        void Title(hstring const& value) { m_title = value; }

        hstring Path() const { return m_path; }
        void Path(hstring const& value) { m_path = value; }

        hstring IconGlyph() const { return m_iconGlyph; }
        void IconGlyph(hstring const& value) { m_iconGlyph = value; }

        hstring Section() const { return m_section; }
        void Section(hstring const& value) { m_section = value; }

        hstring TagColorHex() const { return m_tagColorHex; }
        void TagColorHex(hstring const& value) { m_tagColorHex = value; }

        bool IsTag() const { return m_isTag; }
        void IsTag(bool value) { m_isTag = value; }

        bool IsPinned() const { return m_isPinned; }
        void IsPinned(bool value) { m_isPinned = value; }

        hstring Subtitle() const { return m_subtitle; }
        void Subtitle(hstring const& value) { m_subtitle = value; }

        bool CanEject() const { return m_canEject; }
        void CanEject(bool value) { m_canEject = value; }

        winrt::Microsoft::UI::Xaml::Visibility EjectVisibility() const
        {
            return m_canEject ? winrt::Microsoft::UI::Xaml::Visibility::Visible : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }

    private:
        hstring m_title;
        hstring m_path;
        hstring m_iconGlyph{ L"\uE8B7" };
        hstring m_section;
        hstring m_tagColorHex{ L"#0078D4" };
        bool m_isTag{ false };
        bool m_isPinned{ false };
        hstring m_subtitle;
        bool m_canEject{ false };
    };
}

namespace winrt::Founder::factory_implementation
{
    struct SidebarItem : SidebarItemT<SidebarItem, implementation::SidebarItem> {};
}
