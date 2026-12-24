#include "pch.h"
#include "SettingsWindow.xaml.h"
#include "SettingsWindow.g.cpp"
#include "SettingsStore.h"
#include "I18n.h"
#include "SystemIntegration.h"
#include "WindowManager.h"
#include "FileSystemService.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Media;
using namespace Microsoft::UI::Xaml::Shapes;
using namespace Microsoft::UI::Windowing;

namespace winrt::Founder::implementation
{
    namespace
    {
        constexpr UINT_PTR kMinSizeSubclassId = 0x53455454;

        Windows::UI::Color ParseHexColor(std::wstring const& hex)
        {
            if (hex.size() == 7 && hex[0] == L'#')
            {
                auto r = static_cast<uint8_t>(std::wcstoul(hex.substr(1, 2).c_str(), nullptr, 16));
                auto g = static_cast<uint8_t>(std::wcstoul(hex.substr(3, 2).c_str(), nullptr, 16));
                auto b = static_cast<uint8_t>(std::wcstoul(hex.substr(5, 2).c_str(), nullptr, 16));
                return Windows::UI::ColorHelper::FromArgb(255, r, g, b);
            }
            return Windows::UI::ColorHelper::FromArgb(255, 10, 132, 255);
        }
    }

    LRESULT CALLBACK SettingsWindow::MinSizeSubclassProc(
        HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
    {
        if (msg == WM_GETMINMAXINFO)
        {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            UINT dpi = GetDpiForWindow(hwnd);
            int hDip = dwRefData ? *reinterpret_cast<int*>(dwRefData) : 390;
            int fx = MulDiv(460, dpi, 96);
            int fy = MulDiv(hDip, dpi, 96);
            mmi->ptMinTrackSize.x = fx;
            mmi->ptMinTrackSize.y = fy;
            mmi->ptMaxTrackSize.x = fx;
            mmi->ptMaxTrackSize.y = fy;
            return 0;
        }
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, MinSizeSubclassProc, uIdSubclass);
        }
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    SettingsWindow::SettingsWindow()
    {
        InitializeComponent();
        RootGrid().RequestedTheme(ElementTheme::Default);

        ExtendsContentIntoTitleBar(false);
        Title(::FounderCore::I18n::HTr(L"Founder 设置", L"Founder Settings"));

        if (Microsoft::UI::Composition::SystemBackdrops::MicaController::IsSupported())
        {
            MicaBackdrop mica;
            mica.Kind(Microsoft::UI::Composition::SystemBackdrops::MicaKind::Base);
            SystemBackdrop(mica);
        }

        auto appWin = AppWindow();
        if (auto presenter = appWin.Presenter().try_as<OverlappedPresenter>())
        {
            presenter.IsResizable(false);
            presenter.IsMaximizable(false);
            presenter.IsMinimizable(false);
        }

        m_hwnd = GetHwnd();
        ::FounderCore::WindowManager::ApplyAppIcon(m_hwnd, appWin);
        m_targetHeightDip = 460;
        UINT dpi = m_hwnd ? GetDpiForWindow(m_hwnd) : 96;
        int physW = MulDiv(460, dpi, 96);
        int physH = MulDiv(m_targetHeightDip, dpi, 96);
        appWin.Resize({ physW, physH });

        if (m_hwnd)
        {
            SetWindowSubclass(m_hwnd, MinSizeSubclassProc, kMinSizeSubclassId, reinterpret_cast<DWORD_PTR>(&m_targetHeightDip));
        }

        if (auto area = DisplayArea::GetFromWindowId(appWin.Id(), DisplayAreaFallback::Primary))
        {
            auto wa = area.WorkArea();
            appWin.Move({ wa.X + (wa.Width - physW) / 2, wa.Y + (wa.Height - physH) / 2 });
        }

        Closed([this](auto&&, auto&&)
        {
            if (m_hwnd)
            {
                RemoveWindowSubclass(m_hwnd, MinSizeSubclassProc, kMinSizeSubclassId);
                m_hwnd = nullptr;
            }
            ::FounderCore::WindowManager::Instance().OnSettingsWindowClosed();
        });

        LoadFromSettings();
        ApplyLocalization();
    }

    SettingsWindow::~SettingsWindow()
    {
        if (m_hwnd)
        {
            RemoveWindowSubclass(m_hwnd, MinSizeSubclassProc, kMinSizeSubclassId);
            m_hwnd = nullptr;
        }
    }

    HWND SettingsWindow::GetHwnd() const
    {
        HWND hwnd = nullptr;
        if (auto native = this->try_as<::IWindowNative>()) native->get_WindowHandle(&hwnd);
        return hwnd;
    }

