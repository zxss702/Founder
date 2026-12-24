#include "pch.h"
#include "GetInfoWindow.xaml.h"
#include "I18n.h"
#include "GetInfoWindow.g.cpp"
#include "FileSystemService.h"
#include "ThumbnailCache.h"
#include "SettingsStore.h"
#include "WindowManager.h"
#include <wincodec.h>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Media;
using namespace Microsoft::UI::Windowing;

namespace winrt::Founder::implementation
{
    namespace
    {
        bool TryReadImageDimensions(std::wstring const& path, UINT& outW, UINT& outH)
        {
            std::wstring ext = std::filesystem::path(path).extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            if (ext != L".png" && ext != L".jpg" && ext != L".jpeg" && ext != L".webp" &&
                ext != L".gif" && ext != L".bmp" && ext != L".tif" && ext != L".tiff")
                return false;

            com_ptr<IWICImagingFactory> wic;
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) || !wic)
                return false;
            com_ptr<IWICBitmapDecoder> dec;
            if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.put())) || !dec)
                return false;
            com_ptr<IWICBitmapFrameDecode> frame;
            if (FAILED(dec->GetFrame(0, frame.put())) || !frame)
                return false;
            return SUCCEEDED(frame->GetSize(&outW, &outH)) && outW > 0 && outH > 0;
        }

        Microsoft::UI::Xaml::Media::ImageSource LoadUnifiedIcon(std::wstring const& path, int sizePx, bool isDirectory)
        {
            auto decoded = ::FounderCore::ThumbnailCache::Instance().DecodeShellThumbnail(path, sizePx, isDirectory, 0);
            if (decoded)
                return ::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*decoded);
            return ::FounderCore::FileSystemService::GetShellThumbnail(path, sizePx);
        }
        Windows::UI::Color ParseTagHexColor(std::wstring const& hex)
        {
            if (hex.size() == 7 && hex[0] == L'#')
            {
                auto r = static_cast<uint8_t>(std::wcstoul(hex.substr(1, 2).c_str(), nullptr, 16));
                auto g = static_cast<uint8_t>(std::wcstoul(hex.substr(3, 2).c_str(), nullptr, 16));
                auto b = static_cast<uint8_t>(std::wcstoul(hex.substr(5, 2).c_str(), nullptr, 16));
                return Windows::UI::ColorHelper::FromArgb(255, r, g, b);
            }
            return Windows::UI::ColorHelper::FromArgb(255, 142, 142, 147);
        }
    }

    GetInfoWindow::GetInfoWindow()
    {
        InitializeComponent();
        ApplyLocalization();
        ExtendsContentIntoTitleBar(true);
        SetTitleBar(InfoTitleBar());

        if (Microsoft::UI::Composition::SystemBackdrops::MicaController::IsSupported())
            SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop());

        RootGrid().RequestedTheme(ElementTheme::Default);

        HWND hwnd = nullptr;
        if (auto native = this->try_as<::IWindowNative>()) native->get_WindowHandle(&hwnd);
        UINT dpi = hwnd ? GetDpiForWindow(hwnd) : 96;

        auto appWin = AppWindow();
        ::FounderCore::WindowManager::ApplyAppIcon(hwnd, appWin);
        appWin.Resize({ MulDiv(320, dpi, 96), MulDiv(660, dpi, 96) });
        if (auto presenter = appWin.Presenter().try_as<OverlappedPresenter>())
        {
            presenter.IsMaximizable(false);
            presenter.IsMinimizable(true);
        }
        auto tb = appWin.TitleBar();
        tb.ButtonBackgroundColor(Windows::UI::Colors::Transparent());
        tb.ButtonInactiveBackgroundColor(Windows::UI::Colors::Transparent());

        auto dq = DispatcherQueue();
        auto weak = get_weak();
        m_settingsSubId = ::FounderCore::SettingsStore::Instance().Subscribe([dq, weak]()
        {
            dq.TryEnqueue([weak]()
            {
                if (auto self = weak.get())
                    self->RefreshTagPills();
            });
        });

        Closed([this](auto&&, auto&&)
        {
            if (m_settingsSubId != 0)
            {
                ::FounderCore::SettingsStore::Instance().Unsubscribe(m_settingsSubId);
                m_settingsSubId = 0;
            }
            m_cancelSize.store(true);
            StopLiveMetadataTimer();
        });
    }

    GetInfoWindow::~GetInfoWindow()
    {
        if (m_settingsSubId != 0)
            ::FounderCore::SettingsStore::Instance().Unsubscribe(m_settingsSubId);
        m_cancelSize.store(true);
        StopLiveMetadataTimer();
    }

    void GetInfoWindow::AutoFitWindowHeight()
    {
        auto dq = DispatcherQueue();
        auto weak = get_weak();
        dq.TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [weak]()
        {
            auto self = weak.get();
            if (!self) return;
            try
            {
                HWND hwnd = nullptr;
                if (auto native = self->try_as<::IWindowNative>()) native->get_WindowHandle(&hwnd);
                UINT dpi = hwnd ? GetDpiForWindow(hwnd) : 96;
                double scale = static_cast<double>(dpi) / 96.0;

                self->InfoContentStack().Measure({ 320.0f, 10000.0f });
                double contentH = self->InfoContentStack().DesiredSize().Height;
                double targetDipH = std::max(320.0, contentH + 34.0 + 10.0);

                HMONITOR hMon = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) : nullptr;
                MONITORINFO mi{ sizeof(MONITORINFO) };
                int maxWorkPx = MulDiv(900, dpi, 96);
                if (hMon && GetMonitorInfoW(hMon, &mi))
                {
                    maxWorkPx = std::max(MulDiv(360, dpi, 96), static_cast<int>((mi.rcWork.bottom - mi.rcWork.top) - static_cast<int>(40.0 * scale)));
                }

                int desiredPxH = std::min(static_cast<int>(std::ceil(targetDipH * scale)), maxWorkPx);
                int curW = self->AppWindow().Size().Width;
                if (curW < MulDiv(280, dpi, 96)) curW = MulDiv(320, dpi, 96);
                self->AppWindow().Resize({ curW, desiredPxH });
            }
            catch (...) {}
        });
    }

    void GetInfoWindow::StopLiveMetadataTimer()
    {
        if (m_liveTimer)
        {
            m_liveTimer.Stop();
            m_liveTimer = nullptr;
        }
    }

    void GetInfoWindow::RefreshFolderStatsAsync()
    {
        if (m_isVirtual || !m_isDirectory || m_filePath.empty()) return;
        bool expected = false;
        if (!m_statsBusy.compare_exchange_strong(expected, true)) return;

        m_cancelSize.store(false);
        auto dq = DispatcherQueue();
        auto weak = get_weak();
        std::wstring pathCopy = m_filePath;
        std::thread([weak, dq, pathCopy]()
        {
            auto selfCheck = weak.get();
            if (!selfCheck) return;
            uint64_t bytes = 0, count = 0;
            ::FounderCore::FileSystemService::ComputeFolderStats(pathCopy, selfCheck->m_cancelSize, bytes, count);
            auto formatted = ::FounderCore::FileSystemService::FormatSize(bytes);
            dq.TryEnqueue([weak, formatted, bytes, count]()
            {
                if (auto self = weak.get())
                {
                    self->m_statsBusy.store(false);
                    if (self->m_cancelSize.load()) return;
                    self->ItemSizeHeader().Text(formatted);
                    self->SizeText().Text(::FounderCore::I18n::IsChinese() ? (formatted + L" (" + std::to_wstring(bytes) + L" 字节，" + std::to_wstring(count) + L" 个项目)") : (formatted + L" (" + std::to_wstring(bytes) + L" bytes, " + ::FounderCore::I18n::FormatItemsCount(static_cast<int>(count)) + L")"));
                }
            });
        }).detach();
    }

    void GetInfoWindow::StartLiveMetadataTimer()
    {
        StopLiveMetadataTimer();
        if (m_isVirtual || m_filePath.empty()) return;

        m_liveTimer = DispatcherTimer();
        m_liveTimer.Interval(std::chrono::milliseconds(2500));
        auto weak = get_weak();
        m_liveTimer.Tick([weak](auto&&, auto&&)
        {
            auto self = weak.get();
            if (!self || self->m_isVirtual || self->m_filePath.empty()) return;

            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (!GetFileAttributesExW(self->m_filePath.c_str(), GetFileExInfoStandard, &fad))
                return;

            ULARGE_INTEGER mt{}, sz{};
            mt.LowPart = fad.ftLastWriteTime.dwLowDateTime;
            mt.HighPart = fad.ftLastWriteTime.dwHighDateTime;
            sz.LowPart = fad.nFileSizeLow;
            sz.HighPart = fad.nFileSizeHigh;

            bool changed = (mt.QuadPart != self->m_lastModifiedTicks) || (!self->m_isDirectory && sz.QuadPart != self->m_lastSizeBytes);
            if (!changed) return;

            self->m_lastModifiedTicks = mt.QuadPart;
            self->m_lastSizeBytes = sz.QuadPart;

            auto modStr = ::FounderCore::FileSystemService::FormatFileTimeDetailed(fad.ftLastWriteTime);
            self->ItemModifiedHeader().Text(::FounderCore::I18n::Tr(L"修改时间：", L"Modified: ") + modStr);
            self->ModifiedText().Text(modStr);
            self->AccessedText().Text(::FounderCore::FileSystemService::FormatFileTimeDetailed(fad.ftLastAccessTime));

            if (self->m_isDirectory)
            {
                self->RefreshFolderStatsAsync();
            }
            else
            {
                auto fmt = ::FounderCore::FileSystemService::FormatSize(sz.QuadPart);
                self->ItemSizeHeader().Text(fmt);
                self->SizeText().Text(::FounderCore::I18n::IsChinese() ? (fmt + L" (" + std::to_wstring(sz.QuadPart) + L" 字节)") : (fmt + L" (" + std::to_wstring(sz.QuadPart) + L" bytes)"));
            }
        });
        m_liveTimer.Start();
    }

    void GetInfoWindow::OnToggleSectionClick(IInspectable const& sender, RoutedEventArgs const&)
    {
        auto toggle = [](UIElement const& body, FontIcon const& chevron)
        {
            bool nowVisible = (body.Visibility() != Visibility::Visible);
            body.Visibility(nowVisible ? Visibility::Visible : Visibility::Collapsed);
            chevron.Glyph(nowVisible ? L"\uE70D" : L"\uE76C");
        };

        if (sender == SecGeneralBtn()) toggle(SecGeneralBody(), SecGeneralChevron());
        else if (sender == SecMoreBtn()) toggle(SecMoreBody(), SecMoreChevron());
        else if (sender == SecNameBtn()) toggle(SecNameBody(), SecNameChevron());
        else if (sender == SecOpenWithBtn()) toggle(SecOpenWithBody(), SecOpenWithChevron());
        else if (sender == SecPreviewBtn()) toggle(SecPreviewBody(), SecPreviewChevron());
        AutoFitWindowHeight();
    }

    void GetInfoWindow::LoadFile(std::wstring const& filePath)
    {
        m_loading = true;
        StopLiveMetadataTimer();
        m_filePath = filePath;
        m_isVirtual = (filePath == L"THIS_PC" || filePath == L"RECENTS" ||
                       filePath == L"RECYCLE_BIN" || filePath == L"founder://recyclebin" ||
                       filePath == L"NETWORK" || filePath == L"founder://network" ||
                       filePath.rfind(L"TAG:", 0) == 0);

        DimensionsLabel().Visibility(Visibility::Collapsed);
        DimensionsText().Visibility(Visibility::Collapsed);

        if (m_isVirtual)
        {
            m_isDirectory = true;
            std::wstring friendly = ::FounderCore::I18n::Tr(L"系统位置", L"System Location");
            std::wstring sizeSummary = L"--";
            std::wstring kind = ::FounderCore::I18n::Tr(L"系统位置", L"System Location");
            std::wstring loc = ::FounderCore::I18n::Tr(L"计算机", L"Computer");

            if (filePath == L"THIS_PC")
            {
                friendly = ::FounderCore::I18n::Tr(L"此电脑", L"This PC");
                auto drives = ::FounderCore::FileSystemService::GetDrives();
                uint64_t total = 0, freeB = 0;
                for (auto const& d : drives)
                {
                    if (d.driveType == DRIVE_FIXED)
                    {
                        total += d.totalBytes;
                        freeB += d.freeBytes;
                    }
                }
                sizeSummary = ::FounderCore::FileSystemService::FormatSize(total) +
                              (::FounderCore::I18n::IsChinese() ? (L" (可用 " + ::FounderCore::FileSystemService::FormatSize(freeB) + L")") : (L" (" + ::FounderCore::FileSystemService::FormatSize(freeB) + L" available)"));
            }
            else if (filePath == L"RECENTS")
            {
                friendly = ::FounderCore::I18n::Tr(L"最近使用", L"Recents");
                kind = ::FounderCore::I18n::Tr(L"智能文件夹", L"Smart Folder");
            }
            else if (filePath == L"RECYCLE_BIN" || filePath == L"founder://recyclebin")
            {
                friendly = ::FounderCore::I18n::Tr(L"回收站", L"Recycle Bin");
                uint64_t cnt = ::FounderCore::FileSystemService::GetRecycleBinItemCount();
                sizeSummary = ::FounderCore::I18n::FormatItemsCount(static_cast<int>(cnt));
            }
            else if (filePath == L"NETWORK" || filePath == L"founder://network")
            {
                friendly = ::FounderCore::I18n::Tr(L"网络", L"Network");
            }
            else if (filePath.rfind(L"TAG:", 0) == 0)
            {
                friendly = filePath.substr(4);
                kind = ::FounderCore::I18n::Tr(L"标签集合", L"Tag Collection");
            }

            m_originalName = friendly;
            WindowTitleText().Text(friendly + ::FounderCore::I18n::Tr(L" 简介", L" Info"));
            Title(friendly + ::FounderCore::I18n::Tr(L" 简介", L" Info"));
            ItemNameText().Text(friendly);
            ItemSizeHeader().Text(sizeSummary);
            ItemModifiedHeader().Text(::FounderCore::I18n::HTr(L"系统虚拟位置", L"System Virtual Location"));

            KindText().Text(kind);
            SizeText().Text(sizeSummary);
            PathText().Text(loc);
            CreatedText().Text(L"--");
            ModifiedText().Text(L"--");
            AccessedText().Text(L"--");

            ReadOnlyCheck().IsChecked(false);
            ReadOnlyCheck().IsEnabled(false);
            HiddenAttrCheck().IsChecked(false);
            HiddenAttrCheck().IsEnabled(false);
            NameEditBox().Text(friendly);
            NameEditBox().IsEnabled(false);
            AddTagInput().IsEnabled(false);
            AddTagPickerBtn().IsEnabled(false);
            TagPillsPanel().Visibility(Visibility::Collapsed);
            SecOpenWithContainer().Visibility(Visibility::Collapsed);
            SystemPropertiesBtn().IsEnabled(filePath == L"THIS_PC");

            std::wstring iconPath = (filePath == L"THIS_PC") ? L"C:\\" : ::FounderCore::FileSystemService::GetDefaultStartFolder();
            auto smallIcon = LoadUnifiedIcon(iconPath, 64, true);
            auto largeIcon = LoadUnifiedIcon(iconPath, 256, true);
            ItemIcon().Source(smallIcon);
            LargePreviewImage().Source(largeIcon ? largeIcon : smallIcon);

            m_loading = false;
            AutoFitWindowHeight();
            return;
        }

        auto info = ::FounderCore::FileSystemService::GetDetailedInfo(filePath);
        m_isDirectory = info.isDirectory;
        m_originalName = info.name;

        std::wstring displayName = info.name;
        if (info.isDirectory)
        {
            std::wstring locName = ::FounderCore::FileSystemService::GetLocalizedFolderName(filePath);
            if (!locName.empty()) displayName = locName;
        }

        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad))
        {
            ULARGE_INTEGER mt{}, sz{};
            mt.LowPart = fad.ftLastWriteTime.dwLowDateTime;
            mt.HighPart = fad.ftLastWriteTime.dwHighDateTime;
            sz.LowPart = fad.nFileSizeLow;
            sz.HighPart = fad.nFileSizeHigh;
            m_lastModifiedTicks = mt.QuadPart;
            m_lastSizeBytes = sz.QuadPart;
        }

        WindowTitleText().Text(displayName + ::FounderCore::I18n::Tr(L" 简介", L" Info"));
        Title(displayName + ::FounderCore::I18n::Tr(L" 简介", L" Info"));
        ItemNameText().Text(displayName);
        ItemModifiedHeader().Text(::FounderCore::I18n::Tr(L"修改时间：", L"Modified: ") + info.modifiedText);
        ItemSizeHeader().Text(info.isDirectory ? ::FounderCore::I18n::HTr(L"计算中...", L"Calculating...") : winrt::hstring(info.sizeText));

        KindText().Text(info.kind);
        if (info.isDirectory)
        {
            SizeText().Text(::FounderCore::I18n::HTr(L"正在计算大小...", L"Calculating size..."));
        }
        else
        {
            SizeText().Text(::FounderCore::I18n::IsChinese() ? (info.sizeText + L" (" + std::to_wstring(info.sizeBytes) + L" 字节)") : (info.sizeText + L" (" + std::to_wstring(info.sizeBytes) + L" bytes)"));
        }
        std::filesystem::path fp(info.fullPath);
        PathText().Text(fp.parent_path().wstring());
        CreatedText().Text(info.createdText);
        ModifiedText().Text(info.modifiedText);
        AccessedText().Text(info.accessedText.empty() ? info.modifiedText : info.accessedText);

        UINT imgW = 0, imgH = 0;
        if (!info.isDirectory && TryReadImageDimensions(filePath, imgW, imgH))
        {
            DimensionsLabel().Visibility(Visibility::Visible);
            DimensionsText().Visibility(Visibility::Visible);
            DimensionsText().Text(std::to_wstring(imgW) + L" × " + std::to_wstring(imgH));
        }

        auto cap = ::FounderCore::FileSystemService::GetItemCapabilities(filePath);
        ReadOnlyCheck().IsEnabled(!cap.isDriveRoot && !cap.isReadOnlyVolume);
        HiddenAttrCheck().IsEnabled(!cap.isDriveRoot && !cap.isReadOnlyVolume);
        NameEditBox().IsEnabled(cap.canRename);
        AddTagInput().IsEnabled(true);
        AddTagPickerBtn().IsEnabled(true);
        SystemPropertiesBtn().IsEnabled(true);

        ReadOnlyCheck().IsChecked(info.isReadOnly);
        HiddenAttrCheck().IsChecked(info.isHidden);
        NameEditBox().Text(info.name);

        auto smallIcon = LoadUnifiedIcon(filePath, 64, info.isDirectory);
        auto largeIcon = LoadUnifiedIcon(filePath, 256, info.isDirectory);
        ItemIcon().Source(smallIcon);
        LargePreviewImage().Source(largeIcon ? largeIcon : smallIcon);

        RefreshTagPills();

        if (!info.isDirectory)
        {
            SecOpenWithContainer().Visibility(Visibility::Visible);
            PopulateOpenWithHandlers(info.defaultAppName);
        }
        else
        {
            SecOpenWithContainer().Visibility(Visibility::Collapsed);
            m_openWithHandlers.clear();
        }
        m_loading = false;

        if (info.isDirectory)
            RefreshFolderStatsAsync();

        StartLiveMetadataTimer();
        AutoFitWindowHeight();
    }

    void GetInfoWindow::RefreshTagPills()
    {
        auto panel = TagPillsPanel();
        panel.Children().Clear();
        if (m_isVirtual || m_filePath.empty())
        {
            panel.Visibility(Visibility::Collapsed);
            return;
        }

        auto& store = ::FounderCore::SettingsStore::Instance();
        auto tags = store.GetTagsForPath(m_filePath);
        if (tags.empty())
        {
            panel.Visibility(Visibility::Collapsed);
            return;
        }

        panel.Visibility(Visibility::Visible);
        StackPanel currentRow;
        currentRow.Orientation(Orientation::Horizontal);
        currentRow.Spacing(5);
        int inRow = 0;

        for (auto const& tagName : tags)
        {
            if (inRow >= 3)
            {
                panel.Children().Append(currentRow);
                currentRow = StackPanel();
                currentRow.Orientation(Orientation::Horizontal);
                currentRow.Spacing(5);
                inRow = 0;
            }

            Border pill;
            pill.CornerRadius(CornerRadiusHelper::FromUniformRadius(10));
            pill.Padding(ThicknessHelper::FromLengths(7, 2, 4, 2));
            pill.Background(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(24, 128, 128, 128)));
            pill.BorderBrush(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(40, 128, 128, 128)));
            pill.BorderThickness(ThicknessHelper::FromUniformLength(1));

            StackPanel inner;
            inner.Orientation(Orientation::Horizontal);
            inner.Spacing(5);
            inner.VerticalAlignment(VerticalAlignment::Center);

            Shapes::Ellipse dot;
            dot.Width(8);
            dot.Height(8);
            dot.Fill(SolidColorBrush(ParseTagHexColor(store.GetTagColorHex(tagName))));
            dot.VerticalAlignment(VerticalAlignment::Center);
            inner.Children().Append(dot);

            TextBlock lbl;
            lbl.Text(tagName);
            lbl.FontSize(11.5);
            lbl.VerticalAlignment(VerticalAlignment::Center);
            inner.Children().Append(lbl);

            Button rmBtn;
            rmBtn.Width(16);
            rmBtn.Height(16);
            rmBtn.Padding(ThicknessHelper::FromUniformLength(0));
            rmBtn.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
            rmBtn.BorderThickness(ThicknessHelper::FromUniformLength(0));
            FontIcon xIc;
            xIc.Glyph(L"\uE711");
            xIc.FontSize(8);
            rmBtn.Content(xIc);
            std::wstring tn = tagName;
            rmBtn.Click([this, tn](auto&&, auto&&)
            {
                ::FounderCore::SettingsStore::Instance().RemoveTagFromPath(m_filePath, tn);
            });
            inner.Children().Append(rmBtn);

            pill.Child(inner);
            currentRow.Children().Append(pill);
            ++inRow;
        }
        if (inRow > 0) panel.Children().Append(currentRow);
    }

    void GetInfoWindow::OnAddTagInputKeyDown(IInspectable const&, Input::KeyRoutedEventArgs const& e)
    {
        if (e.Key() == Windows::System::VirtualKey::Enter && !m_isVirtual && !m_filePath.empty())
        {
            std::wstring text = AddTagInput().Text().c_str();
            size_t a = text.find_first_not_of(L" \t\r\n");
            size_t b = text.find_last_not_of(L" \t\r\n");
            if (a != std::wstring::npos)
            {
                std::wstring tagName = text.substr(a, b - a + 1);
                ::FounderCore::SettingsStore::Instance().AddTagToPath(m_filePath, tagName);
            }
            AddTagInput().Text(L"");
            e.Handled(true);
        }
    }

    void GetInfoWindow::OnTagPickerFlyoutOpening(IInspectable const&, IInspectable const&)
    {
        auto flyout = TagPickerFlyout();
        flyout.Items().Clear();
        if (m_isVirtual || m_filePath.empty()) return;

        auto& store = ::FounderCore::SettingsStore::Instance();
        for (auto const& td : store.TagDefinitions())
        {
            bool has = store.PathHasTag(m_filePath, td.name);
            MenuFlyoutItem mi;
            mi.Text(has ? (td.name + L"  \u2713") : td.name);
            FontIcon dot;
            dot.Glyph(L"\uEA3B");
            dot.FontSize(12);
            dot.Foreground(SolidColorBrush(ParseTagHexColor(td.colorHex)));
            mi.Icon(dot);
            std::wstring tn = td.name;
            mi.Click([this, tn](auto&&, auto&&)
            {
                ::FounderCore::SettingsStore::Instance().ToggleTagForPath(m_filePath, tn);
            });
            flyout.Items().Append(mi);
        }
    }

    void GetInfoWindow::PopulateOpenWithHandlers(std::wstring const& defaultAppName)
    {
        m_openWithHandlers.clear();
        OpenWithCombo().Items().Clear();

        std::wstring ext = std::filesystem::path(m_filePath).extension().wstring();
        if (ext.empty())
        {
            ComboBoxItem ci;
            ci.Content(box_value(::FounderCore::I18n::HTr(L"无默认应用程序", L"No Default Application")));
            OpenWithCombo().Items().Append(ci);
            OpenWithCombo().SelectedIndex(0);
            OpenWithCombo().IsEnabled(false);
            return;
        }

        com_ptr<IEnumAssocHandlers> enumHandlers;
        if (FAILED(SHAssocEnumHandlers(ext.c_str(), ASSOC_FILTER_RECOMMENDED, enumHandlers.put())) || !enumHandlers)
        {
            SHAssocEnumHandlers(ext.c_str(), ASSOC_FILTER_NONE, enumHandlers.put());
        }

        int defaultIdx = 0;
        int idx = 0;
        if (enumHandlers)
        {
            IAssocHandler* rawHandler = nullptr;
            ULONG fetched = 0;
            while (SUCCEEDED(enumHandlers->Next(1, &rawHandler, &fetched)) && fetched == 1 && rawHandler)
            {
                com_ptr<IAssocHandler> h;
                h.attach(rawHandler);
                PWSTR uiName = nullptr;
                std::wstring label;
                if (SUCCEEDED(h->GetUIName(&uiName)) && uiName)
                {
                    label = uiName;
                    CoTaskMemFree(uiName);
                }
                if (label.empty()) continue;

                bool isDef = (!defaultAppName.empty() && _wcsicmp(label.c_str(), defaultAppName.c_str()) == 0);
                if (isDef)
                {
                    label += ::FounderCore::I18n::Tr(L"（默认）", L" (default)");
                    defaultIdx = idx;
                }

                m_openWithHandlers.push_back(h);
                ComboBoxItem ci;
                ci.Content(box_value(label));
                ci.Tag(box_value(static_cast<int32_t>(idx)));
                OpenWithCombo().Items().Append(ci);
                ++idx;
                if (idx >= 24) break;
            }
        }

        if (m_openWithHandlers.empty())
        {
            ComboBoxItem ci;
            ci.Content(box_value(defaultAppName.empty() ? ::FounderCore::I18n::HTr(L"选择应用程序...", L"Choose Application...") : winrt::hstring(defaultAppName + ::FounderCore::I18n::Tr(L"（默认）", L" (default)"))));
            OpenWithCombo().Items().Append(ci);
            OpenWithCombo().SelectedIndex(0);
            OpenWithCombo().IsEnabled(false);
        }
        else
        {
            OpenWithCombo().IsEnabled(true);
            OpenWithCombo().SelectedIndex(defaultIdx);
        }
    }

    void GetInfoWindow::OnOpenWithComboChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        if (m_loading || m_isVirtual || m_filePath.empty()) return;
        int sel = OpenWithCombo().SelectedIndex();
        if (sel >= 0 && static_cast<size_t>(sel) < m_openWithHandlers.size())
        {
            auto handler = m_openWithHandlers[static_cast<size_t>(sel)];
            com_ptr<IShellItem> item;
            if (SUCCEEDED(SHCreateItemFromParsingName(m_filePath.c_str(), nullptr, IID_PPV_ARGS(item.put()))) && item)
            {
                com_ptr<IDataObject> dobj;
                if (SUCCEEDED(item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(dobj.put()))) && dobj)
                {
                    handler->Invoke(dobj.get());
                }
            }
        }
    }

    void GetInfoWindow::OnChangeAllOpenWithClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_isVirtual || m_filePath.empty()) return;
        OPENASINFO oai{};
        oai.pcszFile = m_filePath.c_str();
        oai.oaifInFlags = OAIF_ALLOW_REGISTRATION | OAIF_REGISTER_EXT | OAIF_EXEC;
        HWND hwnd = nullptr;
        if (auto native = this->try_as<::IWindowNative>()) native->get_WindowHandle(&hwnd);
        SHOpenWithDialog(hwnd, &oai);
    }

    void GetInfoWindow::OnAttributesCheckClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_loading || m_isVirtual || m_filePath.empty()) return;
        DWORD attrs = GetFileAttributesW(m_filePath.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) return;
        if (ReadOnlyCheck().IsChecked().GetBoolean()) attrs |= FILE_ATTRIBUTE_READONLY;
        else attrs &= ~FILE_ATTRIBUTE_READONLY;
        if (HiddenAttrCheck().IsChecked().GetBoolean()) attrs |= FILE_ATTRIBUTE_HIDDEN;
        else attrs &= ~FILE_ATTRIBUTE_HIDDEN;
        SetFileAttributesW(m_filePath.c_str(), attrs);
        ::FounderCore::WindowManager::Instance().RefreshAllMainWindows();
    }

    void GetInfoWindow::OnNameEditKeyDown(IInspectable const&, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e)
    {
        if (e.Key() == Windows::System::VirtualKey::Enter)
        {
            CommitRename();
            e.Handled(true);
        }
        else if (e.Key() == Windows::System::VirtualKey::Escape)
        {
            NameEditBox().Text(m_originalName);
            e.Handled(true);
        }
    }

    void GetInfoWindow::OnNameEditLostFocus(IInspectable const&, RoutedEventArgs const&)
    {
        CommitRename();
    }

    void GetInfoWindow::CommitRename()
    {
        if (m_loading || m_isVirtual || m_filePath.empty()) return;
        std::wstring newName = NameEditBox().Text().c_str();
        while (!newName.empty() && (newName.front() == L' ' || newName.back() == L' '))
        {
            if (newName.front() == L' ') newName.erase(newName.begin());
            if (!newName.empty() && newName.back() == L' ') newName.pop_back();
        }
        if (newName.empty() || newName == m_originalName) return;
        std::wstring newPath;
        if (::FounderCore::FileSystemService::RenameItem(m_filePath, newName, newPath))
        {
            m_filePath = newPath;
            m_originalName = newName;
            ItemNameText().Text(newName);
            WindowTitleText().Text(newName + ::FounderCore::I18n::Tr(L" 简介", L" Info"));
            Title(newName + ::FounderCore::I18n::Tr(L" 简介", L" Info"));
            ::FounderCore::WindowManager::Instance().RefreshAllMainWindows();
        }
        else
        {
            NameEditBox().Text(m_originalName);
        }
    }

    void GetInfoWindow::OnNativePropertiesClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_isVirtual || m_filePath.empty()) return;
        HWND hwnd = nullptr;
        if (auto native = this->try_as<::IWindowNative>()) native->get_WindowHandle(&hwnd);
        ::FounderCore::FileSystemService::ShowPropertiesDialog(hwnd, m_filePath);
    }

    void GetInfoWindow::ApplyLocalization()
    {
        using ::FounderCore::I18n::HTr;
        if (AddTagInput()) AddTagInput().PlaceholderText(HTr(L"添加标签...", L"Add Tags..."));
        if (AddTagPickerBtn()) ToolTipService::SetToolTip(AddTagPickerBtn(), box_value(HTr(L"选择标签", L"Choose Tags")));
        if (LblGeneralHeader()) LblGeneralHeader().Text(HTr(L"通用：", L"General:"));
        if (LblKind()) LblKind().Text(HTr(L"种类：", L"Kind:"));
        if (LblSize()) LblSize().Text(HTr(L"大小：", L"Size:"));
        if (LblWhere()) LblWhere().Text(HTr(L"位置：", L"Where:"));
        if (LblCreated()) LblCreated().Text(HTr(L"创建时间：", L"Created:"));
        if (LblModified()) LblModified().Text(HTr(L"修改时间：", L"Modified:"));
        if (ReadOnlyCheck()) ReadOnlyCheck().Content(box_value(HTr(L"只读", L"Read-only")));
        if (HiddenAttrCheck()) HiddenAttrCheck().Content(box_value(HTr(L"隐藏", L"Hidden")));
        if (LblMoreInfoHeader()) LblMoreInfoHeader().Text(HTr(L"更多信息：", L"More Info:"));
        if (LblLastOpened()) LblLastOpened().Text(HTr(L"上次打开：", L"Last opened:"));
        if (DimensionsLabel()) DimensionsLabel().Text(HTr(L"尺寸：", L"Dimensions:"));
        if (LblNameExtHeader()) LblNameExtHeader().Text(HTr(L"名称与扩展名：", L"Name & Extension:"));
        if (HideExtCheck()) HideExtCheck().Content(box_value(HTr(L"隐藏扩展名", L"Hide extension")));
        if (LblOpenWithHeader()) LblOpenWithHeader().Text(HTr(L"打开方式：", L"Open with:"));
        if (LblOpenWithHint()) LblOpenWithHint().Text(HTr(L"使用此应用程序打开所有这种类型的文稿。", L"Use this application to open all documents like this one."));
        if (ChangeAllOpenWithBtn()) ChangeAllOpenWithBtn().Content(box_value(HTr(L"全部更改...", L"Change All...")));
        if (LblPreviewHeader()) LblPreviewHeader().Text(HTr(L"预览：", L"Preview:"));
        if (SystemPropertiesBtn()) SystemPropertiesBtn().Content(box_value(HTr(L"打开系统属性", L"Open System Properties")));
    }
}
