#pragma once
#include "FileItem.g.h"

namespace winrt::Founder::implementation
{
    struct FileItem : FileItemT<FileItem>
    {
        FileItem() = default;

        hstring Name() const { return m_name; }
        void Name(hstring const& value);
        hstring DisplayName() const { return m_displayName; }

        hstring FullPath() const { return m_fullPath; }
        void FullPath(hstring const& value) { m_fullPath = value; Raise(L"FullPath"); }

        hstring Kind() const { return m_kind; }
        void Kind(hstring const& value) { m_kind = value; Raise(L"Kind"); }

        hstring SizeText() const { return m_sizeText; }
        void SizeText(hstring const& value) { m_sizeText = value; Raise(L"SizeText"); }

        hstring DateModifiedText() const { return m_dateModifiedText; }
        void DateModifiedText(hstring const& value) { m_dateModifiedText = value; Raise(L"DateModifiedText"); }

        hstring DateCreatedText() const { return m_dateCreatedText; }
        void DateCreatedText(hstring const& value) { m_dateCreatedText = value; Raise(L"DateCreatedText"); }

        hstring Extension() const { return m_extension; }
        void Extension(hstring const& value) { m_extension = value; }

        bool IsDirectory() const { return m_isDirectory; }
        void IsDirectory(bool value)
        {
            if (m_isDirectory != value)
            {
                m_isDirectory = value;
                Raise(L"IsDirectory");
                Raise(L"ChevronVisibility");
            }
        }

        bool IsHidden() const { return m_isHidden; }
        void IsHidden(bool value) { m_isHidden = value; }

        uint64_t SizeBytes() const { return m_sizeBytes; }
        void SizeBytes(uint64_t value) { m_sizeBytes = value; }

        int64_t ModifiedTicks() const { return m_modifiedTicks; }
        void ModifiedTicks(int64_t value) { m_modifiedTicks = value; }

        hstring IconGlyph() const { return m_iconGlyph; }
        void IconGlyph(hstring const& value) { m_iconGlyph = value; Raise(L"IconGlyph"); }

        hstring TagName() const { return m_tagName; }
        void TagName(hstring const& value) { m_tagName = value; Raise(L"TagName"); }

        hstring TagColorHex() const { return m_tagColorHex; }
        void TagColorHex(hstring const& value) { m_tagColorHex = value; Raise(L"TagColorHex"); }

        uint32_t TagTintArgb() const { return m_tagTintArgb; }
        void TagTintArgb(uint32_t value) { m_tagTintArgb = value; }

        bool HasTag() const { return m_hasTag; }
        void HasTag(bool value)
        {
            if (m_hasTag != value)
            {
                m_hasTag = value;
                Raise(L"HasTag");
                Raise(L"TagDotVisibility");
            }
        }

        winrt::Microsoft::UI::Xaml::Visibility TagDotVisibility() const
        {
            return m_hasTag ? winrt::Microsoft::UI::Xaml::Visibility::Visible : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }

        winrt::Microsoft::UI::Xaml::Media::Brush TagBrush() const { return m_tagBrush; }
        void TagBrush(winrt::Microsoft::UI::Xaml::Media::Brush const& value)
        {
            m_tagBrush = value;
            Raise(L"TagBrush");
        }

        winrt::Microsoft::UI::Xaml::Visibility TagDot1Visibility() const
        {
            return m_tagBrush1 ? winrt::Microsoft::UI::Xaml::Visibility::Visible : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }
        winrt::Microsoft::UI::Xaml::Visibility TagDot2Visibility() const
        {
            return m_tagBrush2 ? winrt::Microsoft::UI::Xaml::Visibility::Visible : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }
        winrt::Microsoft::UI::Xaml::Visibility TagDot3Visibility() const
        {
            return m_tagBrush3 ? winrt::Microsoft::UI::Xaml::Visibility::Visible : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }

        winrt::Microsoft::UI::Xaml::Media::Brush TagBrush1() const { return m_tagBrush1; }
        void TagBrush1(winrt::Microsoft::UI::Xaml::Media::Brush const& value)
        {
            m_tagBrush1 = value;
            Raise(L"TagBrush1");
            Raise(L"TagDot1Visibility");
        }