    void SettingsWindow::LoadFromSettings()
    {
        m_loading = true;
        auto const& s = ::FounderCore::SettingsStore::Instance().Get();
        if (NewWindowFolderCombo().Items().Size() > 0)
        {
            std::wstring hp = ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Profile);
            std::wstring leaf = std::filesystem::path(hp).filename().wstring();
            if (!leaf.empty())
                if (auto ci = NewWindowFolderCombo().Items().GetAt(0).try_as<ComboBoxItem>()) ci.Content(box_value(leaf));
        }

        // General
        int folderIdx = 0;
        if (s.newWindowFolder == L"RECENTS") folderIdx = 1;
        else if (s.newWindowFolder == L"DESKTOP") folderIdx = 2;
        else if (s.newWindowFolder == L"DOWNLOADS") folderIdx = 3;
        else if (s.newWindowFolder == L"DOCUMENTS") folderIdx = 4;
        else if (s.newWindowFolder == L"THIS_PC") folderIdx = 5;
        NewWindowFolderCombo().SelectedIndex(folderIdx);

        int langIdx = 0;
        if (s.language == L"en-US") langIdx = 1;
        else if (s.language == L"zh-CN") langIdx = 2;
        LanguageCombo().SelectedIndex(langIdx);

        ChkShowPathBar().IsChecked(s.showPathBar);
        ChkShowHidden().IsChecked(s.showHiddenFiles || s.showDotFiles);
        CheckDefaultFileManager().IsChecked(::FounderCore::SystemIntegration::IsFounderDefaultForFolders());

        // Tags
        ToggleTintFolders().IsOn(s.tintFoldersByTag);
        RebuildTagsList();
        RebuildFavoriteTagsBar();

        // Sidebar
        ChkSbRecents().IsChecked(s.showRecents);
        ChkSbApplications().IsChecked(s.showApplications);
        ChkSbDesktop().IsChecked(s.showDesktop);
        ChkSbDocuments().IsChecked(s.showDocuments);
        ChkSbDownloads().IsChecked(s.showDownloads);
        ChkSbVideos().IsChecked(s.showVideos);
        ChkSbMusic().IsChecked(s.showMusic);
        ChkSbPictures().IsChecked(s.showPictures);
        ChkSbHome().IsChecked(s.showHome);
        ChkSbThisPC().IsChecked(s.showThisPC);
        ChkSbLocalDisks().IsChecked(s.showLocalDisks);
        ChkSbExternalDisks().IsChecked(s.showExternalDisks);
        ChkSbNetwork().IsChecked(s.showNetwork);
        ChkSbRecycleBin().IsChecked(s.showRecycleBin);
        ChkSbTags().IsChecked(s.showTagsSection);

        // Advanced
        ChkShowExtensions().IsChecked(s.showFileExtensions);
        ChkWarnExtChange().IsChecked(s.warnOnExtensionChange);
        ChkWarnEmptyTrash().IsChecked(s.warnBeforeEmptyTrash);
        ChkKeepFoldersOnTop().IsChecked(s.keepFoldersOnTop);
        SearchScopeCombo().SelectedIndex(std::clamp(s.searchScope, 0, 2));

        m_loading = false;
    }

    void SettingsWindow::RebuildTagsList()
    {
        auto prevSel = TagsListView().SelectedIndex();
        TagsListView().Items().Clear();
        struct TagColorOpt { const wchar_t* name; const wchar_t* hex; };
        static const TagColorOpt kTagColors[] = {
            { L"红色", L"#FF453A" },
            { L"橙色", L"#FF9F0A" },
            { L"黄色", L"#FFD60A" },
            { L"绿色", L"#30D158" },
            { L"蓝色", L"#0A84FF" },
            { L"紫色", L"#BF5AF2" },
            { L"灰色", L"#8E8E93" },
        };
        auto& store = ::FounderCore::SettingsStore::Instance();
        auto const& defs = store.TagDefinitions();
        for (size_t i = 0; i < defs.size(); ++i)
        {
            auto const& td = defs[i];
            std::wstring tagName = td.name;
            bool isFav = store.IsFavoriteTag(tagName);

            Grid row;
            row.ColumnSpacing(8);
            row.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));

            ColumnDefinition c0, c1, c2;
            c0.Width(GridLengthHelper::Auto());
            c1.Width(GridLengthHelper::Auto());
            c2.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            row.ColumnDefinitions().Append(c0);
            row.ColumnDefinitions().Append(c1);
            row.ColumnDefinitions().Append(c2);

            // Clickable colored dot -> clean macOS color picker flyout
            Button dotBtn;
            dotBtn.Width(20);
            dotBtn.Height(20);
            dotBtn.Padding({ 0 });
            dotBtn.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
            dotBtn.BorderThickness({ 0 });
            dotBtn.VerticalAlignment(VerticalAlignment::Center);
            ToolTipService::SetToolTip(dotBtn, box_value(::FounderCore::I18n::HTr(L"点击更改颜色", L"Click to change color")));
            winrt::Microsoft::UI::Xaml::Shapes::Ellipse dot;
            dot.Width(12);
            dot.Height(12);
            dot.Fill(SolidColorBrush(ParseHexColor(td.colorHex)));
            dotBtn.Content(dot);

            Flyout colorFlyout;
            StackPanel swatches;
            swatches.Orientation(Orientation::Horizontal);
            swatches.Spacing(6);
            for (auto const& opt : kTagColors)
            {
                std::wstring hexStr = opt.hex;
                Button sb;
                sb.Width(20);
                sb.Height(20);
                sb.Padding({ 0 });
                sb.CornerRadius({ 10, 10, 10, 10 });
                sb.BorderThickness({ 1 });
                sb.Background(SolidColorBrush(ParseHexColor(hexStr)));
                ToolTipService::SetToolTip(sb, box_value(opt.name));
                sb.Click([this, i, hexStr, colorFlyout](auto&&, auto&&)
                {
                    auto& st = ::FounderCore::SettingsStore::Instance();
                    auto const& cur = st.TagDefinitions();
                    if (i < cur.size())
                    {
                        st.UpdateTag(i, cur[i].name, hexStr, cur[i].showInSidebar, st.IsFavoriteTag(cur[i].name));
                        colorFlyout.Hide();
                        RebuildTagsList();
                        RebuildFavoriteTagsBar();
                    }
                });
                swatches.Children().Append(sb);
            }
            colorFlyout.Content(swatches);
            dotBtn.Flyout(colorFlyout);

            CheckBox cb;
            cb.MinWidth(0);
            cb.IsChecked(td.showInSidebar);
            cb.VerticalAlignment(VerticalAlignment::Center);
            ToolTipService::SetToolTip(cb, box_value(::FounderCore::I18n::HTr(L"在边栏中显示", L"Show in sidebar")));
            cb.Click([i](IInspectable const& s, RoutedEventArgs const&)
            {
                bool checked = s.as<CheckBox>().IsChecked().GetBoolean();
                ::FounderCore::SettingsStore::Instance().SetTagShowInSidebar(i, checked);
            });

            // macOS Finder order: checkbox | color dot | tag name
            Grid::SetColumn(cb, 0);
            Grid::SetColumn(dotBtn, 1);

            if (m_renamingTagIndex == static_cast<int>(i))
            {
                TextBox tb;
                tb.Text(td.name);
                tb.FontSize(13);
                tb.Padding({ 4, 2, 4, 2 });
                tb.MinHeight(24);
                tb.VerticalAlignment(VerticalAlignment::Center);
                tb.Loaded([tb](auto&&, auto&&)
                {
                    tb.Focus(FocusState::Programmatic);
                    tb.SelectAll();
                });
                auto commit = [this, i, tb]()
                {
                    if (m_renamingTagIndex != static_cast<int>(i)) return;
                    m_renamingTagIndex = -1;
                    std::wstring newName = tb.Text().c_str();
                    auto& st = ::FounderCore::SettingsStore::Instance();
                    auto const& cur = st.TagDefinitions();
                    if (!newName.empty() && i < cur.size())
                        st.UpdateTag(i, newName, cur[i].colorHex, cur[i].showInSidebar, st.IsFavoriteTag(cur[i].name));
                    RebuildTagsList();
                    RebuildFavoriteTagsBar();
                };
                tb.KeyDown([this, commit](auto&&, Input::KeyRoutedEventArgs const& e)
                {
                    if (e.Key() == Windows::System::VirtualKey::Enter)
                    {
                        e.Handled(true);
                        commit();
                    }
                    else if (e.Key() == Windows::System::VirtualKey::Escape)
                    {
                        e.Handled(true);
                        m_renamingTagIndex = -1;
                        RebuildTagsList();
                    }
                });
                tb.LostFocus([commit](auto&&, auto&&) { commit(); });
                Grid::SetColumn(tb, 2);
                row.Children().Append(cb);
                row.Children().Append(dotBtn);
                row.Children().Append(tb);
            }
            else
            {
                TextBlock name;
                name.Text(td.name);
                name.FontSize(13);
                name.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetColumn(name, 2);

                row.DoubleTapped([this, i](auto&&, Input::DoubleTappedRoutedEventArgs const& e)
                {
                    e.Handled(true);
                    m_renamingTagIndex = static_cast<int>(i);
                    RebuildTagsList();
                });
                row.Children().Append(cb);
                row.Children().Append(dotBtn);
                row.Children().Append(name);
            }

            // Right-click Context Menu on each tag row (Add/Remove Favorite, Rename, Change Color, Delete)
            MenuFlyout rowMenu;
            MenuFlyoutItem favItem;
            favItem.Text(isFav ? ::FounderCore::I18n::HTr(L"从个人收藏移除", L"Remove from Favorites") : ::FounderCore::I18n::HTr(L"添加到个人收藏", L"Add to Favorites"));
            favItem.Click([this, tagName, isFav](auto&&, auto&&)
            {
                auto& st = ::FounderCore::SettingsStore::Instance();
                if (isFav) st.RemoveFavoriteTag(tagName);
                else st.AddFavoriteTag(tagName);
                RebuildTagsList();
                RebuildFavoriteTagsBar();
            });
            rowMenu.Items().Append(favItem);

            MenuFlyoutItem renameItem;
            renameItem.Text(::FounderCore::I18n::HTr(L"重命名", L"Rename"));
            renameItem.Click([this, i](auto&&, auto&&)
            {
                m_renamingTagIndex = static_cast<int>(i);
                RebuildTagsList();
            });
            rowMenu.Items().Append(renameItem);

            MenuFlyoutSubItem colorSub;
            colorSub.Text(::FounderCore::I18n::HTr(L"更改颜色", L"Change Color"));
            for (auto const& opt : kTagColors)
            {
                MenuFlyoutItem ci;
                ci.Text(opt.name);
                std::wstring hexStr = opt.hex;
                ci.Click([this, i, hexStr](auto&&, auto&&)
                {
                    auto& st = ::FounderCore::SettingsStore::Instance();
                    auto const& cur = st.TagDefinitions();
                    if (i < cur.size())
                    {
                        st.UpdateTag(i, cur[i].name, hexStr, cur[i].showInSidebar, st.IsFavoriteTag(cur[i].name));
                        RebuildTagsList();
                        RebuildFavoriteTagsBar();
                    }
                });
                colorSub.Items().Append(ci);
            }
            rowMenu.Items().Append(colorSub);
            rowMenu.Items().Append(MenuFlyoutSeparator());

            MenuFlyoutItem delItem;
            delItem.Text(::FounderCore::I18n::HTr(L"删除标签", L"Delete Tag"));
            delItem.Click([this, i](auto&&, auto&&)
            {
                m_renamingTagIndex = -1;
                ::FounderCore::SettingsStore::Instance().RemoveTag(i);
                RebuildTagsList();
                RebuildFavoriteTagsBar();
            });
            rowMenu.Items().Append(delItem);

            ListViewItem lvi;
            lvi.Content(row);
            lvi.Tag(box_value(td.name));
            lvi.ContextFlyout(rowMenu);
            lvi.MinHeight(30);
            lvi.Padding({ 6, 2, 6, 2 });
            TagsListView().Items().Append(lvi);
        }
        if (prevSel >= 0 && prevSel < static_cast<int>(defs.size()))
            TagsListView().SelectedIndex(prevSel);
        RemoveTagBtn().IsEnabled(TagsListView().SelectedIndex() >= 0);
    }

    void SettingsWindow::RebuildFavoriteTagsBar()
    {
        FavoriteTagsBar().Children().Clear();
        auto favs = ::FounderCore::SettingsStore::Instance().GetFavoriteTags();
        if (favs.empty())
        {
            TextBlock empty;
            empty.Text(::FounderCore::I18n::HTr(L"将上方标签拖放至此（或右键标签选择 \"添加到个人收藏\"）", L"Drag tags here (or right-click a tag -> \"Add to Favorites\")"));
            empty.FontSize(12);
            empty.Opacity(0.55);
            empty.HorizontalAlignment(HorizontalAlignment::Center);
            FavoriteTagsBar().Children().Append(empty);
            return;
        }

        // Pack compact removable pills [● 标签名 ×] into wrapping horizontal rows
        StackPanel currentRow;
        currentRow.Orientation(Orientation::Horizontal);
        currentRow.Spacing(6);
        double rowEstWidth = 0.0;
        constexpr double kMaxRowW = 416.0;

        for (auto const& td : favs)
        {
            double pillEstW = 50.0 + static_cast<double>(td.name.size()) * 13.0;
            if (currentRow.Children().Size() > 0 && (rowEstWidth + pillEstW > kMaxRowW))
            {
                FavoriteTagsBar().Children().Append(currentRow);
                currentRow = StackPanel();
                currentRow.Orientation(Orientation::Horizontal);
                currentRow.Spacing(6);
                rowEstWidth = 0.0;
            }

            Button pillBtn;
            pillBtn.Padding({ 8, 4, 6, 4 });
            pillBtn.CornerRadius({ 11, 11, 11, 11 });
            pillBtn.BorderThickness({ 0 });
            pillBtn.Background(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(24, 128, 128, 128)));
            ToolTipService::SetToolTip(pillBtn, box_value(::FounderCore::I18n::HTr(L"点击从个人收藏中移除", L"Click to remove from Favorites")));

            StackPanel sp;
            sp.Orientation(Orientation::Horizontal);
            sp.Spacing(5);
            winrt::Microsoft::UI::Xaml::Shapes::Ellipse dot;
            dot.Width(9);
            dot.Height(9);
            dot.Fill(SolidColorBrush(ParseHexColor(td.colorHex)));
            dot.VerticalAlignment(VerticalAlignment::Center);
            TextBlock tb;
            tb.Text(td.name);
            tb.FontSize(11.5);
            tb.VerticalAlignment(VerticalAlignment::Center);
            FontIcon xIcon;
            xIcon.Glyph(L"\uE711");
            xIcon.FontSize(8.5);
            xIcon.Opacity(0.65);
            xIcon.VerticalAlignment(VerticalAlignment::Center);
            sp.Children().Append(dot);
            sp.Children().Append(tb);
            sp.Children().Append(xIcon);
            pillBtn.Content(sp);

            std::wstring tagName = td.name;
            pillBtn.Click([this, tagName](auto&&, auto&&)
            {
                ::FounderCore::SettingsStore::Instance().RemoveFavoriteTag(tagName);
                RebuildFavoriteTagsBar();
                RebuildTagsList();
            });

            currentRow.Children().Append(pillBtn);
            rowEstWidth += pillEstW + 6.0;
        }
        if (currentRow.Children().Size() > 0)
            FavoriteTagsBar().Children().Append(currentRow);
    }

    void SettingsWindow::OnTagsDragStarting(IInspectable const&, DragItemsStartingEventArgs const& e)
    {
        m_draggingTagName.clear();
        if (e.Items().Size() > 0)
        {
            auto first = e.Items().GetAt(0);
            if (auto lvi = first.try_as<ListViewItem>())
            {
                if (auto tag = lvi.Tag().try_as<hstring>())
                    m_draggingTagName = tag->c_str();
            }
        }
        if (m_draggingTagName.empty())
        {
            if (auto sel = TagsListView().SelectedItem().try_as<ListViewItem>())
            {
                if (auto tag = sel.Tag().try_as<hstring>())
                    m_draggingTagName = tag->c_str();
            }
        }
        if (!m_draggingTagName.empty())
        {
            e.Data().RequestedOperation(
                Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy |
                Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
            e.Data().SetText(m_draggingTagName);
        }
    }

    void SettingsWindow::OnTagsDragCompleted(ListViewBase const&, DragItemsCompletedEventArgs const&)
    {
        std::vector<std::wstring> ordered;
        ordered.reserve(TagsListView().Items().Size());
        for (uint32_t i = 0; i < TagsListView().Items().Size(); ++i)
        {
            if (auto lvi = TagsListView().Items().GetAt(i).try_as<ListViewItem>())
            {
                if (auto tag = lvi.Tag().try_as<hstring>())
                    ordered.push_back(tag->c_str());
            }
        }
        if (!ordered.empty())
        {
            ::FounderCore::SettingsStore::Instance().ReorderTagDefinitions(ordered);
            RebuildFavoriteTagsBar();
        }
        m_draggingTagName.clear();
    }

    void SettingsWindow::OnFavBarDragOver(IInspectable const&, DragEventArgs const& e)
    {
        bool hasText = !m_draggingTagName.empty() ||
            e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::Text());
        if (hasText)
        {
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
            e.DragUIOverride().Caption(::FounderCore::I18n::HTr(L"添加到个人收藏", L"Add to Favorites"));
            e.DragUIOverride().IsCaptionVisible(true);
            e.DragUIOverride().IsGlyphVisible(true);
            e.Handled(true);
        }
    }

    winrt::fire_and_forget SettingsWindow::HandleFavDropTextAsync(Windows::ApplicationModel::DataTransfer::DataPackageView dataView)
    {
        auto dq = DispatcherQueue();
        try
        {
            if (dataView.Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::Text()))
            {
                auto text = co_await dataView.GetTextAsync();
                std::wstring tagName = text.c_str();
                if (!tagName.empty())
                {
                    dq.TryEnqueue([this, tagName]()
                    {
                        ::FounderCore::SettingsStore::Instance().AddFavoriteTag(tagName);
                        RebuildFavoriteTagsBar();
                        RebuildTagsList();
                    });
                }
            }
        }
        catch (...) {}
    }

    void SettingsWindow::OnFavBarDrop(IInspectable const&, DragEventArgs const& e)
    {
        e.Handled(true);
        if (!m_draggingTagName.empty())
        {
            std::wstring tagName = m_draggingTagName;
            m_draggingTagName.clear();
            ::FounderCore::SettingsStore::Instance().AddFavoriteTag(tagName);
            RebuildFavoriteTagsBar();
            RebuildTagsList();
            return;
        }
        HandleFavDropTextAsync(e.DataView());
    }

    void SettingsWindow::ResizeToTab(int dipW, int dipH)
    {
        m_targetHeightDip = dipH;
        UINT dpi = m_hwnd ? GetDpiForWindow(m_hwnd) : 96;
        AppWindow().Resize({ MulDiv(dipW, dpi, 96), MulDiv(dipH, dpi, 96) });
    }

    void SettingsWindow::OnTabClick(IInspectable const& sender, RoutedEventArgs const&)
    {
        TabGeneral().IsChecked(sender == TabGeneral());
        TabTags().IsChecked(sender == TabTags());
        TabSidebar().IsChecked(sender == TabSidebar());
        TabAdvanced().IsChecked(sender == TabAdvanced());

        PanelGeneral().Visibility(sender == TabGeneral() ? Visibility::Visible : Visibility::Collapsed);
        PanelTags().Visibility(sender == TabTags() ? Visibility::Visible : Visibility::Collapsed);
        PanelSidebar().Visibility(sender == TabSidebar() ? Visibility::Visible : Visibility::Collapsed);
        PanelAdvanced().Visibility(sender == TabAdvanced() ? Visibility::Visible : Visibility::Collapsed);

        int wDip = 460;
        int hDip = 460;
        if (sender == TabTags()) { wDip = 490; hDip = 570; }
        else if (sender == TabSidebar()) { wDip = 460; hDip = 560; }
        else if (sender == TabAdvanced()) { wDip = 460; hDip = 480; }
        ResizeToTab(wDip, hDip);
    }

    void SettingsWindow::OnGeneralChanged(IInspectable const&, IInspectable const&)
    {
        if (m_loading) return;
        auto& s = ::FounderCore::SettingsStore::Instance().Get();

        if (auto item = NewWindowFolderCombo().SelectedItem().try_as<ComboBoxItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
                s.newWindowFolder = tag->c_str();
        }
        s.showPathBar = ChkShowPathBar().IsChecked().GetBoolean();
        bool showHid = ChkShowHidden().IsChecked().GetBoolean();
        s.showHiddenFiles = showHid;
        s.showDotFiles = showHid;
        ::FounderCore::SettingsStore::Instance().Save();
        ::FounderCore::SettingsStore::Instance().NotifyChanged();
    }

    void SettingsWindow::OnDefaultFileManagerChecked(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_loading) return;
        bool wantDefault = CheckDefaultFileManager().IsChecked().GetBoolean();
        // Also enables/disables desktop Space Quick Look, trayless residency and --background autostart.
        ::FounderCore::SystemIntegration::SetDefaultFileManager(wantDefault);

        bool actual = ::FounderCore::SystemIntegration::IsFounderDefaultForFolders();
        if (actual != wantDefault)
        {
            m_loading = true;
            CheckDefaultFileManager().IsChecked(actual);
            m_loading = false;
        }
    }

    void SettingsWindow::OnAdvancedChanged(IInspectable const&, IInspectable const&)
    {
        if (m_loading) return;
        auto& s = ::FounderCore::SettingsStore::Instance().Get();
        s.showFileExtensions = ChkShowExtensions().IsChecked().GetBoolean();
        s.warnOnExtensionChange = ChkWarnExtChange().IsChecked().GetBoolean();
        s.warnBeforeEmptyTrash = ChkWarnEmptyTrash().IsChecked().GetBoolean();
        s.keepFoldersOnTop = ChkKeepFoldersOnTop().IsChecked().GetBoolean();
        s.searchScope = std::max(0, SearchScopeCombo().SelectedIndex());

        ::FounderCore::SettingsStore::Instance().Save();
        ::FounderCore::SettingsStore::Instance().NotifyChanged();
    }

    void SettingsWindow::OnSidebarCheckChanged(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_loading) return;
        auto& s = ::FounderCore::SettingsStore::Instance().Get();
        s.showRecents = ChkSbRecents().IsChecked().GetBoolean();
        s.showApplications = ChkSbApplications().IsChecked().GetBoolean();
        s.showDesktop = ChkSbDesktop().IsChecked().GetBoolean();
        s.showDocuments = ChkSbDocuments().IsChecked().GetBoolean();
        s.showDownloads = ChkSbDownloads().IsChecked().GetBoolean();
        s.showVideos = ChkSbVideos().IsChecked().GetBoolean();
        s.showMusic = ChkSbMusic().IsChecked().GetBoolean();
        s.showPictures = ChkSbPictures().IsChecked().GetBoolean();
        s.showHome = ChkSbHome().IsChecked().GetBoolean();
        s.showThisPC = ChkSbThisPC().IsChecked().GetBoolean();
        s.showLocalDisks = ChkSbLocalDisks().IsChecked().GetBoolean();
        s.showExternalDisks = ChkSbExternalDisks().IsChecked().GetBoolean();
        s.showNetwork = ChkSbNetwork().IsChecked().GetBoolean();
        s.showRecycleBin = ChkSbRecycleBin().IsChecked().GetBoolean();
        s.showTagsSection = ChkSbTags().IsChecked().GetBoolean();

        ::FounderCore::SettingsStore::Instance().Save();
        ::FounderCore::SettingsStore::Instance().NotifyChanged();
    }

    void SettingsWindow::OnTagSelectionChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        RemoveTagBtn().IsEnabled(TagsListView().SelectedIndex() >= 0);
    }

    void SettingsWindow::OnShowAddTagClick(IInspectable const&, RoutedEventArgs const&)
    {
        auto& store = ::FounderCore::SettingsStore::Instance();
        store.AddTag(::FounderCore::I18n::Tr(L"未命名标签", L"Untitled Tag"), L"#0A84FF", true, true);
        int newIdx = static_cast<int>(store.TagDefinitions().size()) - 1;
        m_renamingTagIndex = newIdx;
        RebuildTagsList();
        RebuildFavoriteTagsBar();
        if (newIdx >= 0) TagsListView().SelectedIndex(newIdx);
    }

    void SettingsWindow::OnRemoveTagClick(IInspectable const&, RoutedEventArgs const&)
    {
        int idx = TagsListView().SelectedIndex();
        if (idx < 0) return;
        auto const& defs = ::FounderCore::SettingsStore::Instance().TagDefinitions();
        if (idx >= static_cast<int>(defs.size())) return;
        m_renamingTagIndex = -1;
        ::FounderCore::SettingsStore::Instance().RemoveTag(static_cast<size_t>(idx));
        RebuildTagsList();
        RebuildFavoriteTagsBar();
    }

    void SettingsWindow::OnTintFoldersToggled(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_loading) return;
        ::FounderCore::SettingsStore::Instance().Get().tintFoldersByTag = ToggleTintFolders().IsOn();
        ::FounderCore::SettingsStore::Instance().Save();
        ::FounderCore::SettingsStore::Instance().NotifyChanged();
    }

    void SettingsWindow::ApplyLocalization()
    {
        using ::FounderCore::I18n::HTr;
        Title(HTr(L"Founder 设置", L"Founder Settings"));

        // Tabs
        TabGeneralText().Text(HTr(L"通用", L"General"));
        TabTagsText().Text(HTr(L"标签", L"Tags"));
        TabSidebarText().Text(HTr(L"边栏", L"Sidebar"));
        TabAdvancedText().Text(HTr(L"高级", L"Advanced"));

        // General
        LblNewWindowFolder().Text(HTr(L"开启新 \"Founder\" 窗口时打开：", L"New Founder windows show:"));
        if (NewWindowFolderCombo().Items().Size() >= 6)
        {
            if (auto ci = NewWindowFolderCombo().Items().GetAt(1).try_as<ComboBoxItem>()) ci.Content(box_value(HTr(L"最近使用", L"Recents")));
            if (auto ci = NewWindowFolderCombo().Items().GetAt(2).try_as<ComboBoxItem>()) ci.Content(box_value(HTr(L"桌面", L"Desktop")));
            if (auto ci = NewWindowFolderCombo().Items().GetAt(3).try_as<ComboBoxItem>()) ci.Content(box_value(HTr(L"下载", L"Downloads")));
            if (auto ci = NewWindowFolderCombo().Items().GetAt(4).try_as<ComboBoxItem>()) ci.Content(box_value(HTr(L"文稿", L"Documents")));
            if (auto ci = NewWindowFolderCombo().Items().GetAt(5).try_as<ComboBoxItem>()) ci.Content(box_value(HTr(L"此电脑", L"This PC")));
        }
        ChkShowPathBar().Content(box_value(HTr(L"显示底部路径栏", L"Show Path Bar")));
        ChkShowHidden().Content(box_value(HTr(L"显示隐藏文件和系统文件", L"Show hidden and system files")));
        LblLanguage().Text(HTr(L"语言：", L"Language:"));
        CheckDefaultFileManager().Content(box_value(HTr(L"设为 Windows 默认文件管理器", L"Set as Windows default file manager")));

        // Tags
        LblTagsSidebarHint().Text(HTr(L"在边栏显示这些标签：", L"Show these tags in the sidebar:"));
        ToolTipService::SetToolTip(AddTagBtn(), box_value(HTr(L"新建自定义标签", L"New Custom Tag")));
        ToolTipService::SetToolTip(RemoveTagBtn(), box_value(HTr(L"删除所选标签", L"Remove Selected Tag")));
        LblTagsEditHint().Text(HTr(L"双击名称重命名，右键可设为收藏或改色", L"Double-click to rename; right-click to favorite or change color"));
        LblFavTagsTitle().Text(HTr(L"个人收藏标签：", L"Favorite Tags:"));
        LblFavTagsHint().Text(HTr(L"拖放常用标签到下方，最多 7 个将显示在右键菜单", L"Drag tags below (up to 7 shown in context menu)"));
        ToggleTintFolders().Header(box_value(HTr(L"根据标签调整文件夹色调", L"Tint folders by tag color")));
        ToggleTintFolders().OffContent(box_value(HTr(L"关闭", L"Off")));
        ToggleTintFolders().OnContent(box_value(HTr(L"开启", L"On")));
        RebuildTagsList();
        RebuildFavoriteTagsBar();

        // Sidebar
        LblSidebarShowHint().Text(HTr(L"在边栏显示这些项目：", L"Show these items in the sidebar:"));
        ChkSbRecents().Content(box_value(HTr(L"最近使用", L"Recents")));
        LblSbFavorites().Text(HTr(L"个人收藏", L"Favorites"));
        ChkSbApplications().Content(box_value(HTr(L"应用程序", L"Applications")));
        ChkSbDesktop().Content(box_value(HTr(L"桌面", L"Desktop")));
        ChkSbDocuments().Content(box_value(HTr(L"文稿", L"Documents")));
        ChkSbDownloads().Content(box_value(HTr(L"下载", L"Downloads")));
        ChkSbVideos().Content(box_value(HTr(L"视频", L"Videos")));
        ChkSbMusic().Content(box_value(HTr(L"音乐", L"Music")));
        ChkSbPictures().Content(box_value(HTr(L"图片", L"Pictures")));
        ChkSbHome().Content(box_value(HTr(L"用户主目录", L"Home")));
        LblSbLocations().Text(HTr(L"位置", L"Locations"));
        ChkSbThisPC().Content(box_value(HTr(L"此电脑", L"This PC")));
        ChkSbLocalDisks().Content(box_value(HTr(L"本地磁盘", L"Local Disks")));
        ChkSbExternalDisks().Content(box_value(HTr(L"外置磁盘", L"External Disks")));
        ChkSbNetwork().Content(box_value(HTr(L"网络", L"Network")));
        ChkSbRecycleBin().Content(box_value(HTr(L"回收站", L"Recycle Bin")));
        LblSbTagsHeader().Text(HTr(L"标签", L"Tags"));
        ChkSbTags().Content(box_value(HTr(L"最近使用的标签", L"Recent Tags")));

        // Advanced
        ChkShowExtensions().Content(box_value(HTr(L"显示所有文件扩展名", L"Show all filename extensions")));
        ChkWarnExtChange().Content(box_value(HTr(L"更改扩展名之前显示警告", L"Show warning before changing an extension")));
        ChkWarnEmptyTrash().Content(box_value(HTr(L"清倒回收站之前显示警告", L"Show warning before emptying Recycle Bin")));
        LblKeepFoldersHeader().Text(HTr(L"将以下位置的文件夹保持在顶部：", L"Keep folders on top:"));
        ChkKeepFoldersOnTop().Content(box_value(HTr(L"按名称排序的窗口中", L"In windows when sorting by name")));
        LblSearchScopeHeader().Text(HTr(L"执行搜索时：", L"When performing a search:"));
        if (SearchScopeCombo().Items().Size() >= 3)
        {
            if (auto ci = SearchScopeCombo().Items().GetAt(0).try_as<ComboBoxItem>()) ci.Content(box_value(HTr(L"搜索这台电脑", L"Search This PC")));
            if (auto ci = SearchScopeCombo().Items().GetAt(1).try_as<ComboBoxItem>()) ci.Content(box_value(HTr(L"搜索当前文件夹", L"Search the Current Folder")));
            if (auto ci = SearchScopeCombo().Items().GetAt(2).try_as<ComboBoxItem>()) ci.Content(box_value(HTr(L"使用之前的搜索范围", L"Use the Previous Search Scope")));
        }
    }

    void SettingsWindow::OnLanguageChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        if (m_loading) return;
        std::wstring code = L"auto";
        if (auto item = LanguageCombo().SelectedItem().try_as<ComboBoxItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
                code = tag->c_str();
        }
        auto& s = ::FounderCore::SettingsStore::Instance().Get();
        s.language = code;
        ::FounderCore::I18n::SetLanguage(code);
        ::FounderCore::SettingsStore::Instance().Save();
        ApplyLocalization();
        ::FounderCore::WindowManager::Instance().ApplyLocalizationAllWindows();
    }
}