        winrt::Microsoft::UI::Xaml::Media::Brush TagBrush2() const { return m_tagBrush2; }
        void TagBrush2(winrt::Microsoft::UI::Xaml::Media::Brush const& value)
        {
            m_tagBrush2 = value;
            Raise(L"TagBrush2");
            Raise(L"TagDot2Visibility");
        }

        winrt::Microsoft::UI::Xaml::Media::Brush TagBrush3() const { return m_tagBrush3; }
        void TagBrush3(winrt::Microsoft::UI::Xaml::Media::Brush const& value)
        {
            m_tagBrush3 = value;
            Raise(L"TagBrush3");
            Raise(L"TagDot3Visibility");
        }

        winrt::Microsoft::UI::Xaml::Media::ImageSource Thumbnail() const { return m_thumbnail; }
        void Thumbnail(winrt::Microsoft::UI::Xaml::Media::ImageSource const& value)
        {
            m_thumbnail = value;
            if (value) m_thumbnailFailed = false;
            Raise(L"Thumbnail");
            Raise(L"HasThumbnail");
            Raise(L"ThumbnailVisibility");
            Raise(L"FallbackIconVisibility");
        }

        bool HasThumbnail() const { return m_thumbnail != nullptr; }

        bool ThumbnailFailed() const { return m_thumbnailFailed; }
        void ThumbnailFailed(bool value)
        {
            if (m_thumbnailFailed != value)
            {
                m_thumbnailFailed = value;
                Raise(L"ThumbnailFailed");
                Raise(L"FallbackIconVisibility");
            }
        }

        winrt::Microsoft::UI::Xaml::Visibility ThumbnailVisibility() const
        {
            return m_thumbnail != nullptr
                ? winrt::Microsoft::UI::Xaml::Visibility::Visible
                : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }

        // Only show fallback FontIcon if thumbnail decode explicitly failed (eliminates placeholder flash)
        winrt::Microsoft::UI::Xaml::Visibility FallbackIconVisibility() const
        {
            return (m_thumbnail == nullptr && m_thumbnailFailed)
                ? winrt::Microsoft::UI::Xaml::Visibility::Visible
                : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }

        bool IsSelected() const { return m_isSelected; }
        void IsSelected(bool value)
        {
            if (m_isSelected != value)
            {
                m_isSelected = value;
                Raise(L"IsSelected");
                Raise(L"IconSelectionOpacity");
                Raise(L"LabelSelectionOpacity");
                Raise(L"SelectedVisibility");
                Raise(L"UnselectedVisibility");
            }
        }

        double IconSelectionOpacity() const { return (m_isSelected || m_isDropTarget) ? 1.0 : 0.0; }
        double LabelSelectionOpacity() const { return m_isSelected ? 1.0 : 0.0; }

        winrt::Microsoft::UI::Xaml::Visibility SelectedVisibility() const
        {
            return m_isSelected
                ? winrt::Microsoft::UI::Xaml::Visibility::Visible
                : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }

        winrt::Microsoft::UI::Xaml::Visibility UnselectedVisibility() const
        {
            return m_isSelected
                ? winrt::Microsoft::UI::Xaml::Visibility::Collapsed
                : winrt::Microsoft::UI::Xaml::Visibility::Visible;
        }

        // In-place inline rename
        bool IsRenaming() const { return m_isRenaming; }
        void IsRenaming(bool value)
        {
            if (m_isRenaming != value)
            {
                m_isRenaming = value;
                Raise(L"IsRenaming");
                Raise(L"RenameBoxVisibility");
                Raise(L"NameLabelVisibility");
            }
        }

        hstring EditName() const { return m_editName; }
        void EditName(hstring const& value)
        {
            if (m_editName != value)
            {
                m_editName = value;
                Raise(L"EditName");
            }
        }

        winrt::Microsoft::UI::Xaml::Visibility RenameBoxVisibility() const
        {
            return m_isRenaming ? winrt::Microsoft::UI::Xaml::Visibility::Visible : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }

        winrt::Microsoft::UI::Xaml::Visibility NameLabelVisibility() const
        {
            return m_isRenaming ? winrt::Microsoft::UI::Xaml::Visibility::Collapsed : winrt::Microsoft::UI::Xaml::Visibility::Visible;
        }

        // Drop-target folder highlight
        bool IsDropTarget() const { return m_isDropTarget; }
        void IsDropTarget(bool value)
        {
            if (m_isDropTarget != value)
            {
                m_isDropTarget = value;
                Raise(L"IsDropTarget");
                Raise(L"DropTargetOpacity");
                Raise(L"IconSelectionOpacity");
            }
        }

        double DropTargetOpacity() const { return m_isDropTarget ? 1.0 : 0.0; }

        // List View expandable folder tree & alternating striping
        bool IsExpanded() const { return m_isExpanded; }
        void IsExpanded(bool value)
        {
            if (m_isExpanded != value)
            {
                m_isExpanded = value;
                Raise(L"IsExpanded");
                Raise(L"ChevronGlyph");
            }
        }

        hstring ChevronGlyph() const { return m_isExpanded ? L"\uE70D" : L"\uE76C"; }

        winrt::Microsoft::UI::Xaml::Visibility ChevronVisibility() const
        {
            return m_isDirectory ? winrt::Microsoft::UI::Xaml::Visibility::Visible : winrt::Microsoft::UI::Xaml::Visibility::Collapsed;
        }

        int32_t Depth() const { return m_depth; }
        void Depth(int32_t value)
        {
            if (m_depth != value)
            {
                m_depth = value;
                Raise(L"Depth");
                Raise(L"IndentMargin");
            }
        }

        winrt::Microsoft::UI::Xaml::Thickness IndentMargin() const
        {
            return winrt::Microsoft::UI::Xaml::Thickness{ static_cast<double>(m_depth * 18), 0.0, 0.0, 0.0 };
        }

        bool IsAlternateRow() const { return m_isAlternateRow; }
        void IsAlternateRow(bool value)
        {
            if (m_isAlternateRow != value)
            {
                m_isAlternateRow = value;
                Raise(L"IsAlternateRow");
                Raise(L"RowStripeOpacity");
            }
        }

        double RowStripeOpacity() const { return m_isAlternateRow ? 1.0 : 0.0; }

        winrt::event_token PropertyChanged(winrt::Microsoft::UI::Xaml::Data::PropertyChangedEventHandler const& handler)
        {
            return m_propertyChanged.add(handler);
        }
        void PropertyChanged(winrt::event_token const& token) noexcept
        {
            m_propertyChanged.remove(token);
        }

    private:
        void Raise(wchar_t const* name)
        {
            m_propertyChanged(*this, winrt::Microsoft::UI::Xaml::Data::PropertyChangedEventArgs(name));
        }

        hstring m_name;
        hstring m_displayName;
        hstring m_fullPath;
        hstring m_kind;
        hstring m_sizeText;
        hstring m_dateModifiedText;
        hstring m_dateCreatedText;
        hstring m_extension;
        bool m_isDirectory{ false };
        bool m_isHidden{ false };
        uint64_t m_sizeBytes{ 0 };
        int64_t m_modifiedTicks{ 0 };
        hstring m_iconGlyph{ L"\uE7C3" };
        hstring m_tagName;
        hstring m_tagColorHex;
        uint32_t m_tagTintArgb{ 0 };
        bool m_hasTag{ false };
        winrt::Microsoft::UI::Xaml::Media::Brush m_tagBrush{ nullptr };
        Microsoft::UI::Xaml::Media::Brush m_tagBrush1{ nullptr };
        Microsoft::UI::Xaml::Media::Brush m_tagBrush2{ nullptr };
        Microsoft::UI::Xaml::Media::Brush m_tagBrush3{ nullptr };
        winrt::Microsoft::UI::Xaml::Media::ImageSource m_thumbnail{ nullptr };
        bool m_thumbnailFailed{ false };
        bool m_isSelected{ false };
        bool m_isRenaming{ false };
        hstring m_editName;
        bool m_isDropTarget{ false };
        bool m_isExpanded{ false };
        int32_t m_depth{ 0 };
        bool m_isAlternateRow{ false };
        winrt::event<winrt::Microsoft::UI::Xaml::Data::PropertyChangedEventHandler> m_propertyChanged;
    };
}

namespace winrt::Founder::factory_implementation
{
    struct FileItem : FileItemT<FileItem, implementation::FileItem> {};
}
