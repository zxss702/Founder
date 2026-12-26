#include "pch.h"
#include <Dbt.h>
#include <sddl.h>
#include <memory>
#include "MainWindow.xaml.h"
#include "ResizeGrip.h"
#include <winrt/Windows.Storage.h>
#include <winrt/Microsoft.UI.Input.h>
#include "MainWindow.g.cpp"
#include "FileItem.h"
#include "SidebarItem.h"
#include "SettingsStore.h"
#include "I18n.h"
#include "WindowManager.h"
#include "UndoManager.h"
#include "PreviewHost.h"
#include "ThumbnailCache.h"
#include "Win11ContextMenuService.h"
#include "FluentMotion.h"
#include "ZipService.h"
#include "DragFlockOverlay.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Input;
using namespace Microsoft::UI::Xaml::Media;
using namespace Microsoft::UI::Xaml::Media::Imaging;
using namespace Microsoft::UI::Xaml::Shapes;
using namespace Microsoft::UI::Input;
using namespace Windows::System;

namespace winrt::Founder::implementation
{
    namespace
    {
        constexpr UINT_PTR kMainMinSizeSubclassId = 0x4D41494E;
        constexpr UINT_PTR kDeviceChangeTimerId = 0x564F4C53;
        constexpr UINT kRecycleBinNotifyMsg = WM_APP + 0x42;
constexpr UINT kRecycleBinFsChangedMsg = WM_APP + 0x43;
        constexpr UINT_PTR kRecycleBinRefreshTimerId = 0x5242494E;

        Windows::UI::Color ParseHexColor(std::wstring const& hex)
        {
            if (hex.size() == 7 && hex[0] == L'#')
            {
                auto r = static_cast<uint8_t>(std::wcstoul(hex.substr(1, 2).c_str(), nullptr, 16));
                auto g = static_cast<uint8_t>(std::wcstoul(hex.substr(3, 2).c_str(), nullptr, 16));
                auto b = static_cast<uint8_t>(std::wcstoul(hex.substr(5, 2).c_str(), nullptr, 16));
                return Windows::UI::ColorHelper::FromArgb(255, r, g, b);
            }
            return Windows::UI::Colors::Transparent();
        }

        uint32_t ParseHexArgb(std::wstring const& hex)
        {
            if (hex.size() == 7 && hex[0] == L'#')
            {
                uint32_t rgb = static_cast<uint32_t>(std::wcstoul(hex.substr(1, 6).c_str(), nullptr, 16));
                return 0xFF000000u | rgb;
            }
            return 0;
        }

        std::wstring FolderDisplayName(std::wstring const& path)
        {
            if (path == L"THIS_PC") return ::FounderCore::I18n::Tr(L"此电脑", L"This PC");
        if (path == L"founder://recyclebin") return ::FounderCore::I18n::Tr(L"回收站", L"Recycle Bin");
        if (path == L"founder://network") return ::FounderCore::I18n::Tr(L"网络", L"Network");
            if (path == L"RECENTS") return ::FounderCore::I18n::Tr(L"最近使用", L"Recents");
            if (path == L"APPS") return ::FounderCore::I18n::Tr(L"应用程序", L"Applications");
            if (path.rfind(L"TAG:", 0) == 0) return ::FounderCore::I18n::Tr(L"标签: ", L"Tag: ") + path.substr(4);
            if (::FounderCore::ZipService::IsZipVirtualPath(path)) return ::FounderCore::ZipService::GetDisplayName(path);
            std::wstring loc = ::FounderCore::FileSystemService::GetLocalizedFolderName(path);
            if (!loc.empty()) return loc;
            std::filesystem::path p(path);
            auto fn = p.filename().wstring();
            return fn.empty() ? path : fn;
        }

        bool IsCtrlDown() { return (GetKeyState(VK_CONTROL) & 0x8000) != 0; }
        bool IsShiftDown() { return (GetKeyState(VK_SHIFT) & 0x8000) != 0; }
        bool IsAltDown() { return (GetKeyState(VK_MENU) & 0x8000) != 0; }

        bool IsTextInputFocused(XamlRoot const& xamlRoot)
        {
            if (!xamlRoot) return false;
            auto focused = FocusManager::GetFocusedElement(xamlRoot);
            if (!focused) return false;
            if (focused.try_as<TextBox>() || focused.try_as<PasswordBox>() || focused.try_as<RichEditBox>() || focused.try_as<AutoSuggestBox>())
                return true;
            return false;
        }

        template<typename T>
        T FindAncestor(DependencyObject obj)
        {
            while (obj)
            {
                if (auto match = obj.try_as<T>()) return match;
                obj = VisualTreeHelper::GetParent(obj);
            }
            return nullptr;
        }

        uint32_t ComputeTagTintArgb(bool isDirectory, std::wstring const& tagHex)
        {
            if (!isDirectory) return 0;
            if (!::FounderCore::SettingsStore::Instance().Get().tintFoldersByTag) return 0;
            return ParseHexArgb(tagHex);
        }

        void ApplyTagsToFileItem(winrt::Founder::FileItem const& item, std::wstring const& fullPath, bool isDirectory)
        {
            auto& store = ::FounderCore::SettingsStore::Instance();
            auto tags = store.GetTagsForPath(fullPath);
            if (!tags.empty())
            {
                std::wstring joined;
                for (size_t k = 0; k < tags.size(); ++k)
                {
                    if (k > 0) joined += L", ";
                    joined += tags[k];
                }
                auto firstHex = store.GetTagColorHex(tags[0]);
                item.TagName(joined);
                item.HasTag(true);
                item.TagColorHex(firstHex);
                item.TagTintArgb(ComputeTagTintArgb(isDirectory, firstHex));
                auto b1 = SolidColorBrush(ParseHexColor(firstHex));
                item.TagBrush(b1);
                item.TagBrush1(b1);
                item.TagBrush2(tags.size() >= 2 ? SolidColorBrush(ParseHexColor(store.GetTagColorHex(tags[1]))) : nullptr);
                item.TagBrush3(tags.size() >= 3 ? SolidColorBrush(ParseHexColor(store.GetTagColorHex(tags[2]))) : nullptr);
            }
            else
            {
                item.TagName(L"");
                item.HasTag(false);
                item.TagColorHex(L"#00000000");
                item.TagTintArgb(0);
                item.TagBrush(SolidColorBrush(Windows::UI::Colors::Transparent()));
                item.TagBrush1(nullptr);
                item.TagBrush2(nullptr);
                item.TagBrush3(nullptr);
            }
        }

        // Standalone coroutine taking paths & req by VALUE and resuming on background MTA thread
        // immediately so OLE DoDragDrop on the UI STA thread NEVER deadlocks!
        winrt::fire_and_forget ProvideStorageItemsAsync(
            std::vector<std::wstring> paths,
            Windows::ApplicationModel::DataTransfer::DataProviderRequest req)
        {
            auto deferral = req.GetDeferral();
            try
            {
                co_await winrt::resume_background();
                auto storageVec = single_threaded_vector<Windows::Storage::IStorageItem>();
                for (auto const& raw : paths)
                {
                    try
                    {
                        std::wstring p = raw;
                        std::replace(p.begin(), p.end(), L'/', L'\\');
                        while (p.size() > 3 && p.back() == L'\\') p.pop_back();
                        DWORD attr = GetFileAttributesW(p.c_str());
                        if (attr == INVALID_FILE_ATTRIBUTES) continue;
                        if (attr & FILE_ATTRIBUTE_DIRECTORY)
                        {
                            auto folder = co_await Windows::Storage::StorageFolder::GetFolderFromPathAsync(p);
                            if (folder) storageVec.Append(folder);
                        }
                        else
                        {
                            auto file = co_await Windows::Storage::StorageFile::GetFileFromPathAsync(p);
                            if (file) storageVec.Append(file);
                        }
                    }
                    catch (...) {}
                }
                if (storageVec.Size() > 0)
                    req.SetData(storageVec.GetView());
            }
            catch (...) {}
            deferral.Complete();
        }

        // Find internal ScrollViewer inside GridView/ListView
        ScrollViewer FindChildScrollViewer(DependencyObject const& root)
        {
            if (!root) return nullptr;
            if (auto sv = root.try_as<ScrollViewer>()) return sv;
            int count = VisualTreeHelper::GetChildrenCount(root);
            for (int i = 0; i < count; ++i)
            {
                if (auto found = FindChildScrollViewer(VisualTreeHelper::GetChild(root, i)))
                    return found;
            }
            return nullptr;
        }
    }

    LRESULT CALLBACK MainWindow::MainMinSizeSubclassProc(
        HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
    {
        auto* self = reinterpret_cast<MainWindow*>(dwRefData);
        if (msg == WM_GETMINMAXINFO)
        {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            UINT dpi = GetDpiForWindow(hwnd);
            mmi->ptMinTrackSize.x = MulDiv(620, dpi, 96);
            mmi->ptMinTrackSize.y = MulDiv(440, dpi, 96);
            return 0;
        }
        if (msg == WM_SETCURSOR && self && (self->m_overSplitter || self->m_isResizingSidebar || self->m_overListColSplitter || self->m_isResizingListCol))
        {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        if (msg == WM_NCRBUTTONUP && wParam == HTCAPTION && self)
        {
            // Right-clicking the folder title in the top bar pops up macOS-style ancestor folder path menu!
            POINT pt{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ScreenToClient(hwnd, &pt);
            UINT dpi = GetDpiForWindow(hwnd);
            double scale = static_cast<double>(dpi) / 96.0;
            double dipX = pt.x / scale;
            double dipY = pt.y / scale;
            if (dipY >= 0 && dipY <= 48.0 && dipX >= self->SidebarColumn().ActualWidth())
            {
                self->DispatcherQueue().TryEnqueue([self]() { self->ShowTitlePathJumpMenu(); });
                return 0;
            }
        }
        if (msg == WM_DEVICECHANGE && self &&
            (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVICEREMOVECOMPLETE || wParam == DBT_DEVNODES_CHANGED))
        {
            SetTimer(hwnd, kDeviceChangeTimerId, 300, nullptr);
        }
        if (msg == kRecycleBinNotifyMsg && self && !self->m_isClosing)
        {
            PIDLIST_ABSOLUTE* ppidl = nullptr;
            LONG lEvent = 0;
            HANDLE hLock = SHChangeNotification_Lock(reinterpret_cast<HANDLE>(wParam), static_cast<DWORD>(lParam), &ppidl, &lEvent);
            if (hLock)
                SHChangeNotification_Unlock(hLock);
            constexpr LONG kRelevantBinEvents =
                SHCNE_CREATE | SHCNE_DELETE | SHCNE_RENAMEITEM |
                SHCNE_UPDATEDIR | SHCNE_UPDATEITEM | SHCNE_RMDIR |
                SHCNE_MKDIR | SHCNE_RENAMEFOLDER;
            if (lEvent == 0 || (lEvent & kRelevantBinEvents) != 0)
            {
                SetTimer(hwnd, kRecycleBinRefreshTimerId, 150, nullptr);
            }
            return 0;
        }
        if (msg == kRecycleBinFsChangedMsg && self && !self->m_isClosing)
        {
            // Posted by the $Recycle.Bin kernel watcher thread.
            SetTimer(hwnd, kRecycleBinRefreshTimerId, 150, nullptr);
            return 0;
        }
        if (msg == WM_ACTIVATE && self && !self->m_isClosing && LOWORD(wParam) != WA_INACTIVE)
        {
            auto weakThis = self->get_weak();
            self->DispatcherQueue().TryEnqueue([weakThis]()
            {
                if (auto strong = weakThis.get())
                    strong->RefreshRecycleBinIfChangedOnActivate();
            });
        }
        if (msg == WM_TIMER && wParam == kRecycleBinRefreshTimerId && self)
        {
            KillTimer(hwnd, kRecycleBinRefreshTimerId);
            if (!self->m_isClosing)
            {
                auto weakThis = self->get_weak();
                self->DispatcherQueue().TryEnqueue([weakThis]()
                {
                    if (auto strong = weakThis.get())
                    {
                        if (!strong->m_isClosing && strong->CurrentTab().currentPath == L"founder://recyclebin")
                        {
                            strong->SnapshotRecycleBinState();
                            strong->RefreshCurrentDirectory(L"", true);
                        }
                    }
                });
            }
            return 0;
        }
        if (msg == WM_TIMER && wParam == kDeviceChangeTimerId && self)
        {
            KillTimer(hwnd, kDeviceChangeTimerId);
            if (!self->m_isClosing)
            {
                auto weakThis = self->get_weak();
                self->DispatcherQueue().TryEnqueue([weakThis]()
                {
                    if (auto strong = weakThis.get())
                    {
                        if (strong->m_isClosing) return;
                        strong->RebuildSidebar();
                        if (strong->CurrentTab().currentPath == L"THIS_PC")
                            strong->RefreshCurrentDirectory(L"", true);
                    }
                });
            }
            return 0;
        }
        if (msg == WM_NCDESTROY)
        {
            KillTimer(hwnd, kDeviceChangeTimerId);
            KillTimer(hwnd, kRecycleBinRefreshTimerId);
            if (self) self->StopRecycleBinWatcher();
            RemoveWindowSubclass(hwnd, MainMinSizeSubclassProc, uIdSubclass);
        }
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    LRESULT CALLBACK MainWindow::ChildCursorSubclassProc(
        HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
    {
        auto* self = reinterpret_cast<MainWindow*>(dwRefData);
        if (msg == WM_SETCURSOR && self && (self->m_overSplitter || self->m_isResizingSidebar || self->m_overListColSplitter || self->m_isResizingListCol))
        {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, ChildCursorSubclassProc, uIdSubclass);
        }
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    void MainWindow::EnsureChildCursorSubclass()
    {
        if (!m_hwnd || m_childBridgeHwnd) return;
        HWND child = FindWindowExW(m_hwnd, nullptr, L"Microsoft.UI.Content.DesktopChildSiteBridge", nullptr);
        if (!child) child = FindWindowExW(m_hwnd, nullptr, nullptr, nullptr);
        if (child)
        {
            m_childBridgeHwnd = child;
            SetWindowSubclass(child, ChildCursorSubclassProc, kMainMinSizeSubclassId + 1, reinterpret_cast<DWORD_PTR>(this));
        }
    }

    MainWindow::MainWindow()
    {
        InitializeComponent();
        // Mount native WinUI 3 ResizeGrip (ProtectedCursor = SizeWestEast) in Sidebar & all List Column splitters
        auto mountResizeGrip = [](Grid const& host)
        {
            auto grip = winrt::make<winrt::Founder::implementation::ResizeGrip>();
            grip.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
            grip.HorizontalAlignment(HorizontalAlignment::Stretch);
            grip.VerticalAlignment(VerticalAlignment::Stretch);
            host.Children().Append(grip);
        };
        mountResizeGrip(SidebarSplitter());
        mountResizeGrip(ColSplitterHost0());
        mountResizeGrip(ColSplitterHost1());
        mountResizeGrip(ColSplitterHost2());
        mountResizeGrip(ColSplitterHost3());
        mountResizeGrip(ColSplitterHost4());


        // Full-height Mica backdrop so left Sidebar has genuine Windows 11 Mica translucency
        ExtendsContentIntoTitleBar(true);
        // NOTE: Do NOT call SetTitleBar here. SetTitleBar and explicit
        // NonClientRegionKind::Caption rects both own the drag region and fight each other.
        // UpdateTitleBarLayout() declares the whole 48px top strip as Caption and punches
        // out only the individual interactive controls via Passthrough rects.

        if (Microsoft::UI::Composition::SystemBackdrops::MicaController::IsSupported())
        {
            MicaBackdrop mica;
            mica.Kind(Microsoft::UI::Composition::SystemBackdrops::MicaKind::Base);
            SystemBackdrop(mica);
        }

        m_hwnd = GetHwnd();
        auto appWin = AppWindow();
        ::FounderCore::WindowManager::ApplyAppIcon(m_hwnd, appWin);
        auto const& initSettings = ::FounderCore::SettingsStore::Instance().Get();
        UINT dpi = m_hwnd ? GetDpiForWindow(m_hwnd) : 96;
        int initW = static_cast<int>(std::round(std::clamp(initSettings.windowWidth, 680.0, 3840.0) * dpi / 96.0));
        int initH = static_cast<int>(std::round(std::clamp(initSettings.windowHeight, 440.0, 2160.0) * dpi / 96.0));
        appWin.Resize({ initW, initH });

        if (m_hwnd)
        {
            SetWindowSubclass(m_hwnd, MainMinSizeSubclassProc, kMainMinSizeSubclassId, reinterpret_cast<DWORD_PTR>(this));
        }

        auto titleBar = appWin.TitleBar();
        // Tall 48px square Windows 11 caption buttons matching our 48px toolbar
        titleBar.PreferredHeightOption(Microsoft::UI::Windowing::TitleBarHeightOption::Tall);
        titleBar.ButtonBackgroundColor(Windows::UI::Colors::Transparent());
        titleBar.ButtonInactiveBackgroundColor(Windows::UI::Colors::Transparent());

        m_items = single_threaded_observable_vector<winrt::Founder::FileItem>();
        m_favoriteItems = single_threaded_observable_vector<winrt::Founder::SidebarItem>();
        m_locationItems = single_threaded_observable_vector<winrt::Founder::SidebarItem>();
        m_tagItems = single_threaded_observable_vector<winrt::Founder::SidebarItem>();

        IconGridView().ItemsSource(m_items);
        FileListView().ItemsSource(m_items);
        GalleryFilmstrip().ItemsSource(m_items);
        FavoritesListView().ItemsSource(m_favoriteItems);
        LocationsListView().ItemsSource(m_locationItems);
        TagsListView().ItemsSource(m_tagItems);

        // Snapshot settings for smart change detection (no unnecessary refreshes!)
        auto const& s = ::FounderCore::SettingsStore::Instance().Get();
        m_lastShowHidden = s.showHiddenFiles;
        m_lastShowDotFiles = s.showDotFiles;
        m_lastShowExt = s.showFileExtensions;
        m_lastKeepFoldersOnTop = s.keepFoldersOnTop;
        m_lastTintFolders = s.tintFoldersByTag;

        SidebarColumn().Width(GridLengthHelper::FromPixels(std::clamp(s.sidebarWidth, 160.0, 360.0)));
        ApplyListColumnsVisibility();
        ApplyLocalization();

        RootGrid().Loaded([this](auto&&, auto&&)
        {
            UpdateTitleBarLayout();
        });

        auto weakForTitleBar = get_weak();
        m_sizeChangedToken = RootGrid().SizeChanged([weakForTitleBar](auto&&, SizeChangedEventArgs const&)
        {
            if (auto strong = weakForTitleBar.get())
            {
                if (!strong->m_isClosing) strong->UpdateTitleBarLayout();
            }
        });

        // Re-punch passthrough holes whenever toolbar controls move or appear/disappear
        // (sidebar resize, SearchBox open/close, responsive folding, Maximize/Restore, DPI).
        m_layoutUpdatedToken = RootGrid().LayoutUpdated([weakForTitleBar](auto&&, auto&&)
        {
            if (auto strong = weakForTitleBar.get())
            {
                if (!strong->m_isClosing) strong->UpdateTitleBarLayout(true);
            }
        });

        ViewsHost().SizeChanged([this](auto&&, SizeChangedEventArgs const& args)
        {
            RectangleGeometry clip;
            clip.Rect({ 0.0f, 0.0f, static_cast<float>(args.NewSize().Width), static_cast<float>(args.NewSize().Height) });
            ViewsHost().Clip(clip);
        });

        // Single source of truth for the symmetric elastic icon grid (macOS Finder style).
        // Runs live while dragging the sidebar divider too: the 4 DIP slack plus whole-DIP
        // ItemWidth writes keep the column count stable, so there is no wrap oscillation.
        IconGridView().SizeChanged([this](auto&&, SizeChangedEventArgs const& e)
        {
            UpdateSymmetricIconGrid(e.NewSize().Width);
        });
        IconGridView().Loaded([this](auto&&, auto&&)
        {
            UpdateSymmetricIconGrid(IconGridView().ActualWidth());
            EnsureThumbnailScrollRecoveryHooks();
        });
        FileListView().Loaded([this](auto&&, auto&&)
        {
            EnsureThumbnailScrollRecoveryHooks();
        });
        GalleryFilmstrip().Loaded([this](auto&&, auto&&)
        {
            EnsureThumbnailScrollRecoveryHooks();
        });

        // macOS Finder behavior: clicking a partially visible item selects it in place WITHOUT auto-scrolling
        ViewsHost().AddHandler(
            UIElement::PointerPressedEvent(),
            box_value(Input::PointerEventHandler([this](IInspectable const&, Input::PointerRoutedEventArgs const& e)
            {
                auto orig = e.OriginalSource().try_as<DependencyObject>();
                if (FindAncestor<Primitives::ScrollBar>(orig))
                {
                    ClearClickScrollLock();
                    return;
                }
                m_lastPointerPressTick = GetTickCount64();
                if (auto lvb = FindAncestor<ListViewBase>(orig))
                {
                    if (auto sv = FindChildScrollViewer(lvb))
                        ArmClickScrollLock(sv, 450);
                }
            })),
            true);
        ViewsHost().AddHandler(
            UIElement::PointerReleasedEvent(),
            box_value(Input::PointerEventHandler([this](IInspectable const&, Input::PointerRoutedEventArgs const& e)
            {
                auto orig = e.OriginalSource().try_as<DependencyObject>();
                if (FindAncestor<Primitives::ScrollBar>(orig))
                {
                    ClearClickScrollLock();
                    return;
                }
                m_lastPointerPressTick = GetTickCount64();
                if (m_clickScrollLockView && m_clickScrollLockUntilTick != 0)
                {
                    m_clickScrollLockUntilTick = GetTickCount64() + 300;
                }
                else if (auto lvb = FindAncestor<ListViewBase>(orig))
                {
                    if (auto sv = FindChildScrollViewer(lvb))
                        ArmClickScrollLock(sv, 300);
                }
            })),
            true);
        ViewsHost().AddHandler(
            UIElement::PointerWheelChangedEvent(),
            box_value(Input::PointerEventHandler([this](IInspectable const&, Input::PointerRoutedEventArgs const&)
            {
                ClearClickScrollLock();
            })),
            true);
        ViewsHost().AddHandler(
            UIElement::KeyDownEvent(),
            box_value(Input::KeyEventHandler([this](IInspectable const&, Input::KeyRoutedEventArgs const&)
            {
                m_lastPointerPressTick = 0;
                ClearClickScrollLock();
            })),
            true);
        auto trackPointerFocus = [this](UIElement const& sender, Input::GettingFocusEventArgs const& args)
        {
            auto dev = args.InputDevice();
            if (dev == Input::FocusInputDeviceKind::Mouse ||
                dev == Input::FocusInputDeviceKind::Touch ||
                dev == Input::FocusInputDeviceKind::Pen)
            {
                m_lastPointerPressTick = GetTickCount64();
                if (auto lvb = sender.try_as<ListViewBase>())
                {
                    if (auto sv = FindChildScrollViewer(lvb))
                        ArmClickScrollLock(sv, 450);
                }
            }
            else if (dev == Input::FocusInputDeviceKind::Keyboard)
            {
                m_lastPointerPressTick = 0;
                ClearClickScrollLock();
            }
        };
        IconGridView().GettingFocus(trackPointerFocus);
        FileListView().GettingFocus(trackPointerFocus);
        GalleryFilmstrip().GettingFocus(trackPointerFocus);

        auto suppressPointerAutoScroll = [this](UIElement const&, BringIntoViewRequestedEventArgs const& args)
        {
            if (IsPointerAutoScrollSuppressed())
                args.Handled(true);
        };
        IconGridView().BringIntoViewRequested(suppressPointerAutoScroll);
        FileListView().BringIntoViewRequested(suppressPointerAutoScroll);
        GalleryFilmstrip().BringIntoViewRequested(suppressPointerAutoScroll);

        Activated([this](auto&&, WindowActivatedEventArgs const& e)
        {
            if (e.WindowActivationState() != WindowActivationState::Deactivated)
                ::FounderCore::WindowManager::Instance().SetActiveMainWindow(*this);
            if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0 && (m_favSpaceMode != 0 || m_favListExpandedForSpace))
                ResetSidebarDragVisuals();
        });

        // Fallback: if a sidebar drag was aborted (Escape / released outside the window), collapse any leftover drag space.
        RootGrid().AddHandler(
            UIElement::PointerReleasedEvent(),
            box_value(Input::PointerEventHandler([this](IInspectable const&, Input::PointerRoutedEventArgs const&)
            {
                if (m_favSpaceMode != 0 || m_favListExpandedForSpace)
                    ResetSidebarDragVisuals();
            })),
            true);

        Closed([this](auto&&, auto&&)
        {
            m_isClosing = true;
            ::FounderCore::DragFlockOverlay::Instance().Stop();
            try
            {
                if (auto root = RootGrid())
                {
                    if (m_layoutUpdatedToken.value != 0)
                    {
                        root.LayoutUpdated(m_layoutUpdatedToken);
                        m_layoutUpdatedToken = {};
                    }
                    if (m_sizeChangedToken.value != 0)
                    {
                        root.SizeChanged(m_sizeChangedToken);
                        m_sizeChangedToken = {};
                    }
                }
            }
            catch (...) {}
            if (m_childBridgeHwnd)
            {
                RemoveWindowSubclass(m_childBridgeHwnd, ChildCursorSubclassProc, kMainMinSizeSubclassId + 1);
                m_childBridgeHwnd = nullptr;
            }
            m_watcher.Stop();
            StopRecycleBinWatcher();
            CancelActiveSearch();
            if (m_hwnd)
            {
                WINDOWPLACEMENT wp{ sizeof(wp) };
                if (GetWindowPlacement(m_hwnd, &wp))
                {
                    UINT closeDpi = GetDpiForWindow(m_hwnd);
                    double closeScale = std::max(1.0, static_cast<double>(closeDpi) / 96.0);
                    double normW = static_cast<double>(wp.rcNormalPosition.right - wp.rcNormalPosition.left) / closeScale;
                    double normH = static_cast<double>(wp.rcNormalPosition.bottom - wp.rcNormalPosition.top) / closeScale;
                    if (normW >= 680.0 && normH >= 440.0)
                    {
                        auto& ws = ::FounderCore::SettingsStore::Instance().Get();
                        ws.windowWidth = std::clamp(normW, 680.0, 3840.0);
                        ws.windowHeight = std::clamp(normH, 440.0, 2160.0);
                        ::FounderCore::SettingsStore::Instance().Save();
                    }
                }
                RemoveWindowSubclass(m_hwnd, MainMinSizeSubclassProc, kMainMinSizeSubclassId);
                m_hwnd = nullptr;
            }
            ::FounderCore::SettingsStore::Instance().Unsubscribe(m_settingsSubId);
            ::FounderCore::WindowManager::Instance().UnregisterMainWindow(*this);
        });

        auto dq = DispatcherQueue();
        auto weakThis = get_weak();
        m_settingsSubId = ::FounderCore::SettingsStore::Instance().Subscribe([weakThis, dq]()
        {
            dq.TryEnqueue([weakThis]()
            {
                if (auto strong = weakThis.get())
                {
                    auto const& cur = ::FounderCore::SettingsStore::Instance().Get();
                    bool needDirRefresh =
                        (cur.showHiddenFiles != strong->m_lastShowHidden) ||
                        (cur.showDotFiles != strong->m_lastShowDotFiles) ||
                        (cur.showFileExtensions != strong->m_lastShowExt) ||
                        (cur.keepFoldersOnTop != strong->m_lastKeepFoldersOnTop) ||
                        (cur.tintFoldersByTag != strong->m_lastTintFolders);

                    strong->m_lastShowHidden = cur.showHiddenFiles;
                    strong->m_lastShowDotFiles = cur.showDotFiles;
                    strong->m_lastShowExt = cur.showFileExtensions;
                    strong->m_lastKeepFoldersOnTop = cur.keepFoldersOnTop;
                    strong->m_lastTintFolders = cur.tintFoldersByTag;

                    strong->RebuildSidebar();
                    strong->RebuildToolbarTagFlyout();
                    strong->ApplyBarsVisibility();
                    strong->RefreshAllVisibleItemTags();
                    // Refresh in-place (diffing preserves thumbnails & causes ZERO flicker!)
                    strong->RefreshCurrentDirectory(L"", needDirRefresh);
                }
            });
        });

        RootGrid().RequestedTheme(ElementTheme::Default);
        RebuildSidebar();
        RebuildToolbarTagFlyout();
        ApplyBarsVisibility();
    }

    MainWindow::~MainWindow()
    {
        m_isClosing = true;
        m_watcher.Stop();
        StopRecycleBinWatcher();
        if (m_childBridgeHwnd)
        {
            RemoveWindowSubclass(m_childBridgeHwnd, ChildCursorSubclassProc, kMainMinSizeSubclassId + 1);
            m_childBridgeHwnd = nullptr;
        }
        if (m_hwnd)
        {
            RemoveWindowSubclass(m_hwnd, MainMinSizeSubclassProc, kMainMinSizeSubclassId);
            m_hwnd = nullptr;
        }
    }

    HWND MainWindow::GetHwnd() const
    {
        HWND hwnd = nullptr;
        if (auto native = this->try_as<::IWindowNative>()) native->get_WindowHandle(&hwnd);
        return hwnd;
    }

    void MainWindow::RestoreViewFocus()
    {
        try
        {
            int mode = CurrentTab().viewMode;
            if (mode == 0) IconGridView().Focus(FocusState::Programmatic);
            else if (mode == 1) ListViewContainer().Focus(FocusState::Programmatic);
            else if (mode == 2) ColumnViewScroll().Focus(FocusState::Programmatic);
            else if (mode == 3) GalleryFilmstrip().Focus(FocusState::Programmatic);
            else RootGrid().Focus(FocusState::Programmatic);
        }
        catch (...) {}
    }

    void MainWindow::UpdateTitleBarLayout(bool forceRegions)
    {
        if (m_isClosing || !m_hwnd) return;
        auto root = RootGrid();
        if (!root || !root.XamlRoot()) return;
        double scale = RootGrid().XamlRoot().RasterizationScale();
        double width = RootGrid().ActualWidth();
        if (scale <= 0.0 || width <= 0.0) return;

        // Guard against feedback loops: only update when dimensions or DPI actually changed
        double sidebarW = SidebarColumn().ActualWidth();
        if (!forceRegions &&
            std::abs(width - m_lastTitleBarWidth) < 0.5 && std::abs(scale - m_lastTitleBarScale) < 0.01 &&
            std::abs(sidebarW - m_lastTitleBarSidebarWidth) < 0.5)
            return;
        m_lastTitleBarWidth = width;
        m_lastTitleBarScale = scale;
        m_lastTitleBarSidebarWidth = sidebarW;

        auto appWin = AppWindow();
        auto titleBar = appWin.TitleBar();

        // Reserve strict right caption-button spacer so SearchBox NEVER overlaps Minimize/Maximize/Close at ANY width
        double rightInsetDip = static_cast<double>(titleBar.RightInset()) / scale;
        double spacerDip = std::max(138.0, rightInsetDip + 6.0);
        auto spacerCur = CaptionButtonsSpacerCol().Width();
        if (spacerCur.GridUnitType != GridUnitType::Pixel || std::abs(spacerCur.Value - spacerDip) > 0.1)
            CaptionButtonsSpacerCol().Width(GridLengthHelper::FromPixels(spacerDip));

        double mainPaneW = std::max(200.0, width - SidebarColumn().ActualWidth());
        double usableToolbarW = std::max(120.0, mainPaneW - spacerDip - 12.0);

        // Responsive narrow-window toolbar: fold aggressively when SearchBox is expanded or window is narrow
        bool narrow = (width < 760.0) || (usableToolbarW < (m_searchExpanded ? 560.0 : 480.0));
        ViewSegmentedContainer().Visibility(narrow ? Visibility::Collapsed : Visibility::Visible);
        ViewCompactBtn().Visibility(narrow ? Visibility::Visible : Visibility::Collapsed);
        SortBtn().Visibility(narrow ? Visibility::Collapsed : Visibility::Visible);
        TagBtn().Visibility(narrow ? Visibility::Collapsed : Visibility::Visible);
        MoreOverflowSep().Visibility(narrow ? Visibility::Visible : Visibility::Collapsed);
        MoreSortSubItem().Visibility(narrow ? Visibility::Visible : Visibility::Collapsed);

        double maxRightControlsW = std::max(84.0, usableToolbarW - 78.0);
        ToolbarRightControls().MaxWidth(maxRightControlsW);

        if (m_searchExpanded)
        {
            double otherRightW = narrow ? 96.0 : 284.0;
            double searchW = std::clamp(maxRightControlsW - otherRightW - 12.0, 96.0, 190.0);
            SearchBox().Width(searchW);
        }

        // Drag regions: the ENTIRE 48px top strip (sidebar header column included) from x = 0
        // up to the left edge of the Minimize caption button is native HTCAPTION, so dragging
        // and double-click Maximize/Restore work on every empty top-bar pixel.
        // Only the individual visible interactive controls are punched out as Passthrough.
        // Never punch out a parent container (e.g. ToolbarRightControls): that would swallow
        // the gaps between buttons and make them non-draggable.
        try
        {
            auto nonClient = InputNonClientPointerSource::GetForWindowId(appWin.Id());
            std::vector<Windows::Graphics::RectInt32> passthrough;

            int32_t rightInsetPx = static_cast<int32_t>(std::ceil(rightInsetDip * scale));
            int32_t windowWpx = static_cast<int32_t>(std::floor(width * scale));
            int32_t captionW = std::max<int32_t>(0, windowWpx - rightInsetPx);
            int32_t captionH = static_cast<int32_t>(std::ceil(48.0 * scale));

            auto isEffectivelyVisible = [](FrameworkElement const& el) -> bool
            {
                DependencyObject node = el;
                while (node)
                {
                    if (auto fe = node.try_as<FrameworkElement>())
                    {
                        if (fe.Visibility() != Visibility::Visible) return false;
                    }
                    node = Media::VisualTreeHelper::GetParent(node);
                }
                return true;
            };

            auto addElementRect = [&](FrameworkElement const& el)
            {
                if (!el || !isEffectivelyVisible(el) || el.ActualWidth() <= 0 || el.ActualHeight() <= 0)
                    return;
                auto transform = el.TransformToVisual(nullptr);
                auto tl = transform.TransformPoint({ 0, 0 });
                auto br = transform.TransformPoint({ static_cast<float>(el.ActualWidth()), static_cast<float>(el.ActualHeight()) });
                int32_t left = static_cast<int32_t>(std::floor(std::min(tl.X, br.X) * scale));
                int32_t top = static_cast<int32_t>(std::floor(std::min(tl.Y, br.Y) * scale));
                int32_t right = static_cast<int32_t>(std::ceil(std::max(tl.X, br.X) * scale));
                int32_t bottom = static_cast<int32_t>(std::ceil(std::max(tl.Y, br.Y) * scale));
                // Clip to the caption strip; controls fully outside it need no hole.
                left = std::max<int32_t>(left, 0);
                top = std::max<int32_t>(top, 0);
                right = std::min<int32_t>(right, captionW);
                bottom = std::min<int32_t>(bottom, captionH);
                if (right <= left || bottom <= top) return;
                passthrough.push_back({ left, top, right - left, bottom - top });
            };

            EnsureChildCursorSubclass();

            addElementRect(BackBtn());
            addElementRect(ForwardBtn());
            addElementRect(ViewCompactBtn());
            addElementRect(ViewSegmentedContainer()); // tight segmented pill
            addElementRect(SortBtn());
            addElementRect(TagBtn());
            addElementRect(MoreBtn());
            addElementRect(SearchToggleBtn());
            addElementRect(SearchBox());
            addElementRect(SidebarSplitter()); // narrow resize grip straddling the sidebar edge

            std::vector<Windows::Graphics::RectInt32> captionRects;
            if (captionW > 0 && captionH > 0)
                captionRects.push_back({ 0, 0, captionW, captionH });

            nonClient.SetRegionRects(NonClientRegionKind::Caption, captionRects);
            if (passthrough.empty())
                nonClient.ClearRegionRects(NonClientRegionKind::Passthrough);
            else
                nonClient.SetRegionRects(NonClientRegionKind::Passthrough, passthrough);
        }
        catch (...) {}
    }

    void MainWindow::OnToolbarDoubleTapped(IInspectable const&, DoubleTappedRoutedEventArgs const& e)
    {
        if (auto src = e.OriginalSource().try_as<DependencyObject>())
        {
            if (FindAncestor<Button>(src) || FindAncestor<Primitives::ToggleButton>(src) || FindAncestor<AutoSuggestBox>(src))
                return;
        }
        if (auto presenter = AppWindow().Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>())
        {
            if (presenter.State() == Microsoft::UI::Windowing::OverlappedPresenterState::Maximized)
                presenter.Restore();
            else
                presenter.Maximize();
            e.Handled(true);
        }
    }

    TabState& MainWindow::CurrentTab()
    {
        if (m_tabs.empty())
        {
            TabState t;
            t.viewMode = std::clamp(::FounderCore::SettingsStore::Instance().Get().lastViewMode, 0, 3);
        m_sortColumn = std::clamp(::FounderCore::SettingsStore::Instance().Get().lastSortColumn, 0, 8);
        m_sortAsc = ::FounderCore::SettingsStore::Instance().Get().lastSortAsc;
            m_tabs.push_back(std::move(t));
            m_activeTabIndex = 0;
        }
        return m_tabs[m_activeTabIndex];
    }

    void MainWindow::OpenInitialLocation(std::wstring const& path, std::wstring const& selectFile)
    {
        auto const& st = ::FounderCore::SettingsStore::Instance().Get();
        m_sortColumn = std::clamp(st.lastSortColumn, 0, 8);
        m_sortAsc = st.lastSortAsc;
        TabState t;
        t.viewMode = std::clamp(st.lastViewMode, 0, 3);
        m_tabs.push_back(std::move(t));
        m_activeTabIndex = 0;
        SyncSortMenuCheckmarks();
        ApplyViewMode(CurrentTab().viewMode);
        NavigateTo(path.empty() ? ::FounderCore::FileSystemService::GetDefaultStartFolder() : path, true, selectFile);
    }

    void MainWindow::OpenPathInNewTab(std::wstring const& path, std::wstring const& selectFile)
    {
        // Real macOS multi-window model: NEVER open a tab bar; spawn a genuine independent MainWindow!
        ::FounderCore::WindowManager::Instance().CreateNewWindow(path, selectFile);
    }

    void MainWindow::NavigateTo(std::wstring const& path, bool recordHistory, std::wstring const& selectFile)
    {
        if (_wcsicmp(m_populatedPath.c_str(), path.c_str()) != 0)
            m_expandedListFolders.clear();
        auto& tab = CurrentTab();
        tab.currentPath = path;
        CancelActiveSearch();
        tab.searchQuery.clear();

        // Finder-style per-folder memory: global defaults overlaid with this folder's saved overrides.
        // Applied without writing anything back; the view mode is switched when the new content arrives
        // (ApplyResolvedViewModeForPopulatedFolder) so the old folder never flashes in the new view.
        {
            auto eff = ::FounderCore::SettingsStore::Instance().ResolveFolderView(path);
            m_sortColumn = eff.sortColumn;
            m_sortAsc = eff.sortAscending;
            m_pendingFolderViewMode = eff.viewMode;
            m_hasPendingFolderViewApply = true;
            m_isApplyingFolderPrefs = true;
            SyncSortMenuCheckmarks();
            m_isApplyingFolderPrefs = false;
        }
        m_suppressSearchTextChanged = true;
        SearchBox().Text(L"");
        m_suppressSearchTextChanged = false;
        CollapseSearchIfEmpty();

        if (recordHistory)
        {
            if (tab.historyIndex + 1 < static_cast<int>(tab.history.size()))
                tab.history.erase(tab.history.begin() + tab.historyIndex + 1, tab.history.end());
            tab.history.push_back(path);
            tab.historyIndex = static_cast<int>(tab.history.size()) - 1;
        }

        auto title = FolderDisplayName(path);
        CurrentFolderTitle().Text(title);
        bool isZipPath = ::FounderCore::ZipService::IsZipVirtualPath(path);
        RecycleBinBanner().Visibility(path == L"founder://recyclebin" ? Visibility::Visible : Visibility::Collapsed);
        ZipArchiveBanner().Visibility(isZipPath ? Visibility::Visible : Visibility::Collapsed);
        MoreExtractAllItem().Visibility(isZipPath ? Visibility::Visible : Visibility::Collapsed);
        MoreNewFolderItem().IsEnabled(!isZipPath && path != L"founder://recyclebin" && path != L"THIS_PC");
        Title(title + L" — Founder");

        UpdateNavButtons();
        RebuildPathBar();
        SyncSidebarSelection();
        // NO FluentMotion::AnimateViewEntrance here — prevents flicker & jumping!
        RefreshCurrentDirectory(selectFile, false);

        auto dq = DispatcherQueue();
        auto weakThis = get_weak();
        m_watcher.Watch(path, [weakThis, dq]()
        {
            dq.TryEnqueue([weakThis]()
            {
                if (auto strong = weakThis.get())
                {
                    // Never let background folder changes wipe active search results or reset scroll!
                    if (!strong->m_isClosing && strong->CurrentTab().searchQuery.empty())
                        strong->RefreshCurrentDirectory(L"", false);
                }
            });
        });

        if (path == L"founder://recyclebin")
            StartRecycleBinWatcher();
        else
            StopRecycleBinWatcher();
    }

    void MainWindow::StartRecycleBinWatcher()
    {
        StopRecycleBinWatcher();
        if (!m_hwnd || m_isClosing) return;
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_RecycleBinFolder, 0, nullptr, &pidl)) && pidl)
        {
            SHChangeNotifyEntry entry{};
            entry.pidl = pidl;
            entry.fRecursive = TRUE;
            m_recycleBinNotifyId = SHChangeNotifyRegister(
                m_hwnd,
                SHCNRF_ShellLevel | SHCNRF_InterruptLevel | SHCNRF_NewDelivery,
                SHCNE_ALLEVENTS,
                kRecycleBinNotifyMsg,
                1,
                &entry);
            CoTaskMemFree(pidl);
        }
        // Belt and suspenders: Explorer moving desktop files to the Recycle Bin often does
        // not deliver SHChangeNotify scoped to FOLDERID_RecycleBinFolder, so also watch the
        // real $Recycle.Bin\<SID> folders at the kernel level.
        StartRecycleBinFsWatcher();
        SnapshotRecycleBinState();
    }

    namespace
    {
        std::wstring CurrentUserSidString()
        {
            std::wstring sid;
            HANDLE token = nullptr;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return sid;
            DWORD len = 0;
            GetTokenInformation(token, TokenUser, nullptr, 0, &len);
            if (len > 0)
            {
                std::vector<uint8_t> buf(len);
                if (GetTokenInformation(token, TokenUser, buf.data(), len, &len))
                {
                    auto* tu = reinterpret_cast<TOKEN_USER*>(buf.data());
                    LPWSTR str = nullptr;
                    if (ConvertSidToStringSidW(tu->User.Sid, &str) && str)
                    {
                        sid = str;
                        LocalFree(str);
                    }
                }
            }
            CloseHandle(token);
            return sid;
        }

        std::vector<std::wstring> CurrentUserRecycleBinDirs()
        {
            std::vector<std::wstring> dirs;
            std::wstring sid = CurrentUserSidString();
            if (sid.empty()) return dirs;
            DWORD mask = GetLogicalDrives();
            for (int i = 0; i < 26; ++i)
            {
                if ((mask & (1u << i)) == 0) continue;
                wchar_t root[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', 0 };
                if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
                std::wstring dir = std::wstring(root) + L"$Recycle.Bin\\" + sid;
                DWORD attrs = GetFileAttributesW(dir.c_str());
                if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY))
                    dirs.push_back(dir);
            }
            return dirs;
        }

        bool QueryRecycleBinState(int64_t& items, int64_t& bytes)
        {
            SHQUERYRBINFO info{};
            info.cbSize = sizeof(info);
            if (FAILED(SHQueryRecycleBinW(nullptr, &info))) return false;
            items = info.i64NumItems;
            bytes = info.i64Size;
            return true;
        }
    }

    void MainWindow::StartRecycleBinFsWatcher()
    {
        StopRecycleBinFsWatcher();
        if (!m_hwnd || m_isClosing) return;
        auto dirs = CurrentUserRecycleBinDirs();
        if (dirs.empty()) return;

        m_recycleBinFsStopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!m_recycleBinFsStopEvent) return;
        m_recycleBinFsRunning.store(true);
        HWND hwnd = m_hwnd;
        HANDLE stopEvent = m_recycleBinFsStopEvent;

        m_recycleBinFsThread = std::thread([dirs, hwnd, stopEvent]()
        {
            struct WatchSlot
            {
                HANDLE dir{ INVALID_HANDLE_VALUE };
                HANDLE ioEvent{ nullptr };
                OVERLAPPED ov{};
                alignas(DWORD) uint8_t buffer[16384];
                bool pending{ false };
            };
            constexpr DWORD kFilter =
                FILE_NOTIFY_CHANGE_FILE_NAME |
                FILE_NOTIFY_CHANGE_DIR_NAME |
                FILE_NOTIFY_CHANGE_LAST_WRITE;

            std::vector<std::unique_ptr<WatchSlot>> slots;
            for (auto const& d : dirs)
            {
                auto slot = std::make_unique<WatchSlot>();
                slot->dir = CreateFileW(d.c_str(), FILE_LIST_DIRECTORY,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
                if (slot->dir == INVALID_HANDLE_VALUE) continue;
                slot->ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                if (!slot->ioEvent) { CloseHandle(slot->dir); continue; }
                slots.push_back(std::move(slot));
            }

            auto arm = [&](WatchSlot& s) -> bool
            {
                ResetEvent(s.ioEvent);
                ZeroMemory(&s.ov, sizeof(s.ov));
                s.ov.hEvent = s.ioEvent;
                s.pending = ReadDirectoryChangesW(s.dir, s.buffer, sizeof(s.buffer), FALSE, kFilter, nullptr, &s.ov, nullptr) != FALSE;
                return s.pending;
            };

            for (auto& s : slots) arm(*s);

            while (!slots.empty() && WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0)
            {
                std::vector<HANDLE> handles;
                handles.push_back(stopEvent);
                std::vector<size_t> indexMap;
                for (size_t i = 0; i < slots.size(); ++i)
                {
                    if (!slots[i]->pending) continue;
                    handles.push_back(slots[i]->ioEvent);
                    indexMap.push_back(i);
                }
                if (indexMap.empty()) break;

                DWORD w = WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE, INFINITE);
                if (w == WAIT_OBJECT_0) break;
                if (w <= WAIT_OBJECT_0 || w >= WAIT_OBJECT_0 + handles.size()) break;

                size_t idx = indexMap[w - WAIT_OBJECT_0 - 1];
                auto& s = *slots[idx];
                DWORD bytes = 0;
                BOOL ok = GetOverlappedResult(s.dir, &s.ov, &bytes, FALSE);
                s.pending = false;

                bool relevant = false;
                if (!ok || bytes == 0)
                {
                    // Buffer overflow: something changed but details were lost.
                    relevant = ok ? true : false;
                }
                else
                {
                    auto* info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(s.buffer);
                    while (true)
                    {
                        std::wstring name(info->FileName, info->FileNameLength / sizeof(wchar_t));
                        if (name.size() >= 2 && name[0] == L'$' && (name[1] == L'I' || name[1] == L'i' || name[1] == L'R' || name[1] == L'r'))
                        {
                            relevant = true;
                            break;
                        }
                        if (info->NextEntryOffset == 0) break;
                        info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(reinterpret_cast<uint8_t*>(info) + info->NextEntryOffset);
                    }
                }

                if (relevant && WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0)
                    PostMessageW(hwnd, kRecycleBinFsChangedMsg, 0, 0);

                if (!arm(s))
                {
                    // Directory became unavailable; drop this slot.
                    CancelIo(s.dir);
                    CloseHandle(s.dir);
                    CloseHandle(s.ioEvent);
                    slots.erase(slots.begin() + idx);
                }
            }

            for (auto& s : slots)
            {
                if (s->pending)
                {
                    CancelIo(s->dir);
                    DWORD bytes = 0;
                    GetOverlappedResult(s->dir, &s->ov, &bytes, TRUE);
                }
                CloseHandle(s->dir);
                CloseHandle(s->ioEvent);
            }
        });
    }

    void MainWindow::StopRecycleBinFsWatcher()
    {
        m_recycleBinFsRunning.store(false);
        if (m_recycleBinFsStopEvent) SetEvent(m_recycleBinFsStopEvent);
        if (m_recycleBinFsThread.joinable()) m_recycleBinFsThread.join();
        if (m_recycleBinFsStopEvent)
        {
            CloseHandle(m_recycleBinFsStopEvent);
            m_recycleBinFsStopEvent = nullptr;
        }
    }

    void MainWindow::SnapshotRecycleBinState()
    {
        int64_t items = -1, bytes = -1;
        if (QueryRecycleBinState(items, bytes))
        {
            m_recycleBinSnapshotItems = items;
            m_recycleBinSnapshotBytes = bytes;
        }
    }

    void MainWindow::RefreshRecycleBinIfChangedOnActivate()
    {
        if (m_isClosing || m_tabs.empty()) return;
        if (CurrentTab().currentPath != L"founder://recyclebin") return;
        int64_t items = -1, bytes = -1;
        if (!QueryRecycleBinState(items, bytes)) return;
        if (m_recycleBinSnapshotItems < 0 || items != m_recycleBinSnapshotItems || bytes != m_recycleBinSnapshotBytes)
        {
            m_recycleBinSnapshotItems = items;
            m_recycleBinSnapshotBytes = bytes;
            RefreshCurrentDirectory(L"", true);
        }
    }

    void MainWindow::StopRecycleBinWatcher()
    {
        if (m_recycleBinNotifyId != 0)
        {
            SHChangeNotifyDeregister(m_recycleBinNotifyId);
            m_recycleBinNotifyId = 0;
        }
        StopRecycleBinFsWatcher();
        if (m_hwnd)
        {
            KillTimer(m_hwnd, kRecycleBinRefreshTimerId);
        }
    }

    void MainWindow::RunDeleteToRecycleBinAsync(std::vector<std::wstring> paths)
    {
        if (paths.empty()) return;
        HWND hwnd = GetHwnd();
        auto dq = DispatcherQueue();
        auto weakThis = get_weak();
        std::thread([hwnd, dq, weakThis, paths = std::move(paths)]() mutable
        {
            ::FounderCore::FileSystemService::DeleteItems(hwnd, paths, false, true);
            dq.TryEnqueue([weakThis]()
            {
                if (auto strong = weakThis.get())
                {
                    if (!strong->m_isClosing)
                        strong->RefreshCurrentDirectory(L"", true);
                }
            });
        }).detach();
    }

    void MainWindow::RunCopyOrMoveAsync(std::vector<std::wstring> srcPaths, std::wstring destFolder, bool isMove, bool recordUndo)
    {
        if (srcPaths.empty() || destFolder.empty()) return;
        HWND hwnd = GetHwnd();
        auto dq = DispatcherQueue();
        auto weakThis = get_weak();
        std::thread([hwnd, dq, weakThis, srcPaths = std::move(srcPaths), destFolder = std::move(destFolder), isMove, recordUndo]() mutable
        {
            HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            bool shouldUninit = (hrCom == S_OK || hrCom == S_FALSE);
            ::FounderCore::FileSystemService::CopyOrMoveItems(hwnd, srcPaths, destFolder, isMove, recordUndo);
            if (shouldUninit) CoUninitialize();
            dq.TryEnqueue([weakThis]()
            {
                if (auto strong = weakThis.get())
                {
                    if (!strong->m_isClosing)
                        strong->RefreshCurrentDirectory(L"", true);
                }
            });
        }).detach();
    }

    void MainWindow::RefreshCurrentDirectory(std::wstring const& selectFile, bool forceFullReload)
    {
        // Keep active search results intact on sort/refresh/delete/settings changes instead of reverting to folder view.
        if (!CurrentTab().searchQuery.empty())
        {
            RunSearchAsync(CurrentTab().searchQuery, forceFullReload);
            return;
        }

        auto const& s = ::FounderCore::SettingsStore::Instance().Get();
        auto const& tab = CurrentTab();
        std::wstring path = tab.currentPath;
        bool showHidden = s.showHiddenFiles;
        bool showDotFiles = s.showDotFiles;
        bool showExt = s.showFileExtensions;
        bool keepFoldersOnTop = s.keepFoldersOnTop;
        int sortCol = m_sortColumn;
        bool sortAsc = m_sortAsc;

        uint64_t gen = ++(*m_activeGen);
        auto activeGen = m_activeGen;
        auto dq = DispatcherQueue();
        auto weakThis = get_weak();
        double dpiScale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
        int predecodeBucket = (tab.viewMode == 1)
            ? 48
            : std::clamp(static_cast<int>(std::round(160.0 * dpiScale)), 160, 256);

        if (tab.viewMode == 2 && forceFullReload)
            RebuildMillerColumns(path);

        std::thread([weakThis, dq, activeGen, gen, path, showHidden, showDotFiles, showExt, keepFoldersOnTop, sortCol, sortAsc, selectFile, forceFullReload, predecodeBucket]()
        {
            auto entries = ::FounderCore::FileSystemService::ListDirectory(path, showHidden, showExt, showDotFiles);
            if (activeGen->load() != gen) return;

            auto const& sortStore = ::FounderCore::SettingsStore::Instance();
            std::sort(entries.begin(), entries.end(), [keepFoldersOnTop, sortCol, sortAsc, &sortStore](auto const& a, auto const& b)
            {
                bool foldersFirst = (sortCol == 0) && keepFoldersOnTop;
                if (foldersFirst && a.isDirectory != b.isDirectory)
                    return a.isDirectory > b.isDirectory;
                int cmp = 0;
                switch (sortCol)
                {
                case 1: cmp = (a.modifiedTicks < b.modifiedTicks) ? -1 : (a.modifiedTicks > b.modifiedTicks ? 1 : 0); break;
                case 2: cmp = (a.sizeBytes < b.sizeBytes) ? -1 : (a.sizeBytes > b.sizeBytes ? 1 : 0); break;
                case 3: cmp = _wcsicmp(a.kind.c_str(), b.kind.c_str()); break;
                case 4: cmp = _wcsicmp(a.extension.c_str(), b.extension.c_str()); break;
                case 5: cmp = (a.accessedTicks < b.accessedTicks) ? -1 : (a.accessedTicks > b.accessedTicks ? 1 : 0); break;
                case 6:
                case 7: cmp = (a.createdTicks < b.createdTicks) ? -1 : (a.createdTicks > b.createdTicks ? 1 : 0); break;
                case 8:
                {
                    auto ta = sortStore.GetTagForPath(a.fullPath);
                    auto tb = sortStore.GetTagForPath(b.fullPath);
                    cmp = _wcsicmp(ta.c_str(), tb.c_str());
                    break;
                }
                default: cmp = StrCmpLogicalW(a.name.c_str(), b.name.c_str()); break;
                }
                if (cmp == 0) cmp = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
                return sortAsc ? (cmp < 0) : (cmp > 0);
            });
            if (activeGen->load() != gen) return;

            // ZERO blocking pre-decode! Commit directory to UI immediately;
            // thumbnails load in parallel right after open via 6-12 worker pool + instant LRU/placeholder hits.

            auto sharedEntries = std::make_shared<std::vector<::FounderCore::FileEntry>>(std::move(entries));
            dq.TryEnqueue([weakThis, activeGen, gen, path, sharedEntries, selectFile, forceFullReload]()
            {
                auto strong = weakThis.get();
                if (!strong || activeGen->load() != gen) return;
                strong->PopulateItems(path, std::move(*sharedEntries), selectFile, forceFullReload);
            });
        }).detach();
    }

    void MainWindow::SortEntries(std::vector<::FounderCore::FileEntry>& entries) const
    {
        if (m_sortColumn == -1) return; // 无 (keep natural order)
        bool keepFoldersOnTop = ::FounderCore::SettingsStore::Instance().Get().keepFoldersOnTop;
        auto const& store = ::FounderCore::SettingsStore::Instance();
        std::sort(entries.begin(), entries.end(), [this, keepFoldersOnTop, &store](auto const& a, auto const& b)
        {
            bool foldersFirst = (m_sortColumn == 0) && keepFoldersOnTop;
            if (foldersFirst && a.isDirectory != b.isDirectory)
                return a.isDirectory > b.isDirectory;
            int cmp = 0;
            switch (m_sortColumn)
            {
            case 1: cmp = (a.modifiedTicks < b.modifiedTicks) ? -1 : (a.modifiedTicks > b.modifiedTicks ? 1 : 0); break;
            case 2: cmp = (a.sizeBytes < b.sizeBytes) ? -1 : (a.sizeBytes > b.sizeBytes ? 1 : 0); break;
            case 3: cmp = _wcsicmp(a.kind.c_str(), b.kind.c_str()); break;
            case 4: cmp = _wcsicmp(a.extension.c_str(), b.extension.c_str()); break;
            case 5: cmp = (a.accessedTicks < b.accessedTicks) ? -1 : (a.accessedTicks > b.accessedTicks ? 1 : 0); break;
            case 6:
            case 7: cmp = (a.createdTicks < b.createdTicks) ? -1 : (a.createdTicks > b.createdTicks ? 1 : 0); break;
            case 8:
            {
                auto ta = store.GetTagForPath(a.fullPath);
                auto tb = store.GetTagForPath(b.fullPath);
                cmp = _wcsicmp(ta.c_str(), tb.c_str());
                break;
            }
            default: cmp = StrCmpLogicalW(a.name.c_str(), b.name.c_str()); break;
            }
            if (cmp == 0) cmp = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
            return m_sortAsc ? (cmp < 0) : (cmp > 0);
        });
    }

    void MainWindow::DiffItemsInPlace(std::vector<::FounderCore::FileEntry> const& entries, std::wstring const& selectFile)
    {
        bool dummy = false;
        DiffItemsInPlace(entries, selectFile, dummy);
    }

    bool MainWindow::DiffItemsInPlace(std::vector<::FounderCore::FileEntry> const& rawEntries, std::wstring const& selectFile, bool& outChanged)
    {
        outChanged = false;
        EmptyFolderHint().Visibility(Visibility::Collapsed);

        // Flatten entries while preserving any expanded List View folders in m_expandedListFolders!
        struct FlatEntry { ::FounderCore::FileEntry entry; int depth; bool expanded; };
        std::vector<FlatEntry> flat;
        flat.reserve(rawEntries.size());
        auto const& s = ::FounderCore::SettingsStore::Instance().Get();

        std::function<void(std::vector<::FounderCore::FileEntry> const&, int)> appendFlat;
        appendFlat = [&](std::vector<::FounderCore::FileEntry> const& list, int depth)
        {
            for (auto const& e : list)
            {
                std::wstring lower = e.fullPath;
                std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
                bool exp = (CurrentTab().viewMode == 1) && e.isDirectory && depth < 4 && (m_expandedListFolders.count(lower) > 0);
                flat.push_back(FlatEntry{ e, depth, exp });
                if (exp)
                {
                    auto kids = ::FounderCore::FileSystemService::ListDirectory(e.fullPath, s.showHiddenFiles, s.showFileExtensions, s.showDotFiles);
                    SortEntries(kids);
                    appendFlat(kids, depth + 1);
                }
            }
        };
        appendFlat(rawEntries, 0);

        auto toLowerKey = [](std::wstring p) {
            std::transform(p.begin(), p.end(), p.begin(), ::towlower);
            return p;
        };

        // Fast path: if exact same count, order, paths, modifiedTicks, sizeBytes, depth & expanded -> ZERO UI mutations!
        if (m_items.Size() == flat.size())
        {
            bool identical = true;
            for (uint32_t i = 0; i < m_items.Size(); ++i)
            {
                auto cur = m_items.GetAt(i);
                auto const& f = flat[i];
                if (_wcsicmp(cur.FullPath().c_str(), f.entry.fullPath.c_str()) != 0 ||
                    cur.ModifiedTicks() != f.entry.modifiedTicks ||
                    cur.SizeBytes() != f.entry.sizeBytes ||
                    cur.Depth() != f.depth ||
                    cur.IsExpanded() != f.expanded)
                {
                    identical = false;
                    break;
                }
            }
            if (identical)
            {
                RefreshAllVisibleItemTags();
                return false;
            }
        }

        outChanged = true;
        std::unordered_map<std::wstring, winrt::Founder::FileItem> existingByPath;
        for (uint32_t i = 0; i < m_items.Size(); ++i)
        {
            auto it = m_items.GetAt(i);
            existingByPath[toLowerKey(it.FullPath().c_str())] = it;
        }

        std::unordered_set<std::wstring> nextSet;
        for (auto const& f : flat) nextSet.insert(toLowerKey(f.entry.fullPath));

        for (int i = static_cast<int>(m_items.Size()) - 1; i >= 0; --i)
        {
            if (nextSet.find(toLowerKey(m_items.GetAt(i).FullPath().c_str())) == nextSet.end())
                m_items.RemoveAt(i);
        }

        winrt::Founder::FileItem toSelect{ nullptr };
        for (uint32_t i = 0; i < flat.size(); ++i)
        {
            auto const& e = flat[i].entry;
            auto key = toLowerKey(e.fullPath);
            winrt::Founder::FileItem item{ nullptr };
            auto exIt = existingByPath.find(key);
            if (exIt != existingByPath.end())
            {
                item = exIt->second;
                if (item.Name() != e.name) item.Name(e.name);
                if (item.SizeText() != e.sizeText) item.SizeText(e.sizeText);
                if (item.DateModifiedText() != e.dateModifiedText) item.DateModifiedText(e.dateModifiedText);
                if (item.ModifiedTicks() != e.modifiedTicks)
                {
                    item.ModifiedTicks(e.modifiedTicks);
                    // Keep existing thumbnail visible while refreshing to avoid white blink
                    double scale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
                    int bucket = (CurrentTab().viewMode == 1)
                        ? 48
                        : std::clamp(static_cast<int>(std::round(160.0 * scale)), 160, 256);
                    if (auto cached = ::FounderCore::ThumbnailCache::Instance().TryGetCached(e.fullPath, bucket, e.modifiedTicks, item.TagTintArgb()))
                        item.Thumbnail(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*cached));
                    else
                        RequestItemThumbnailLazy(item, bucket, m_thumbGen->load());
                }
                item.Depth(flat[i].depth);
                item.IsExpanded(flat[i].expanded);
            }
            else
            {
                item = make<FileItem>();
                item.Name(e.name);
                item.FullPath(e.fullPath);
                item.Kind(e.kind);
                item.SizeText(e.sizeText);
                item.DateModifiedText(e.dateModifiedText);
                item.DateCreatedText(e.dateCreatedText);
                item.Extension(e.extension);
                item.IsDirectory(e.isDirectory);
                item.IsHidden(e.isHidden);
                item.SizeBytes(e.sizeBytes);
                item.ModifiedTicks(e.modifiedTicks);
                item.IconGlyph(e.iconGlyph);
                item.Depth(flat[i].depth);
                item.IsExpanded(flat[i].expanded);

                ApplyTagsToFileItem(item, e.fullPath, e.isDirectory);
            }

            if (!item.Thumbnail())
            {
                double scale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
                int bucket = (CurrentTab().viewMode == 1)
                    ? 48
                    : std::clamp(static_cast<int>(std::round(160.0 * scale)), 160, 256);
                if (auto cached = ::FounderCore::ThumbnailCache::Instance().TryGetCached(e.fullPath, bucket, e.modifiedTicks, item.TagTintArgb()))
                    item.Thumbnail(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*cached));
            }

            if (i >= m_items.Size())
            {
                m_items.Append(item);
            }
            else if (m_items.GetAt(i) != item)
            {
                uint32_t curIdx = 0;
                if (m_items.IndexOf(item, curIdx))
                    m_items.RemoveAt(curIdx);
                m_items.InsertAt(i, item);
            }

            if (!item.Thumbnail())
            {
                double scale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
                int bucket = (CurrentTab().viewMode == 1)
                    ? 48
                    : std::clamp(static_cast<int>(std::round(160.0 * scale)), 160, 256);
                RequestItemThumbnailLazy(item, bucket, m_thumbGen->load());
            }

            if (!selectFile.empty() && _wcsicmp(e.fullPath.c_str(), selectFile.c_str()) == 0)
                toSelect = item;
        }

        RefreshAlternateRowStripes();
        if (toSelect)
        {
            m_lastPointerPressTick = 0;
            ClearClickScrollLock();
            IconGridView().SelectedItem(toSelect);
            FileListView().SelectedItem(toSelect);
            IconGridView().ScrollIntoView(toSelect);
            FileListView().ScrollIntoView(toSelect);
        }
        return true;
    }

    void MainWindow::PopulateItems(std::wstring const& dirPath, std::vector<::FounderCore::FileEntry> entries, std::wstring const& selectFile, bool forceFullReload)
    {
        // If refreshing the SAME directory, diff in-place -> ZERO flicker, preserves scroll, expanded folders & thumbnails!
        if (!forceFullReload && !m_populatedPath.empty() && _wcsicmp(m_populatedPath.c_str(), dirPath.c_str()) == 0)
        {
            bool changed = false;
            DiffItemsInPlace(entries, selectFile, changed);
            if (changed && CurrentTab().viewMode == 2)
                RebuildMillerColumns(dirPath);
            return;
        }

        bool folderChangedForView = (_wcsicmp(m_populatedPath.c_str(), dirPath.c_str()) != 0);
        m_populatedPath = dirPath;
        if (folderChangedForView && dirPath.rfind(L"SEARCH:", 0) != 0)
            ApplyResolvedViewModeForPopulatedFolder();
        uint64_t gen = m_activeGen->load();
        uint64_t newThumbGen = ++(*m_thumbGen);
        ::FounderCore::ThumbnailCache::Instance().CancelStaleRequests(m_thumbGen, newThumbGen);
        {
            std::lock_guard<std::mutex> lock(m_pendingThumbsMutex);
            m_pendingThumbs.clear();
        }
        m_items.Clear();
        EmptyFolderHint().Visibility(Visibility::Collapsed);

        if (entries.empty())
        {
            return;
        }

        auto makeItem = [](::FounderCore::FileEntry const& e)
        {
            auto item = make<FileItem>();
            item.Name(e.name);
            item.FullPath(e.fullPath);
            item.Kind(e.kind);
            item.SizeText(e.sizeText);
            item.DateModifiedText(e.dateModifiedText);
            item.DateCreatedText(e.dateCreatedText);
            item.Extension(e.extension);
            item.IsDirectory(e.isDirectory);
            item.IsHidden(e.isHidden);
            item.SizeBytes(e.sizeBytes);
            item.ModifiedTicks(e.modifiedTicks);
            item.IconGlyph(e.iconGlyph);

            ApplyTagsToFileItem(item, e.fullPath, e.isDirectory);
            return item;
        };

        constexpr size_t kFirstBatch = 140;
        constexpr size_t kChunkSize = 400;
        size_t firstEnd = std::min(entries.size(), kFirstBatch);
        winrt::Founder::FileItem toSelect{ nullptr };

        double dpiScale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
        int initBucket = (CurrentTab().viewMode == 1)
            ? 48
            : std::clamp(static_cast<int>(std::round(160.0 * dpiScale)), 160, 256);
        uint64_t thumbGenNow = m_thumbGen->load();

        std::vector<std::pair<winrt::Founder::FileItem, bool>> toDecode;
        toDecode.reserve(std::min<size_t>(firstEnd, 72));
        for (size_t i = 0; i < firstEnd; ++i)
        {
            auto item = makeItem(entries[i]);
            bool cacheHit = false;
            if (auto cached = ::FounderCore::ThumbnailCache::Instance().TryGetCached(
                    entries[i].fullPath, initBucket, entries[i].modifiedTicks, item.TagTintArgb()))
            {
                item.Thumbnail(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*cached));
                cacheHit = true;
            }
            else if (auto placeholder = ::FounderCore::ThumbnailCache::Instance().TryGetCachedExtIcon(
                    entries[i].extension, entries[i].isDirectory, initBucket, item.TagTintArgb()))
            {
                // Instant zero-I/O placeholder so there is zero blank flash while real thumbnail decodes
                item.Thumbnail(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*placeholder));
            }
            m_items.Append(item);
            if (!cacheHit && i < 72)
                toDecode.emplace_back(item, item.Thumbnail() != nullptr);
            if (!selectFile.empty() && _wcsicmp(entries[i].fullPath.c_str(), selectFile.c_str()) == 0)
                toSelect = item;
        }
        // Push in reverse order onto LIFO worker queue so viewport items 0, 1, 2, ... decode FIRST!
        for (auto it = toDecode.rbegin(); it != toDecode.rend(); ++it)
        {
            RequestItemThumbnailLazy(it->first, initBucket, thumbGenNow, it->second);
        }
        if (toSelect)
        {
            m_lastPointerPressTick = 0;
            ClearClickScrollLock();
            IconGridView().SelectedItem(toSelect);
            FileListView().SelectedItem(toSelect);
            GalleryFilmstrip().SelectedItem(toSelect);
            IconGridView().ScrollIntoView(toSelect);
            FileListView().ScrollIntoView(toSelect);
        }
        else if (m_items.Size() > 0 && CurrentTab().viewMode == 3)
        {
            GalleryFilmstrip().SelectedIndex(0);
            if (auto sel = GalleryFilmstrip().SelectedItem().try_as<winrt::Founder::FileItem>())
                UpdateGalleryStage(sel);
        }

        if (CurrentTab().viewMode == 2)
        {
            RebuildMillerColumns(dirPath);
        }

        if (firstEnd < entries.size())
        {
            auto remaining = std::make_shared<std::vector<::FounderCore::FileEntry>>(
                std::make_move_iterator(entries.begin() + firstEnd),
                std::make_move_iterator(entries.end()));
            auto offset = std::make_shared<size_t>(0);
            auto dq = DispatcherQueue();
            auto weakThis = get_weak();
            auto activeGen = m_activeGen;

            auto pumpNext = std::make_shared<std::function<void()>>();
            *pumpNext = [weakThis, dq, activeGen, gen, remaining, offset, selectFile, makeItem, pumpNext]()
            {
                auto strong = weakThis.get();
                if (!strong || activeGen->load() != gen) return;

                size_t start = *offset;
                size_t end = std::min(start + kChunkSize, remaining->size());
                winrt::Founder::FileItem found{ nullptr };

                for (size_t i = start; i < end; ++i)
                {
                    auto const& e = (*remaining)[i];
                    auto item = makeItem(e);
                    strong->m_items.Append(item);
                    if (!selectFile.empty() && _wcsicmp(e.fullPath.c_str(), selectFile.c_str()) == 0)
                        found = item;
                }
                *offset = end;
                strong->RefreshAlternateRowStripes();

                if (found)
                {
                    strong->m_lastPointerPressTick = 0;
                    strong->IconGridView().SelectedItem(found);
                    strong->FileListView().SelectedItem(found);
                    strong->IconGridView().ScrollIntoView(found);
                    strong->FileListView().ScrollIntoView(found);
                }

                if (*offset < remaining->size())
                {
                    dq.TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [pumpNext]() { (*pumpNext)(); });
                }
            };
            dq.TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [pumpNext]() { (*pumpNext)(); });
        }
    }

    void MainWindow::OnContainerContentChanging(ListViewBase const& sender, ContainerContentChangingEventArgs const& args)
    {
        // Recycled container: never touch the FileItem's thumbnail here. The item keeps its
        // decoded image, and the next time this container is bound the branch below re-syncs it.
        if (args.InRecycleQueue()) return;
        if (sender == FileListView() && args.ItemContainer())
        {
            ApplyListColumnWidthsToRow(args.ItemContainer());
        }
        auto item = args.Item().try_as<winrt::Founder::FileItem>();
        if (!item) return;

        double scale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
        int sizeBucket = (sender == FileListView())
            ? 48
            : std::clamp(static_cast<int>(std::round(160.0 * scale)), 160, 256);

        if (item.Thumbnail())
        {
            // Container recycling in WinUI 3 can leave the realized Image out of sync with the
            // item (blank tile although the item already owns its thumbnail). Push the item's
            // current thumbnail/visibility straight into this container's visual tree.
            SyncContainerThumbnailVisual(args.ItemContainer(), item);
        }

        bool needsDecode = !item.Thumbnail();
        if (!needsDecode)
        {
            if (auto wb = item.Thumbnail().try_as<WriteableBitmap>())
                needsDecode = (wb.PixelWidth() < sizeBucket);
        }
        if (!needsDecode) return;

        // Thumbnail still missing (never requested, dropped from the queue, or skipped):
        // always (re-)request it at the current size bucket.
        RequestItemThumbnailLazy(item, sizeBucket, m_thumbGen->load());
    }

    void MainWindow::SyncContainerThumbnailVisual(DependencyObject const& container, winrt::Founder::FileItem const& item)
    {
        // Re-raise the item's thumbnail bindings so a recycled container's x:Bind Image/FontIcon
        // re-reads the current Thumbnail / visibility. Never writes local values onto the
        // elements, which would override (break) their x:Bind bindings.
        (void)container;
        if (!item) return;
        if (auto t = item.Thumbnail())
        {
            item.Thumbnail(t);
        }
        else if (item.ThumbnailFailed())
        {
            item.ThumbnailFailed(false);
            item.ThumbnailFailed(true);
        }
    }

    void MainWindow::ArmClickScrollLock(ScrollViewer const& sv, uint64_t durationMs)
    {
        if (!sv || m_isMarqueeDragging) return;
        uint64_t now = GetTickCount64();
        if (m_clickScrollLockView == sv && m_clickScrollLockUntilTick > now)
        {
            // Keep the original pre-click offset; only extend the lock window.
            m_clickScrollLockUntilTick = std::max(m_clickScrollLockUntilTick, now + durationMs);
            return;
        }
        m_clickScrollLockView = sv;
        m_clickScrollLockOffset = sv.VerticalOffset();
        m_clickScrollLockUntilTick = now + durationMs;
    }

    void MainWindow::ClearClickScrollLock()
    {
        m_clickScrollLockUntilTick = 0;
        m_clickScrollLockView = nullptr;
    }

    bool MainWindow::IsPointerAutoScrollSuppressed() const
    {
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 ||
            (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0 ||
            (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0)
            return true;
        return m_lastPointerPressTick != 0 && (GetTickCount64() - m_lastPointerPressTick) < 450;
    }

    void MainWindow::AttachNoPointerAutoScrollHook(ListViewBase const& view)
    {
        if (!view) return;
        auto sv = FindChildScrollViewer(view);
        if (!sv) return;
        sv.BringIntoViewOnFocusChange(false);
        auto weakThis = get_weak();

        // 1. Intercept BringIntoViewRequested on ItemsPresenter (below ScrollViewer)
        if (auto content = sv.Content().try_as<UIElement>())
        {
            content.BringIntoViewRequested([weakThis](UIElement const&, BringIntoViewRequestedEventArgs const& args)
            {
                if (auto strong = weakThis.get())
                {
                    if (strong->IsPointerAutoScrollSuppressed())
                        args.Handled(true);
                }
            });
        }

        // 2. Hard-guard against direct internal ScrollIntoView / MakeVisible calls on PointerPressed/Released
        auto enforceLock = [weakThis, sv](double targetOffset)
        {
            auto strong = weakThis.get();
            if (!strong || strong->m_isClosing || strong->m_isMarqueeDragging || strong->m_restoringClickScrollLock)
                return;
            if (strong->m_clickScrollLockView != sv || strong->m_clickScrollLockUntilTick == 0)
                return;
            if (GetTickCount64() >= strong->m_clickScrollLockUntilTick)
            {
                strong->ClearClickScrollLock();
                return;
            }
            if (std::abs(targetOffset - strong->m_clickScrollLockOffset) > 0.5)
            {
                strong->m_restoringClickScrollLock = true;
                sv.ChangeView(nullptr, strong->m_clickScrollLockOffset, nullptr, true);
                strong->m_restoringClickScrollLock = false;
            }
        };
        sv.ViewChanging([enforceLock](IInspectable const&, ScrollViewerViewChangingEventArgs const& args)
        {
            if (auto next = args.NextView())
                enforceLock(next.VerticalOffset());
        });
        sv.ViewChanged([enforceLock, sv](IInspectable const&, ScrollViewerViewChangedEventArgs const&)
        {
            enforceLock(sv.VerticalOffset());
        });
    }

    void MainWindow::EnsureThumbnailScrollRecoveryHooks()
    {
        if (m_thumbScrollHooksAttached) return;
        auto weakThis = get_weak();
        bool all = true;
        auto hook = [&](ListViewBase const& view, bool& attached)
        {
            if (attached) return;
            auto sv = FindChildScrollViewer(view);
            if (!sv) { all = false; return; }
            attached = true;
            AttachNoPointerAutoScrollHook(view);
            sv.ViewChanged([weakThis](auto&&, ScrollViewerViewChangedEventArgs const&)
            {
                if (auto strong = weakThis.get())
                {
                    if (!strong->m_isClosing) strong->ScheduleVisibleThumbnailSweep();
                }
            });
        };
        hook(IconGridView(), m_thumbHookIcon);
        hook(FileListView(), m_thumbHookList);
        hook(GalleryFilmstrip(), m_thumbHookGallery);
        if (all) m_thumbScrollHooksAttached = true;
    }

    void MainWindow::ScheduleVisibleThumbnailSweep()
    {
        if (!m_thumbSweepTimer)
        {
            m_thumbSweepTimer = DispatcherTimer();
            m_thumbSweepTimer.Interval(std::chrono::milliseconds(120));
            auto weakThis = get_weak();
            m_thumbSweepTimer.Tick([weakThis](auto&&, auto&&)
            {
                if (auto strong = weakThis.get())
                {
                    strong->m_thumbSweepTimer.Stop();
                    if (!strong->m_isClosing) strong->SweepVisibleRealizedThumbnails();
                }
            });
        }
        // Debounce: sweep shortly after scrolling settles (also runs during long flings)
        m_thumbSweepTimer.Stop();
        m_thumbSweepTimer.Start();
    }

    void MainWindow::SweepVisibleRealizedThumbnails()
    {
        if (!m_items) return;
        int count = static_cast<int>(m_items.Size());
        if (count <= 0) return;
        double scale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
        int iconBucket = std::clamp(static_cast<int>(std::round(160.0 * scale)), 160, 256);
        uint64_t gen = m_thumbGen->load();

        auto sweep = [&](ListViewBase const& view, int sizeBucket)
        {
            if (!view || view.Visibility() != Visibility::Visible) return;
            int first = -1, last = -1;
            if (auto panel = view.ItemsPanelRoot())
            {
                if (auto wrap = panel.try_as<ItemsWrapGrid>())
                {
                    first = wrap.FirstVisibleIndex();
                    last = wrap.LastVisibleIndex();
                }
                else if (auto stack = panel.try_as<ItemsStackPanel>())
                {
                    first = stack.FirstVisibleIndex();
                    last = stack.LastVisibleIndex();
                }
            }
            if (first < 0 || last < 0)
            {
                first = 0;
                last = count - 1;
            }
            first = std::max(0, first - 4);
            last = std::min(count - 1, last + 4);

            std::vector<winrt::Founder::FileItem> missing;
            for (int i = first; i <= last; ++i)
            {
                auto container = view.ContainerFromIndex(i);
                if (!container) continue; // not realized
                auto item = view.ItemFromContainer(container).try_as<winrt::Founder::FileItem>();
                if (!item) item = m_items.GetAt(static_cast<uint32_t>(i));
                if (!item) continue;

                if (item.Thumbnail())
                {
                    SyncContainerThumbnailVisual(container, item);
                    bool tooSmall = false;
                    if (auto wb = item.Thumbnail().try_as<WriteableBitmap>())
                        tooSmall = (wb.PixelWidth() < sizeBucket);
                    if (tooSmall) missing.push_back(item);
                    continue;
                }
                if (item.ThumbnailFailed())
                {
                    // Make sure the fallback glyph is really shown (never a blank tile)
                    SyncContainerThumbnailVisual(container, item);
                    continue;
                }
                missing.push_back(item);
            }
            // Reverse push so LIFO workers decode the first visible items first
            for (auto it = missing.rbegin(); it != missing.rend(); ++it)
                RequestItemThumbnailLazy(*it, sizeBucket, gen);
        };

        sweep(IconGridView(), iconBucket);
        sweep(FileListView(), 48);
        sweep(GalleryFilmstrip(), iconBucket);
    }

    void MainWindow::RequestItemThumbnailLazy(winrt::Founder::FileItem const& item, int sizeBucket, uint64_t generation, bool forceReplace)
    {
        std::wstring path = item.FullPath().c_str();
        int64_t ticks = item.ModifiedTicks();
        bool isDir = item.IsDirectory();
        uint32_t tint = item.TagTintArgb();

        if (auto cached = ::FounderCore::ThumbnailCache::Instance().TryGetCached(path, sizeBucket, ticks, tint))
        {
            item.Thumbnail(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*cached));
            return;
        }

        auto dq = DispatcherQueue();
        auto thumbGen = m_thumbGen;
        auto weakThis = get_weak();
        auto capturedItem = item;
        std::wstring expectedPath = path;
        ::FounderCore::ThumbnailCache::Instance().RequestThumbnailAsync(
            std::move(path),
            sizeBucket,
            ticks,
            isDir,
            tint,
            generation,
            thumbGen,
            [dq, weakThis, capturedItem, expectedPath = std::move(expectedPath), forceReplace](std::shared_ptr<::FounderCore::DecodedThumbnail> decoded)
            {
                auto strong = weakThis.get();
                if (!strong) return;
                {
                    std::lock_guard<std::mutex> lock(strong->m_pendingThumbsMutex);
                    strong->m_pendingThumbs.push_back(PendingThumbUpdate{ capturedItem, expectedPath, std::move(decoded), forceReplace });
                }
                if (!strong->m_thumbFlushScheduled.exchange(true))
                {
                    dq.TryEnqueue([weakThis]()
                    {
                        if (auto s = weakThis.get())
                            s->FlushPendingThumbnails();
                    });
                }
            });
    }

    void MainWindow::FlushPendingThumbnails()
    {
        m_thumbFlushScheduled.store(false);
        std::vector<PendingThumbUpdate> batch;
        {
            std::lock_guard<std::mutex> lock(m_pendingThumbsMutex);
            batch.swap(m_pendingThumbs);
        }
        for (auto& upd : batch)
        {
            if (!upd.item || upd.item.FullPath() != upd.expectedPath) continue;
            // Dropped from the worker queue: not a decode failure. Leave the item as is;
            // the visible-tile sweep re-requests it if it is still blank on screen.
            if (::FounderCore::ThumbnailCache::IsDroppedMarker(upd.decoded)) continue;
            if (upd.decoded)
            {
                bool shouldApply = upd.forceReplace || !upd.item.Thumbnail();
                if (!shouldApply)
                {
                    if (auto existing = upd.item.Thumbnail().try_as<WriteableBitmap>())
                        shouldApply = (upd.decoded->width > existing.PixelWidth());
                }
                if (shouldApply)
                    upd.item.Thumbnail(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*upd.decoded));
            }
            else if (!upd.item.Thumbnail())
            {
                upd.item.ThumbnailFailed(true);
            }
        }
    }

    void MainWindow::RefreshAllVisibleItemTags()
    {
        double dpiScale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
        int mode = CurrentTab().viewMode;
        int sizeBucket = (mode == 1)
            ? 48
            : std::clamp(static_cast<int>(std::round(160.0 * dpiScale)), 160, 256);
        uint64_t thumbGen = m_thumbGen->load();

        if (m_items)
        {
            for (uint32_t i = 0; i < m_items.Size(); ++i)
            {
                auto item = m_items.GetAt(i);
                uint32_t oldTint = item.TagTintArgb();
                std::wstring fullPath = item.FullPath().c_str();
                ApplyTagsToFileItem(item, fullPath, item.IsDirectory());
                if (item.IsDirectory() && item.TagTintArgb() != oldTint)
                {
                    RequestItemThumbnailLazy(item, sizeBucket, thumbGen, true);
                }
            }
        }

        // Also update Miller Column items if Column View is active
        if (mode == 2)
        {
            for (auto const& child : MillerColumnsHost().Children())
            {
                if (auto colBorder = child.try_as<Border>())
                {
                    if (auto lv = colBorder.Child().try_as<ListView>())
                    {
                        for (auto const& raw : lv.Items())
                        {
                            if (auto item = raw.try_as<winrt::Founder::FileItem>())
                            {
                                uint32_t oldTint = item.TagTintArgb();
                                std::wstring fullPath = item.FullPath().c_str();
                                ApplyTagsToFileItem(item, fullPath, item.IsDirectory());
                                if (item.IsDirectory() && item.TagTintArgb() != oldTint)
                                {
                                    RequestItemThumbnailLazy(item, 48, thumbGen, true);
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // macOS Finder-style symmetric elastic icon grid.
    // cols = floor(innerW / kMinTileW), tileW = floor(innerW / cols), with
    // innerW = viewport - padding - 4 DIP. Because tileW is floored,
    // cols * tileW <= innerW always holds, leaving >= 4 DIP of slack against DPI
    // rounding, so the last column can never spuriously wrap (no flicker).
    void MainWindow::UpdateSymmetricIconGrid(double viewportWidth)
    {
        auto wrapGrid = IconGridView().ItemsPanelRoot().try_as<ItemsWrapGrid>();
        if (!wrapGrid) return;

        if (viewportWidth <= 0.0) viewportWidth = IconGridView().ActualWidth();
        auto pad = IconGridView().Padding();
        constexpr double kSafetySlack = 4.0;
        constexpr double kMinTileW = 98.0;
        double innerW = viewportWidth - pad.Left - pad.Right - kSafetySlack;
        if (innerW < 90.0) return;

        int cols = std::max(1, static_cast<int>(std::floor(innerW / kMinTileW)));
        double tileW = std::floor(innerW / static_cast<double>(cols));

        double cur = wrapGrid.ItemWidth();
        if (std::isnan(cur) || std::abs(cur - tileW) >= 1.0)
            wrapGrid.ItemWidth(tileW);
    }

    void MainWindow::CollapseAllExpandedListFolders()
    {
        m_expandedListFolders.clear();
        if (!m_items) return;
        for (int i = static_cast<int>(m_items.Size()) - 1; i >= 0; --i)
        {
            auto item = m_items.GetAt(static_cast<uint32_t>(i));
            if (item.Depth() > 0)
            {
                m_items.RemoveAt(static_cast<uint32_t>(i));
            }
            else if (item.IsExpanded())
            {
                item.IsExpanded(false);
            }
        }
    }

    void MainWindow::ApplyViewMode(int mode)
    {
        if (mode != 1)
            CollapseAllExpandedListFolders();
        CurrentTab().viewMode = mode;
        ViewIconBtn().IsChecked(mode == 0);
        ViewListBtn().IsChecked(mode == 1);
        ViewColumnBtn().IsChecked(mode == 2);
        ViewGalleryBtn().IsChecked(mode == 3);
        CompactViewIconItem().IsChecked(mode == 0);
        CompactViewListItem().IsChecked(mode == 1);
        CompactViewColumnItem().IsChecked(mode == 2);
        CompactViewGalleryItem().IsChecked(mode == 3);
        const wchar_t* compactGlyph = (mode == 1) ? L"\uE8FD" : (mode == 2 ? L"\uE90D" : (mode == 3 ? L"\uE8B9" : L"\uF0E2"));
        ViewCompactIcon().Glyph(compactGlyph);

        IconGridView().Visibility(mode == 0 ? Visibility::Visible : Visibility::Collapsed);
        if (mode == 0) UpdateSymmetricIconGrid(IconGridView().ActualWidth());
        ListViewContainer().Visibility(mode == 1 ? Visibility::Visible : Visibility::Collapsed);
        ColumnViewScroll().Visibility(mode == 2 ? Visibility::Visible : Visibility::Collapsed);
        GalleryViewContainer().Visibility(mode == 3 ? Visibility::Visible : Visibility::Collapsed);

        if (mode == 2 && !m_skipMillerRebuildInApplyViewMode)
            RebuildMillerColumns(CurrentTab().currentPath);
        else if (mode == 3 && m_items.Size() > 0)
        {
            if (GalleryFilmstrip().SelectedIndex() < 0) GalleryFilmstrip().SelectedIndex(0);
            if (auto sel = GalleryFilmstrip().SelectedItem().try_as<winrt::Founder::FileItem>())
                UpdateGalleryStage(sel);
        }
    }

    void MainWindow::RebuildMillerColumns(std::wstring const& rootPath)
    {
        MillerColumnsHost().Children().Clear();
        AppendMillerColumn(rootPath, 0);
    }

    void MainWindow::AppendMillerColumn(std::wstring const& folderPath, int columnIndex)
    {
        while (static_cast<int>(MillerColumnsHost().Children().Size()) > columnIndex)
            MillerColumnsHost().Children().RemoveAtEnd();

        auto const& s = ::FounderCore::SettingsStore::Instance().Get();
        auto entries = ::FounderCore::FileSystemService::ListDirectory(folderPath, s.showHiddenFiles, s.showFileExtensions, s.showDotFiles);
        SortEntries(entries);

        Border colBorder;
        colBorder.Width(256);
        colBorder.BorderBrush(Application::Current().Resources().Lookup(box_value(L"FinderDividerBrush")).try_as<Brush>());
        colBorder.BorderThickness({ 0, 0, 1, 0 });

        ListView lv;
        lv.SelectionMode(ListViewSelectionMode::Single);
        lv.CanDragItems(true);
        lv.DragItemsStarting({ this, &MainWindow::OnItemsDragStarting });
        lv.DragItemsCompleted({ this, &MainWindow::OnItemsDragCompleted });
        lv.Padding({ 4, 6, 4, 6 });
        if (auto style = Application::Current().Resources().TryLookup(box_value(L"FinderListViewItemStyle")).try_as<Style>())
            lv.ItemContainerStyle(style);
        lv.GettingFocus([this, lv](UIElement const&, Input::GettingFocusEventArgs const& args)
        {
            auto dev = args.InputDevice();
            if (dev == Input::FocusInputDeviceKind::Mouse ||
                dev == Input::FocusInputDeviceKind::Touch ||
                dev == Input::FocusInputDeviceKind::Pen)
            {
                m_lastPointerPressTick = GetTickCount64();
                if (auto sv = FindChildScrollViewer(lv))
                    ArmClickScrollLock(sv, 450);
            }
            else if (dev == Input::FocusInputDeviceKind::Keyboard)
            {
                m_lastPointerPressTick = 0;
                ClearClickScrollLock();
            }
        });
        lv.BringIntoViewRequested([this](UIElement const&, BringIntoViewRequestedEventArgs const& args)
        {
            if (IsPointerAutoScrollSuppressed())
                args.Handled(true);
        });
        auto weakThisCol = get_weak();
        lv.Loaded([weakThisCol, lv](auto&&, auto&&)
        {
            if (auto strong = weakThisCol.get())
                strong->AttachNoPointerAutoScrollHook(lv);
        });

        uint64_t gen = m_activeGen->load();
        auto dq = DispatcherQueue();
        auto activeGen = m_activeGen;

        for (auto const& e : entries)
        {
            auto fi = make<FileItem>();
            fi.Name(e.name);
            fi.FullPath(e.fullPath);
            fi.Kind(e.kind);
            fi.SizeText(e.sizeText);
            fi.DateModifiedText(e.dateModifiedText);
            fi.DateCreatedText(e.dateCreatedText);
            fi.Extension(e.extension);
            fi.IsDirectory(e.isDirectory);
            fi.ModifiedTicks(e.modifiedTicks);
            fi.IconGlyph(e.iconGlyph);

            Grid row;
            row.HorizontalAlignment(HorizontalAlignment::Stretch);
            row.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
            row.Padding({ 8, 4, 8, 4 });
            row.DataContext(fi);
            if (e.isDirectory)
            {
                row.AllowDrop(true);
                row.DragOver({ this, &MainWindow::OnItemDragOver });
                row.DragLeave({ this, &MainWindow::OnItemDragLeave });
                row.Drop({ this, &MainWindow::OnItemDrop });
            }
            ColumnDefinition c0, c1, c2;
            c0.Width(GridLengthHelper::Auto());
            c1.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            c2.Width(GridLengthHelper::Auto());
            row.ColumnDefinitions().Append(c0);
            row.ColumnDefinitions().Append(c1);
            row.ColumnDefinitions().Append(c2);

            // Real 18x18 Windows shell icon (instead of generic WinUI FontIcon!)
            Image img;
            img.Width(18);
            img.Height(18);
            img.Stretch(Stretch::Uniform);
            img.Margin({ 0, 0, 8, 0 });
            img.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(img, 0);

            if (auto cached = ::FounderCore::ThumbnailCache::Instance().TryGetCached(e.fullPath, 32, e.modifiedTicks, 0))
            {
                img.Source(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*cached));
            }
            else
            {
                auto capturedImg = img;
                ::FounderCore::ThumbnailCache::Instance().RequestThumbnailAsync(
                    e.fullPath, 32, e.modifiedTicks, e.isDirectory, 0, gen, activeGen,
                    [dq, activeGen, gen, capturedImg](std::shared_ptr<::FounderCore::DecodedThumbnail> dec)
                    {
                        if (!dec || activeGen->load() != gen) return;
                        dq.TryEnqueue([activeGen, gen, capturedImg, dec = std::move(dec)]()
                        {
                            if (activeGen->load() == gen)
                                capturedImg.Source(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*dec));
                        });
                    });
            }

            TextBlock tb;
            tb.Text(e.name);
            tb.FontSize(13);
            tb.TextTrimming(TextTrimming::CharacterEllipsis);
            tb.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(tb, 1);

            row.Children().Append(img);
            auto colTags = ::FounderCore::SettingsStore::Instance().GetTagsForPath(e.fullPath);
            if (!colTags.empty())
            {
                StackPanel nameWrap;
                nameWrap.Orientation(Orientation::Horizontal);
                nameWrap.Spacing(5);
                nameWrap.VerticalAlignment(VerticalAlignment::Center);
                nameWrap.Children().Append(tb);
                StackPanel dots;
                dots.Orientation(Orientation::Horizontal);
                dots.VerticalAlignment(VerticalAlignment::Center);
                for (size_t di = 0; di < colTags.size() && di < 3; ++di)
                {
                    Shapes::Ellipse d;
                    d.Width(8);
                    d.Height(8);
                    if (di > 0) d.Margin({ -3, 0, 0, 0 });
                    d.Fill(SolidColorBrush(ParseHexColor(::FounderCore::SettingsStore::Instance().GetTagColorHex(colTags[di]))));
                    d.Stroke(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(72, 255, 255, 255)));
                    d.StrokeThickness(0.8);
                    dots.Children().Append(d);
                }
                nameWrap.Children().Append(dots);
                Grid::SetColumn(nameWrap, 1);
                row.Children().Append(nameWrap);
            }
            else
            {
                row.Children().Append(tb);
            }

            if (e.isDirectory || ::FounderCore::ZipService::IsZipFilePath(e.fullPath))
            {
                FontIcon chev;
                chev.Glyph(L"\uE76C");
                chev.FontSize(10);
                chev.Opacity(0.55);
                chev.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetColumn(chev, 2);
                row.Children().Append(chev);
            }

            ListViewItem lvi;
            lvi.Content(row);
            lvi.Tag(fi);
            lvi.MinHeight(28);
            lvi.HorizontalAlignment(HorizontalAlignment::Stretch);
            lvi.HorizontalContentAlignment(HorizontalAlignment::Stretch);
            lvi.Margin({ 4, 1, 4, 1 });
            lvi.Padding({ 0, 0, 0, 0 });
            lv.Items().Append(lvi);
        }

        lv.SelectionChanged([this, columnIndex](IInspectable const& sender, SelectionChangedEventArgs const&)
        {
            auto list = sender.as<ListView>();
            if (auto lvi = list.SelectedItem().try_as<ListViewItem>())
            {
                if (auto fi = lvi.Tag().try_as<winrt::Founder::FileItem>())
                {
                    m_selectedMillerPath = fi.FullPath().c_str();
                    ::FounderCore::WindowManager::Instance().UpdateQuickLookIfOpen(m_selectedMillerPath);
                    if (fi.IsDirectory())
                    {
                        AppendMillerColumn(m_selectedMillerPath, columnIndex + 1);
                    }
                    else if (::FounderCore::ZipService::IsZipFilePath(m_selectedMillerPath))
                    {
                        AppendMillerColumn(::FounderCore::ZipService::MakeZipVirtualPath(m_selectedMillerPath, L""), columnIndex + 1);
                    }
                    else
                    {
                        while (static_cast<int>(MillerColumnsHost().Children().Size()) > columnIndex + 1)
                            MillerColumnsHost().Children().RemoveAtEnd();
                        ShowMillerPreviewColumn(fi);
                    }
                }
            }
        });

        lv.DoubleTapped([this](IInspectable const& sender, DoubleTappedRoutedEventArgs const&)
        {
            auto list = sender.as<ListView>();
            if (auto lvi = list.SelectedItem().try_as<ListViewItem>())
            {
                if (auto fi = lvi.Tag().try_as<winrt::Founder::FileItem>())
                {
                    if (!fi.IsDirectory())
                        OpenPathFromUI(fi.FullPath().c_str(), false);
                }
            }
        });

        colBorder.Child(lv);
        MillerColumnsHost().Children().Append(colBorder);
        ColumnViewScroll().ChangeView(ColumnViewScroll().ScrollableWidth(), nullptr, nullptr);
    }

    void MainWindow::ShowMillerPreviewColumn(winrt::Founder::FileItem const& item)
    {
        StackPanel panel;
        panel.Width(280);
        panel.Padding({ 18, 20, 18, 20 });
        panel.Spacing(10);

        Grid previewBox;
        previewBox.Height(160);
        previewBox.HorizontalAlignment(HorizontalAlignment::Center);

        FontIcon bigIcon;
        bigIcon.Glyph(item.IconGlyph());
        bigIcon.FontSize(68);
        bigIcon.HorizontalAlignment(HorizontalAlignment::Center);
        bigIcon.VerticalAlignment(VerticalAlignment::Center);
        previewBox.Children().Append(bigIcon);

        if (auto thumb = ::FounderCore::ThumbnailCache::DecodeShellThumbnail(item.FullPath().c_str(), 192, item.IsDirectory(), item.TagTintArgb()))
        {
            Image img;
            img.Source(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*thumb));
            img.Stretch(Stretch::Uniform);
            bigIcon.Visibility(Visibility::Collapsed);
            previewBox.Children().Append(img);
        }

        TextBlock title;
        title.Text(item.Name());
        title.FontSize(15);
        title.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
        title.TextWrapping(TextWrapping::Wrap);

        TextBlock kind;
        kind.Text(item.Kind() + L" — " + item.SizeText());
        kind.FontSize(12);
        kind.Opacity(0.75);

        TextBlock mod;
        mod.Text(::FounderCore::I18n::HTr(L"修改时间：", L"Modified: ") + item.DateModifiedText());
        mod.FontSize(12);
        mod.Opacity(0.75);

        Button qlBtn;
        qlBtn.Content(box_value(::FounderCore::I18n::HTr(L"快速查看 (Space)", L"Quick Look (Space)")));
        qlBtn.CornerRadius({ 4, 4, 4, 4 });
        std::wstring p = item.FullPath().c_str();
        qlBtn.Click([this, p](auto&&, auto&&)
        {
            ::FounderCore::WindowManager::Instance().ToggleQuickLook(p, [this](int d) { StepSelectionForQuickLook(d); });
        });

        panel.Children().Append(previewBox);
        panel.Children().Append(title);
        panel.Children().Append(kind);
        panel.Children().Append(mod);
        panel.Children().Append(qlBtn);

        MillerColumnsHost().Children().Append(panel);
    }

    void MainWindow::UpdateGalleryStage(winrt::Founder::FileItem const& item)
    {
        if (!item) return;
        GalleryFileName().Text(item.Name());
        GalleryKindSize().Text(item.Kind() + L" · " + item.SizeText());
        GalleryCreatedText().Text(item.DateCreatedText().empty() ? L"--" : item.DateCreatedText());
        GalleryModifiedText().Text(item.DateModifiedText().empty() ? L"--" : item.DateModifiedText());
        auto tag = ::FounderCore::SettingsStore::Instance().GetTagForPath(item.FullPath().c_str());
        GalleryTagText().Text(tag.empty() ? ::FounderCore::I18n::HTr(L"无", L"None") : winrt::hstring(tag));
        std::wstring path = item.FullPath().c_str();
        bool isZipEntry = ::FounderCore::ZipService::IsZipVirtualPath(path);
        if (isZipEntry)
        {
            GalleryPathText().Text(::FounderCore::ZipService::GetParentPath(path));
        }
        else
        {
            std::filesystem::path fp(path);
            GalleryPathText().Text(fp.parent_path().wstring());
        }
        GalleryFallbackIcon().Glyph(item.IconGlyph());

        auto kind = ::FounderCore::PreviewHost::ClassifyFile(path, item.IsDirectory());
        if (kind == ::FounderCore::PreviewKind::Image && !isZipEntry)
        {
            GalleryPreviewImage().MaxWidth(10000.0);
            GalleryPreviewImage().MaxHeight(10000.0);
            BitmapImage bmp;
            bmp.DecodePixelWidth(1200);
            bmp.UriSource(Windows::Foundation::Uri(L"file:///" + path));
            GalleryPreviewImage().Source(bmp);
            GalleryFallbackIcon().Visibility(Visibility::Collapsed);
            GalleryPreviewImage().Visibility(Visibility::Visible);
        }
        else if (kind == ::FounderCore::PreviewKind::Image && isZipEntry)
        {
            if (auto thumb = ::FounderCore::ThumbnailCache::DecodeShellThumbnail(path, 256, false, 0))
            {
                GalleryPreviewImage().MaxWidth(256.0);
                GalleryPreviewImage().MaxHeight(256.0);
                GalleryPreviewImage().Source(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*thumb));
                GalleryFallbackIcon().Visibility(Visibility::Collapsed);
                GalleryPreviewImage().Visibility(Visibility::Visible);
            }
            auto dq = DispatcherQueue();
            auto weakThis = get_weak();
            std::thread([weakThis, dq, path]()
            {
                std::wstring extracted;
                if (::FounderCore::ZipService::ExtractEntryToTempCache(path, extracted) && !extracted.empty())
                {
                    dq.TryEnqueue([weakThis, path, extracted]()
                    {
                        if (auto strong = weakThis.get())
                        {
                            auto sel = strong->GalleryFilmstrip().SelectedItem().try_as<winrt::Founder::FileItem>();
                            if (sel && std::wstring(sel.FullPath().c_str()) == path)
                            {
                                strong->GalleryPreviewImage().MaxWidth(10000.0);
                                strong->GalleryPreviewImage().MaxHeight(10000.0);
                                BitmapImage bmp;
                                bmp.DecodePixelWidth(1200);
                                bmp.UriSource(Windows::Foundation::Uri(L"file:///" + extracted));
                                strong->GalleryPreviewImage().Source(bmp);
                                strong->GalleryFallbackIcon().Visibility(Visibility::Collapsed);
                                strong->GalleryPreviewImage().Visibility(Visibility::Visible);
                            }
                        }
                    });
                }
            }).detach();
        }
        else if (auto thumb = ::FounderCore::ThumbnailCache::DecodeShellThumbnail(path, 256, item.IsDirectory(), item.TagTintArgb()))
        {
            GalleryPreviewImage().MaxWidth(256.0);
            GalleryPreviewImage().MaxHeight(256.0);
            GalleryPreviewImage().Source(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*thumb));
            GalleryFallbackIcon().Visibility(Visibility::Collapsed);
            GalleryPreviewImage().Visibility(Visibility::Visible);
        }
        else
        {
            GalleryPreviewImage().Source(nullptr);
            GalleryPreviewImage().Visibility(Visibility::Collapsed);
            GalleryFallbackIcon().Visibility(Visibility::Visible);
        }
    }

    void MainWindow::RebuildSidebar()
    {
        ResetSidebarDragVisuals();
        auto const& s = ::FounderCore::SettingsStore::Instance().Get();
        m_favoriteItems.Clear();
        m_locationItems.Clear();
        m_tagItems.Clear();

        struct FavDef { std::wstring key; std::wstring title; std::wstring path; std::wstring glyph; bool isPinned; };
        std::vector<FavDef> available;

        auto pushBuiltin = [&](bool enabled, std::wstring key, std::wstring title, std::wstring path, std::wstring glyph)
        {
            if (!enabled || path.empty()) return;
            available.push_back(FavDef{ std::move(key), std::move(title), std::move(path), std::move(glyph), false });
        };

        pushBuiltin(s.showRecents, L"RECENTS", ::FounderCore::I18n::Tr(L"最近使用", L"Recents"), L"RECENTS", L"\uE823");
        pushBuiltin(s.showApplications, L"APPS", ::FounderCore::I18n::Tr(L"应用程序", L"Applications"), L"APPS", L"\uE71D");
        pushBuiltin(s.showDesktop, L"DESKTOP", ::FounderCore::I18n::Tr(L"桌面", L"Desktop"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Desktop), L"\uE7F4");
        pushBuiltin(s.showDocuments, L"DOCUMENTS", ::FounderCore::I18n::Tr(L"文稿", L"Documents"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Documents), L"\uE8A5");
        pushBuiltin(s.showDownloads, L"DOWNLOADS", ::FounderCore::I18n::Tr(L"下载", L"Downloads"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Downloads), L"\uE896");
        pushBuiltin(s.showVideos, L"VIDEOS", ::FounderCore::I18n::Tr(L"视频", L"Videos"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Videos), L"\uE714");
        pushBuiltin(s.showMusic, L"MUSIC", ::FounderCore::I18n::Tr(L"音乐", L"Music"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Music), L"\uE8D6");
        pushBuiltin(s.showPictures, L"PICTURES", ::FounderCore::I18n::Tr(L"图片", L"Pictures"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Pictures), L"\uEB9F");
        {
            std::wstring homePath = ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Profile);
            std::wstring homeLabel = FolderDisplayName(homePath);
            if (homeLabel.empty()) homeLabel = ::FounderCore::I18n::Tr(L"主目录", L"Home");
            pushBuiltin(s.showHome, L"HOME", homeLabel, homePath, L"\uE80F");
        }

        for (auto const& pinned : s.pinnedFolders)
        {
            if (pinned == L"THIS_PC")
            {
                available.push_back(FavDef{ L"PIN:THIS_PC", ::FounderCore::I18n::Tr(L"此电脑", L"This PC"), L"THIS_PC", L"\uE7F8", true });
            }
            else if (std::filesystem::exists(pinned))
            {
                std::wstring glyph = (pinned.size() <= 3 && pinned.size() >= 2 && pinned[1] == L':') ? L"\uEDA2" : L"\uE8B7";
                available.push_back(FavDef{ L"PIN:" + pinned, FolderDisplayName(pinned), pinned, glyph, true });
            }
        }

        // Apply custom drag-reordered order if saved
        std::vector<FavDef> ordered;
        std::vector<bool> used(available.size(), false);
        for (auto const& key : s.sidebarFavoritesOrder)
        {
            for (size_t i = 0; i < available.size(); ++i)
            {
                if (!used[i] && _wcsicmp(available[i].key.c_str(), key.c_str()) == 0)
                {
                    ordered.push_back(available[i]);
                    used[i] = true;
                    break;
                }
            }
        }
        for (size_t i = 0; i < available.size(); ++i)
        {
            if (!used[i]) ordered.push_back(available[i]);
        }

        for (auto const& f : ordered)
        {
            auto si = make<SidebarItem>();
            si.Title(f.title);
            si.Path(f.path);
            si.IconGlyph(f.glyph);
            si.Section(f.key); // store stable key for drag-reorder persistence
            si.IsPinned(f.isPinned);
            m_favoriteItems.Append(si);
        }
        FavoritesSection().Visibility(m_favoriteItems.Size() > 0 ? Visibility::Visible : Visibility::Collapsed);

        // Locations
        auto addLoc = [&](std::wstring const& title, std::wstring const& path, std::wstring const& glyph, bool canEject = false)
        {
            auto si = make<SidebarItem>();
            si.Title(title);
            si.Path(path);
            si.IconGlyph(glyph);
            si.Section(L"LOC");
            si.CanEject(canEject);
            m_locationItems.Append(si);
        };

        if (s.showThisPC) addLoc(::FounderCore::I18n::Tr(L"此电脑", L"This PC"), L"THIS_PC", L"\uE7F8", false);
        for (auto const& d : ::FounderCore::FileSystemService::GetDrives())
        {
            bool isEjectable = (d.driveType == DRIVE_REMOVABLE || d.driveType == DRIVE_CDROM);
            if (isEjectable && !s.showExternalDisks) continue;
            if (!isEjectable && !s.showLocalDisks) continue;
            std::wstring glyph = (d.driveType == DRIVE_CDROM) ? L"\uE958"
                               : ((d.driveType == DRIVE_REMOVABLE) ? L"\uE88E" : L"\uEDA2");
            addLoc(d.displayName, d.rootPath, glyph, isEjectable);
        }
        if (s.showNetwork) addLoc(::FounderCore::I18n::Tr(L"网络", L"Network"), L"founder://network", L"\uE968");
        if (s.showRecycleBin) addLoc(::FounderCore::I18n::Tr(L"回收站", L"Recycle Bin"), L"founder://recyclebin", L"\uE74D");
        LocationsSection().Visibility(m_locationItems.Size() > 0 ? Visibility::Visible : Visibility::Collapsed);

        if (s.showTagsSection)
        {
            for (auto const& td : ::FounderCore::SettingsStore::Instance().TagDefinitions())
            {
                if (!td.showInSidebar) continue;
                auto ti = make<SidebarItem>();
                ti.Title(td.name);
                ti.Path(L"TAG:" + td.name);
                ti.TagColorHex(td.colorHex);
                ti.IsTag(true);
                ti.Section(L"TAG");
                m_tagItems.Append(ti);
            }
        }
        TagsSection().Visibility((s.showTagsSection && m_tagItems.Size() > 0) ? Visibility::Visible : Visibility::Collapsed);
        SyncSidebarSelection();
    }

    void MainWindow::SyncSidebarSelection()
    {
        if (m_suppressSidebarNav || m_tabs.empty()) return;
        m_suppressSidebarNav = true;

        auto normalizePath = [](std::wstring p) -> std::wstring
        {
            while (p.size() > 1 && (p.back() == L'\\' || p.back() == L'/'))
            {
                if (p.size() == 3 && p[1] == L':') break; // Keep drive root like C:\
                p.pop_back();
            }
            return p;
        };

        std::wstring cur = normalizePath(CurrentTab().currentPath);
        int favIdx = -1;
        int locIdx = -1;
        int tagIdx = -1;

        for (uint32_t i = 0; i < m_favoriteItems.Size(); ++i)
        {
            std::wstring p = normalizePath(m_favoriteItems.GetAt(i).Path().c_str());
            if (_wcsicmp(p.c_str(), cur.c_str()) == 0) { favIdx = static_cast<int>(i); break; }
        }
        if (favIdx < 0)
        {
            for (uint32_t i = 0; i < m_locationItems.Size(); ++i)
            {
                std::wstring p = normalizePath(m_locationItems.GetAt(i).Path().c_str());
                if (_wcsicmp(p.c_str(), cur.c_str()) == 0) { locIdx = static_cast<int>(i); break; }
            }
        }
        if (favIdx < 0 && locIdx < 0)
        {
            for (uint32_t i = 0; i < m_tagItems.Size(); ++i)
            {
                std::wstring p = normalizePath(m_tagItems.GetAt(i).Path().c_str());
                if (_wcsicmp(p.c_str(), cur.c_str()) == 0) { tagIdx = static_cast<int>(i); break; }
            }
        }

        if (auto lv = FavoritesListView()) lv.SelectedIndex(favIdx);
        if (auto lv = LocationsListView()) lv.SelectedIndex(locIdx);
        if (auto lv = TagsListView()) lv.SelectedIndex(tagIdx);
        m_suppressSidebarNav = false;
    }

    void MainWindow::OnSidebarFavoriteClick(IInspectable const&, ItemClickEventArgs const& e)
    {
        if (m_suppressSidebarNav) return;
        if (auto si = e.ClickedItem().try_as<winrt::Founder::SidebarItem>())
        {
            NavigateTo(si.Path().c_str());
        }
    }

    void MainWindow::OnSidebarLocationClick(IInspectable const&, ItemClickEventArgs const& e)
    {
        if (m_suppressSidebarNav) return;
        if (auto si = e.ClickedItem().try_as<winrt::Founder::SidebarItem>())
        {
            NavigateTo(si.Path().c_str());
        }
    }

    void MainWindow::OnSidebarEjectClick(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto btn = sender.try_as<Button>())
        {
            std::wstring driveRoot = winrt::unbox_value_or<hstring>(btn.Tag(), L"").c_str();
            if (!driveRoot.empty())
                EjectDriveAsync(driveRoot);
        }
    }

    void MainWindow::EjectDriveAsync(std::wstring const& driveRoot)
    {
        if (driveRoot.size() < 2) return;
        wchar_t targetLetter = static_cast<wchar_t>(towupper(driveRoot[0]));

        // Release any directory handle / watcher if current tab is browsing this drive
        std::wstring cur = CurrentTab().currentPath;
        if (cur.size() >= 2 && static_cast<wchar_t>(towupper(cur[0])) == targetLetter && cur[1] == L':')
        {
            NavigateTo(L"THIS_PC");
        }

        auto dq = DispatcherQueue();
        auto weak = get_weak();
        std::thread([weak, dq, driveRoot]()
        {
            ::FounderCore::FileSystemService::EjectVolume(driveRoot);
            dq.TryEnqueue([weak]()
            {
                if (auto strong = weak.get())
                {
                    strong->RebuildSidebar();
                    if (strong->CurrentTab().currentPath == L"THIS_PC")
                        strong->RefreshCurrentDirectory(L"", true);
                }
            });
        }).detach();
    }

    void MainWindow::OnSidebarTagClick(IInspectable const&, ItemClickEventArgs const& e)
    {
        if (m_suppressSidebarNav) return;
        if (auto si = e.ClickedItem().try_as<winrt::Founder::SidebarItem>())
        {
            NavigateTo(si.Path().c_str());
        }
    }

    void MainWindow::AnimateSidebarReorderGap(ListView const& lv, int count, int sourceIndex, int targetIndex)
    {
        if (!lv || count <= 0) return;
        for (int i = 0; i < count; ++i)
        {
            auto container = lv.ContainerFromIndex(i).try_as<UIElement>();
            if (!container) continue;
            float shiftY = 0.0f;
            if (sourceIndex >= 0)
            {
                if (i == sourceIndex)
                {
                    container.Opacity(0.0);
                    continue;
                }
                if (sourceIndex < targetIndex && i > sourceIndex && i <= targetIndex)
                    shiftY = -32.0f;
                else if (sourceIndex > targetIndex && i >= targetIndex && i < sourceIndex)
                    shiftY = 32.0f;
            }
            else if (targetIndex >= 0 && i >= targetIndex)
            {
                shiftY = 32.0f;
            }
            try
            {
                Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(container, true);
                auto vis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(container);
                auto comp = vis.Compositor();
                auto ease = comp.CreateCubicBezierEasingFunction({ 0.2f, 0.9f }, { 0.2f, 1.0f });
                auto anim = comp.CreateScalarKeyFrameAnimation();
                anim.InsertKeyFrame(1.0f, shiftY, ease);
                anim.Duration(std::chrono::milliseconds(140));
                vis.StartAnimation(L"Translation.Y", anim);
            }
            catch (...) {}
        }
    }

    namespace
    {
        std::wstring NormalizeComparePath(std::wstring p)
        {
            while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
                p.pop_back();
            for (auto& ch : p)
            {
                if (ch == L'/') ch = L'\\';
                ch = static_cast<wchar_t>(towlower(ch));
            }
            return p;
        }

        bool IsSelfOrDescendantPath(std::vector<std::wstring> const& srcPaths, std::wstring const& destFolder)
        {
            std::wstring normDest = NormalizeComparePath(destFolder);
            if (normDest.empty()) return true;
            for (auto const& src : srcPaths)
            {
                std::wstring normSrc = NormalizeComparePath(src);
                if (normSrc.empty()) continue;
                if (normDest == normSrc) return true;
                std::wstring prefix = normSrc;
                if (prefix.back() != L'\\') prefix.push_back(L'\\');
                if (normDest.size() > prefix.size() && normDest.compare(0, prefix.size(), prefix) == 0)
                    return true;
            }
            return false;
        }

        std::vector<std::wstring> ExtractFounderPathsFromDataView(Windows::ApplicationModel::DataTransfer::DataPackageView const& dv)
        {
            std::vector<std::wstring> result;
            if (!dv || !dv.Properties().HasKey(L"FounderPaths")) return result;
            auto txt = unbox_value<hstring>(dv.Properties().Lookup(L"FounderPaths"));
            std::wstringstream ss(txt.c_str());
            std::wstring line;
            while (std::getline(ss, line))
            {
                if (!line.empty() && line.back() == L'\r') line.pop_back();
                if (!line.empty()) result.push_back(line);
            }
            return result;
        }

        bool ShouldMoveByDefault(std::vector<std::wstring> const& srcPaths, std::wstring const& destFolder)
        {
            if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) return false;
            if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) return true;
            if (!srcPaths.empty() && srcPaths.front().size() >= 2 && destFolder.size() >= 2 &&
                srcPaths.front()[1] == L':' && destFolder[1] == L':')
            {
                if (towupper(srcPaths.front()[0]) != towupper(destFolder[0]))
                    return false;
            }
            return true;
        }

        Windows::ApplicationModel::DataTransfer::DataPackageOperation ResolveDropOperation(
            Windows::ApplicationModel::DataTransfer::DataPackageOperation allowed,
            bool wantMove)
        {
            using Op = Windows::ApplicationModel::DataTransfer::DataPackageOperation;
            bool canMove = (allowed & Op::Move) != Op::None;
            bool canCopy = (allowed & Op::Copy) != Op::None;
            if (wantMove)
            {
                if (canMove) return Op::Move;
                if (canCopy) return Op::Copy;
                return Op::None;
            }
            if (canCopy) return Op::Copy;
            if (canMove) return Op::Move;
            return Op::None;
        }

        bool IsWritableDirectoryDropTarget(std::wstring const& path)
        {
            if (path.empty()) return false;
            auto cap = ::FounderCore::FileSystemService::GetItemCapabilities(path);
            if (cap.isVirtual || cap.isReadOnlyVolume) return false;
            std::error_code ec;
            return std::filesystem::is_directory(path, ec);
        }

        int HitTestListViewRow(ListView const& lv, int count, Windows::Foundation::Point const& pt, double& outLocalY, double& outRowH)
        {
            outLocalY = 0.0;
            outRowH = 32.0;
            if (!lv || count <= 0) return -1;
            for (int i = 0; i < count; ++i)
            {
                auto container = lv.ContainerFromIndex(i).try_as<FrameworkElement>();
                if (!container) continue;
                try
                {
                    auto t = container.TransformToVisual(lv);
                    auto topLeft = t.TransformPoint({ 0.0f, 0.0f });
                    double h = container.ActualHeight();
                    if (h <= 0.0) h = 32.0;
                    if (pt.Y >= topLeft.Y && pt.Y < topLeft.Y + h)
                    {
                        outLocalY = pt.Y - topLeft.Y;
                        outRowH = h;
                        return i;
                    }
                }
                catch (...) {}
            }
            return -1;
        }
    }

    void MainWindow::ResetSidebarReorderGap(ListView const& lv, int count)
    {
        if (!lv) return;
        for (int i = 0; i < count; ++i)
        {
            auto container = lv.ContainerFromIndex(i).try_as<FrameworkElement>();
            if (!container) continue;
            container.Opacity(1.0);
            container.Margin({ 0, 0, 0, 0 });
            try
            {
                Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(container, true);
                auto vis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(container);
                vis.StopAnimation(L"Translation.Y");
                vis.Properties().InsertVector3(L"Translation", { 0.0f, 0.0f, 0.0f });
            }
            catch (...) {}
        }
    }

    void MainWindow::HighlightSidebarDropContainer(Control const& container)
    {
        if (m_hoveredSidebarDropContainer == container) return;
        if (m_hoveredSidebarDropContainer)
        {
            m_hoveredSidebarDropContainer.ClearValue(Control::BackgroundProperty());
            m_hoveredSidebarDropContainer.ClearValue(Control::BorderBrushProperty());
            m_hoveredSidebarDropContainer.ClearValue(Control::BorderThicknessProperty());
            m_hoveredSidebarDropContainer = nullptr;
        }
        if (container)
        {
            m_hoveredSidebarDropContainer = container;
            if (auto accent = Application::Current().Resources().TryLookup(box_value(L"AccentFillColorDefaultBrush")).try_as<Brush>())
                container.BorderBrush(accent);
            if (auto subtle = Application::Current().Resources().TryLookup(box_value(L"SubtleFillColorSecondaryBrush")).try_as<Brush>())
                container.Background(subtle);
            container.BorderThickness({ 1.5, 1.5, 1.5, 1.5 });
        }
    }

    float MainWindow::MeasureFavoritesRowHeight()
    {
        auto lv = FavoritesListView();
        int count = static_cast<int>(m_favoriteItems.Size());
        auto pitchOf = [](FrameworkElement const& c) -> float
        {
            if (!c) return 0.0f;
            double h = c.ActualHeight();
            if (h <= 0.0) return 0.0f;
            auto m = c.Margin();
            return static_cast<float>(h + m.Top + m.Bottom);
        };
        if (lv && count >= 2)
        {
            auto c0 = lv.ContainerFromIndex(0).try_as<FrameworkElement>();
            auto c1 = lv.ContainerFromIndex(1).try_as<FrameworkElement>();
            float p0 = pitchOf(c0);
            float p1 = pitchOf(c1);
            if (p0 > 0.0f && p1 > 0.0f) return (p0 + p1) * 0.5f;
            if (p0 > 0.0f) return p0;
        }
        if (lv && count >= 1)
        {
            float p0 = pitchOf(lv.ContainerFromIndex(0).try_as<FrameworkElement>());
            if (p0 > 0.0f) return p0;
        }
        return 32.0f;
    }

    namespace
    {
        void AnimateSidebarContainerTranslationY(UIElement const& container, float dy)
        {
            if (!container) return;
            try
            {
                Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(container, true);
                auto vis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(container);
                auto comp = vis.Compositor();
                auto ease = comp.CreateCubicBezierEasingFunction({ 0.2f, 0.9f }, { 0.2f, 1.0f });
                auto anim = comp.CreateScalarKeyFrameAnimation();
                anim.InsertKeyFrame(1.0f, dy, ease);
                anim.Duration(std::chrono::milliseconds(140));
                vis.StartAnimation(L"Translation.Y", anim);
            }
            catch (...) {}
        }

        void SnapSidebarContainerTranslation(UIElement const& container)
        {
            if (!container) return;
            try
            {
                Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(container, true);
                auto vis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(container);
                vis.StopAnimation(L"Translation.Y");
                vis.Properties().InsertVector3(L"Translation", { 0.0f, 0.0f, 0.0f });
            }
            catch (...) {}
        }
    }

    // mode 1 = internal Favorites reorder (total height unchanged), mode 2 = external / Locations pin (adds exactly 1 row)
    void MainWindow::ApplyFavoritesDragSpace(int insertIdx, int mode, float rowH)
    {
        auto lv = FavoritesListView();
        if (!lv) return;
        int count = static_cast<int>(m_favoriteItems.Size());
        int srcIdx = (mode == 1) ? m_dragSourceFavIndex : -1;
        if (mode == 1 && (srcIdx < 0 || srcIdx >= count)) mode = 2;
        insertIdx = (mode == 1)
            ? std::clamp(insertIdx, 0, std::max(0, count - 1))
            : std::clamp(insertIdx, 0, count);

        if (m_favSpaceMode == mode && m_favSpaceInsertIndex == insertIdx && std::abs(m_favSpaceRowH - rowH) < 0.01f)
        {
            if (mode == 1 && m_draggedFavoriteContainer) m_draggedFavoriteContainer.Opacity(0.0);
            return;
        }
        m_favSpaceMode = mode;
        m_favSpaceInsertIndex = insertIdx;
        m_favSpaceRowH = rowH;

        for (int i = 0; i < count; ++i)
        {
            auto container = lv.ContainerFromIndex(i).try_as<UIElement>();
            if (!container) continue;
            float dy = 0.0f;
            if (mode == 1)
            {
                if (i == srcIdx) dy = 0.0f;
                else if (insertIdx > srcIdx && i > srcIdx && i <= insertIdx) dy = -rowH;
                else if (insertIdx < srcIdx && i >= insertIdx && i < srcIdx) dy = rowH;
            }
            else
            {
                dy = (i >= insertIdx) ? rowH : 0.0f;
            }
            AnimateSidebarContainerTranslationY(container, dy);
        }

        if (mode == 1)
        {
            if (auto src = lv.ContainerFromIndex(srcIdx).try_as<UIElement>())
            {
                src.Opacity(0.0);
                m_draggedFavoriteContainer = src.try_as<FrameworkElement>();
            }
            if (auto spacer = FavoritesDragSpacer()) spacer.Height(0.0);
            if (m_favListExpandedForSpace)
            {
                lv.ClearValue(FrameworkElement::HeightProperty());
                lv.Margin({ 0, 0, 0, 0 });
                m_favListExpandedForSpace = false;
            }
        }
        else
        {
            // STRICTLY one row: set, never accumulate.
            if (auto spacer = FavoritesDragSpacer()) spacer.Height(static_cast<double>(rowH));
            // Let rows translated downward paint into the spacer area instead of being clipped by the ListView.
            if (!m_favListExpandedForSpace)
            {
                double baseH = lv.ActualHeight();
                if (baseH > 0.0)
                {
                    lv.Height(baseH + rowH);
                    lv.Margin({ 0, 0, 0, -static_cast<double>(rowH) });
                    m_favListExpandedForSpace = true;
                }
            }
        }
        EnsureSidebarDragWatchdog();
    }

    void MainWindow::ClearFavoritesDragSpace()
    {
        auto lv = FavoritesListView();
        if (lv)
        {
            int count = static_cast<int>(m_favoriteItems.Size());
            for (int i = 0; i < count; ++i)
            {
                auto container = lv.ContainerFromIndex(i).try_as<UIElement>();
                if (!container) continue;
                if (m_favSpaceMode != 0)
                    AnimateSidebarContainerTranslationY(container, 0.0f);
                else
                    SnapSidebarContainerTranslation(container);
            }
            if (m_favListExpandedForSpace)
            {
                lv.ClearValue(FrameworkElement::HeightProperty());
                lv.Margin({ 0, 0, 0, 0 });
                m_favListExpandedForSpace = false;
            }
        }
        if (auto spacer = FavoritesDragSpacer()) spacer.Height(0.0);
        m_favSpaceMode = 0;
        m_favSpaceInsertIndex = -1;
        m_favSpaceRowH = 0.0f;
    }

    bool MainWindow::IsCursorInsideFavoritesDragArea()
    {
        try
        {
            auto section = FavoritesSection();
            if (!section || !m_hwnd) return false;
            POINT pt{};
            if (!GetCursorPos(&pt)) return false;
            RECT wr{};
            GetWindowRect(m_hwnd, &wr);
            // Convert screen px -> client px -> XAML DIPs
            POINT client{ pt.x, pt.y };
            ScreenToClient(m_hwnd, &client);
            double scale = 1.0;
            if (auto root = Content().try_as<FrameworkElement>())
                if (root.XamlRoot()) scale = root.XamlRoot().RasterizationScale();
            if (scale <= 0.0) scale = 1.0;
            Windows::Foundation::Point dip{ static_cast<float>(client.x / scale), static_cast<float>(client.y / scale) };
            auto origin = section.TransformToVisual(Content().try_as<UIElement>()).TransformPoint({ 0.0f, 0.0f });
            double x = dip.X - origin.X;
            double y = dip.Y - origin.Y;
            return x >= -2.0 && y >= -2.0 && x <= section.ActualWidth() + 2.0 && y <= section.ActualHeight() + 2.0;
        }
        catch (...) { return false; }
    }

    void MainWindow::EnsureSidebarDragWatchdog()
    {
        if (!m_sidebarDragWatchdog)
        {
            m_sidebarDragWatchdog = DispatcherTimer();
            m_sidebarDragWatchdog.Interval(std::chrono::milliseconds(120));
            m_sidebarDragWatchdog.Tick([this](auto&&, auto&&)
            {
                bool leftDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
                bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
                if (!leftDown || escDown)
                {
                    // Drag ended (dropped elsewhere, cancelled with Escape, or aborted outside the window).
                    ResetSidebarDragVisuals();
                    m_sidebarDragWatchdog.Stop();
                    return;
                }
                if (m_favSpaceMode != 0 && !IsCursorInsideFavoritesDragArea())
                    ClearFavoritesDragSpace();
                if (m_favSpaceMode == 0 && !m_draggingSidebarItem && m_hoveredSidebarDropContainer == nullptr)
                    m_sidebarDragWatchdog.Stop();
            });
        }
        if (!m_sidebarDragWatchdog.IsEnabled()) m_sidebarDragWatchdog.Start();
    }

    void MainWindow::ResetSidebarDragVisuals()
    {
        ClearFavoritesDragSpace();
        HighlightSidebarDropContainer(nullptr);
        ResetSidebarReorderGap(FavoritesListView(), static_cast<int>(m_favoriteItems.Size()));
        ResetSidebarReorderGap(LocationsListView(), static_cast<int>(m_locationItems.Size()));
        ResetSidebarReorderGap(TagsListView(), static_cast<int>(m_tagItems.Size()));
        if (auto lv = FavoritesListView())
        {
            for (uint32_t i = 0; i < m_favoriteItems.Size(); ++i)
            {
                if (auto c = lv.ContainerFromIndex(i).try_as<UIElement>()) c.Opacity(1.0);
            }
        }
        if (m_draggedFavoriteContainer)
        {
            m_draggedFavoriteContainer.Opacity(1.0);
            m_draggedFavoriteContainer = nullptr;
        }
        if (m_draggedTagContainer)
        {
            m_draggedTagContainer.Opacity(1.0);
            m_draggedTagContainer = nullptr;
        }
        if (auto spacer = FavoritesDragSpacer()) spacer.Height(0.0);
        m_dragTargetFavIndex = -1;
        m_dragFavDropMode = 0;
        m_hoveredLocationIndex = -1;
    }

    void MainWindow::OnFavoritesDragStarting(IInspectable const&, DragItemsStartingEventArgs const& e)
    {
        m_draggingSidebarItem = true;
        m_draggingSidebarSection = L"Favorites";
        m_draggingFavoritePath.clear();
        m_draggingSidebarPath.clear();
        m_dragSourceFavIndex = -1;
        m_dragTargetFavIndex = -1;
        m_dragFavDropMode = 0;
        for (auto const& obj : e.Items())
        {
            if (auto si = obj.try_as<winrt::Founder::SidebarItem>())
            {
                m_draggingFavoritePath = si.Path().c_str();
                m_draggingSidebarPath = m_draggingFavoritePath;
                for (uint32_t i = 0; i < m_favoriteItems.Size(); ++i)
                {
                    if (m_favoriteItems.GetAt(i) == si) { m_dragSourceFavIndex = static_cast<int>(i); break; }
                }
                if (auto container = FavoritesListView().ContainerFromItem(si).try_as<FrameworkElement>())
                {
                    m_draggedFavoriteContainer = container;
                    container.Opacity(0.0);
                }
                e.Data().Properties().Insert(L"FounderSidebarKey", box_value(m_draggingFavoritePath));
                e.Data().RequestedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
                EnsureSidebarDragWatchdog();
                break;
            }
        }
    }

    void MainWindow::OnFavoritesDragCompleted(ListViewBase const&, DragItemsCompletedEventArgs const& e)
    {
        std::wstring draggedPath = m_draggingFavoritePath;
        ResetSidebarDragVisuals();
        m_draggingSidebarItem = false;
        m_draggingFavoritePath.clear();
        m_draggingSidebarPath.clear();
        m_draggingSidebarSection.clear();
        m_dragSourceFavIndex = -1;

        if (!draggedPath.empty() && e.DropResult() == Windows::ApplicationModel::DataTransfer::DataPackageOperation::None)
        {
            POINT cursor{};
            RECT winRc{};
            if (GetCursorPos(&cursor) && m_hwnd && GetWindowRect(m_hwnd, &winRc))
            {
                bool outsideWindow = !PtInRect(&winRc, cursor);
                if (outsideWindow && ::FounderCore::SettingsStore::Instance().IsPinned(draggedPath))
                {
                    ::FounderCore::SettingsStore::Instance().UnpinFolder(draggedPath);
                }
            }
        }
    }

    void MainWindow::OnLocationsDragStarting(IInspectable const&, DragItemsStartingEventArgs const& e)
    {
        m_draggingSidebarItem = true;
        m_draggingSidebarSection = L"Locations";
        m_draggingSidebarPath.clear();
        m_dragSourceFavIndex = -1;
        m_dragTargetFavIndex = -1;
        m_dragFavDropMode = 0;
        for (auto const& obj : e.Items())
        {
            if (auto si = obj.try_as<winrt::Founder::SidebarItem>())
            {
                std::wstring p = si.Path().c_str();
                e.Data().Properties().Insert(L"FounderSidebarKey", box_value(p));
                if (!p.empty() && p.rfind(L"founder://", 0) != 0)
                {
                    m_draggingSidebarPath = p;
                    e.Data().RequestedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Link);
                    EnsureSidebarDragWatchdog();
                }
                else
                {
                    e.Data().RequestedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
                }
                break;
            }
        }
    }

    void MainWindow::OnLocationsDragCompleted(ListViewBase const&, DragItemsCompletedEventArgs const&)
    {
        ResetSidebarDragVisuals();
        m_draggingSidebarItem = false;
        m_draggingSidebarSection.clear();
        m_draggingSidebarPath.clear();
        m_dragSourceFavIndex = -1;
    }

    void MainWindow::OnLocationsDragOver(IInspectable const&, DragEventArgs const& e)
    {
        if (::FounderCore::DragFlockOverlay::Instance().IsActive())
            e.DragUIOverride().IsContentVisible(false);
        // Sidebar internal drags (Favorites / Locations / Tags) cannot drop onto Locations
        if (m_draggingSidebarItem || e.DataView().Properties().HasKey(L"FounderSidebarKey"))
        {
            HighlightSidebarDropContainer(nullptr);
            m_hoveredLocationIndex = -1;
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
            return;
        }

        bool hasFiles = e.DataView().Properties().HasKey(L"FounderPaths") ||
            e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems());
        if (!hasFiles || m_locationItems.Size() == 0)
        {
            HighlightSidebarDropContainer(nullptr);
            m_hoveredLocationIndex = -1;
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
            return;
        }

        auto pt = e.GetPosition(LocationsListView());
        double localY = 0.0, rowH = 32.0;
        int rowIdx = HitTestListViewRow(LocationsListView(), static_cast<int>(m_locationItems.Size()), pt, localY, rowH);
        if (rowIdx < 0 || rowIdx >= static_cast<int>(m_locationItems.Size()))
        {
            HighlightSidebarDropContainer(nullptr);
            m_hoveredLocationIndex = -1;
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
            return;
        }

        auto si = m_locationItems.GetAt(static_cast<uint32_t>(rowIdx));
        std::wstring locPath = si.Path().c_str();
        std::wstring locTitle = si.Title().c_str();
        std::vector<std::wstring> srcPaths = ExtractFounderPathsFromDataView(e.DataView());
        if (srcPaths.empty()) srcPaths = m_draggedPaths;

        if (locPath == L"founder://recyclebin")
        {
            // Dropping onto Recycle Bin -> Move to Recycle Bin
            bool anyDeletable = srcPaths.empty(); // external Explorer drag
            for (auto const& p : srcPaths)
            {
                if (::FounderCore::FileSystemService::GetItemCapabilities(p).canDelete)
                {
                    anyDeletable = true;
                    break;
                }
            }
            if (!anyDeletable)
            {
                HighlightSidebarDropContainer(nullptr);
                m_hoveredLocationIndex = -1;
                e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
                e.Handled(true);
                return;
            }
            m_hoveredLocationIndex = rowIdx;
            HighlightSidebarDropContainer(LocationsListView().ContainerFromIndex(rowIdx).try_as<Control>());
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
            e.DragUIOverride().IsCaptionVisible(true);
            e.DragUIOverride().IsGlyphVisible(true);
            e.DragUIOverride().Caption(::FounderCore::I18n::HTr(L"移到 回收站", L"Move to Recycle Bin"));
            e.Handled(true);
            return;
        }

        if (IsWritableDirectoryDropTarget(locPath))
        {
            if (!srcPaths.empty() && (IsSameFolderDrag(srcPaths, locPath) || IsSelfOrDescendantPath(srcPaths, locPath)))
            {
                HighlightSidebarDropContainer(nullptr);
                m_hoveredLocationIndex = -1;
                e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
                e.Handled(true);
                return;
            }
            bool wantMove = ShouldMoveByDefault(srcPaths, locPath);
            auto op = ResolveDropOperation(e.AllowedOperations(), wantMove);
            if (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::None)
            {
                HighlightSidebarDropContainer(nullptr);
                m_hoveredLocationIndex = -1;
                e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
                e.Handled(true);
                return;
            }
            bool isMove = (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
            m_hoveredLocationIndex = rowIdx;
            HighlightSidebarDropContainer(LocationsListView().ContainerFromIndex(rowIdx).try_as<Control>());
            e.AcceptedOperation(op);
            e.DragUIOverride().IsCaptionVisible(true);
            e.DragUIOverride().IsGlyphVisible(true);
            e.DragUIOverride().Caption((isMove ? ::FounderCore::I18n::Tr(L"移到 ", L"Move to ") : ::FounderCore::I18n::Tr(L"拷贝到 ", L"Copy to ")) + locTitle);
            e.Handled(true);
            return;
        }

        HighlightSidebarDropContainer(nullptr);
        m_hoveredLocationIndex = -1;
        e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
        e.Handled(true);
    }

    void MainWindow::OnLocationsDragLeave(IInspectable const&, DragEventArgs const&)
    {
        ResetSidebarDragVisuals();
    }

    winrt::fire_and_forget MainWindow::OnLocationsDrop(IInspectable const&, DragEventArgs const& e)
    {
        auto lifetime = get_strong();
        e.Handled(true);
        int targetIdx = m_hoveredLocationIndex;
        ResetSidebarDragVisuals();

        if (m_draggingSidebarItem || e.DataView().Properties().HasKey(L"FounderSidebarKey"))
            co_return;
        if (targetIdx < 0 || targetIdx >= static_cast<int>(m_locationItems.Size()))
            co_return;

        auto si = m_locationItems.GetAt(static_cast<uint32_t>(targetIdx));
        std::wstring locPath = si.Path().c_str();

        auto allowedOps = e.AllowedOperations();
        bool wantMoveKey = ((GetKeyState(VK_CONTROL) & 0x8000) == 0);
        bool forceMoveKey = ((GetKeyState(VK_SHIFT) & 0x8000) != 0);
        std::vector<std::wstring> srcPaths = ExtractFounderPathsFromDataView(e.DataView());
        if (srcPaths.empty() && e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))
        {
            auto deferral = e.GetDeferral();
            try
            {
                auto items = co_await e.DataView().GetStorageItemsAsync();
                for (auto const& item : items)
                {
                    std::wstring p = item.Path().c_str();
                    if (!p.empty()) srcPaths.push_back(std::move(p));
                }
            }
            catch (...) {}
            deferral.Complete();
        }
        m_draggedPaths.clear();
        if (srcPaths.empty()) co_return;

        if (locPath == L"founder://recyclebin")
        {
            std::vector<std::wstring> deletable;
            for (auto const& p : srcPaths)
            {
                if (::FounderCore::FileSystemService::GetItemCapabilities(p).canDelete)
                    deletable.push_back(p);
            }
            if (!deletable.empty())
                RunDeleteToRecycleBinAsync(std::move(deletable));
            co_return;
        }

        if (IsWritableDirectoryDropTarget(locPath))
        {
            if (IsSameFolderDrag(srcPaths, locPath) || IsSelfOrDescendantPath(srcPaths, locPath))
                co_return;
            bool wantMove = wantMoveKey;
            if (wantMove && !forceMoveKey && srcPaths.front().size() >= 2 && locPath.size() >= 2 &&
                srcPaths.front()[1] == L':' && locPath[1] == L':')
            {
                if (towupper(srcPaths.front()[0]) != towupper(locPath[0]))
                    wantMove = false;
            }
            auto op = ResolveDropOperation(allowedOps, wantMove);
            if (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::None) co_return;
            bool isMove = (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
            RunCopyOrMoveAsync(std::move(srcPaths), locPath, isMove, true);
        }
    }

    void MainWindow::OnTagsDragStarting(IInspectable const&, DragItemsStartingEventArgs const& e)
    {
        m_draggingSidebarItem = true;
        m_draggingSidebarSection = L"Tags";
        m_dragSourceTagIndex = -1;
        m_dragTargetTagIndex = -1;
        for (auto const& obj : e.Items())
        {
            if (auto si = obj.try_as<winrt::Founder::SidebarItem>())
            {
                for (uint32_t i = 0; i < m_tagItems.Size(); ++i)
                {
                    if (m_tagItems.GetAt(i) == si) { m_dragSourceTagIndex = static_cast<int>(i); break; }
                }
                if (auto container = TagsListView().ContainerFromItem(si).try_as<FrameworkElement>())
                {
                    m_draggedTagContainer = container;
                    container.Opacity(0.45);
                }
                e.Data().Properties().Insert(L"FounderSidebarKey", box_value(si.Path()));
                e.Data().RequestedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
                break;
            }
        }
    }

    void MainWindow::OnTagsDragOver(IInspectable const&, DragEventArgs const& e)
    {
        if (::FounderCore::DragFlockOverlay::Instance().IsActive())
            e.DragUIOverride().IsContentVisible(false);
        if (m_draggingSidebarSection == L"Tags" && m_dragSourceTagIndex >= 0)
        {
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
            e.DragUIOverride().IsCaptionVisible(false);
            e.DragUIOverride().IsGlyphVisible(false);
            auto pt = e.GetPosition(TagsListView());
            int maxIdx = std::max(0, static_cast<int>(m_tagItems.Size()) - 1);
            int targetIdx = std::clamp(static_cast<int>(pt.Y / 32.0), 0, maxIdx);
            if (targetIdx != m_dragTargetTagIndex)
            {
                m_dragTargetTagIndex = targetIdx;
                AnimateSidebarReorderGap(TagsListView(), static_cast<int>(m_tagItems.Size()), m_dragSourceTagIndex, targetIdx);
            }
            e.Handled(true);
        }
        else if ((e.DataView().Properties().HasKey(L"FounderPaths") ||
                  e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems())) &&
                 m_tagItems.Size() > 0)
        {
            auto pt = e.GetPosition(TagsListView());
            int maxIdx = std::max(0, static_cast<int>(m_tagItems.Size()) - 1);
            int targetIdx = std::clamp(static_cast<int>(pt.Y / 32.0), 0, maxIdx);
            std::wstring tagTitle = m_tagItems.GetAt(static_cast<uint32_t>(targetIdx)).Title().c_str();
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
            e.DragUIOverride().IsCaptionVisible(true);
            e.DragUIOverride().Caption(::FounderCore::I18n::Tr(L"添加标签 \"", L"Add Tag \"") + tagTitle + L"\"");
            e.Handled(true);
        }
        else
        {
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
        }
    }

    void MainWindow::OnTagsDragLeave(IInspectable const&, DragEventArgs const&)
    {
        m_dragTargetTagIndex = -1;
        ResetSidebarReorderGap(TagsListView(), static_cast<int>(m_tagItems.Size()));
        if (m_draggedTagContainer) m_draggedTagContainer.Opacity(0.0);
    }

    winrt::fire_and_forget MainWindow::OnTagsDrop(IInspectable const&, DragEventArgs const& e)
    {
        auto lifetime = get_strong();
        e.Handled(true);
        int src = m_dragSourceTagIndex;
        int dst = m_dragTargetTagIndex;
        std::wstring sec = m_draggingSidebarSection;
        ResetSidebarReorderGap(TagsListView(), static_cast<int>(m_tagItems.Size()));
        m_dragSourceTagIndex = -1;
        m_dragTargetTagIndex = -1;

        if (sec == L"Tags" && src >= 0 && dst >= 0 && src != dst &&
            src < static_cast<int>(m_tagItems.Size()) && dst < static_cast<int>(m_tagItems.Size()))
        {
            auto item = m_tagItems.GetAt(static_cast<uint32_t>(src));
            m_tagItems.RemoveAt(static_cast<uint32_t>(src));
            m_tagItems.InsertAt(static_cast<uint32_t>(dst), item);

            std::vector<std::wstring> names;
            names.reserve(m_tagItems.Size());
            for (uint32_t i = 0; i < m_tagItems.Size(); ++i)
                names.push_back(m_tagItems.GetAt(i).Title().c_str());
            ::FounderCore::SettingsStore::Instance().ReorderTagDefinitions(names);
            co_return;
        }

        if (m_tagItems.Size() == 0) co_return;
        auto pt = e.GetPosition(TagsListView());
        int maxIdx = std::max(0, static_cast<int>(m_tagItems.Size()) - 1);
        int targetIdx = std::clamp(static_cast<int>(pt.Y / 32.0), 0, maxIdx);
        std::wstring tagTitle = m_tagItems.GetAt(static_cast<uint32_t>(targetIdx)).Title().c_str();

        std::vector<std::wstring> srcPaths = ExtractFounderPathsFromDataView(e.DataView());
        if (srcPaths.empty() && e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))
        {
            auto deferral = e.GetDeferral();
            try
            {
                auto items = co_await e.DataView().GetStorageItemsAsync();
                for (auto const& si : items)
                {
                    std::wstring p = si.Path().c_str();
                    if (!p.empty()) srcPaths.push_back(std::move(p));
                }
            }
            catch (...) {}
            deferral.Complete();
        }
        m_draggedPaths.clear();
        for (auto const& p : srcPaths)
            ::FounderCore::SettingsStore::Instance().AddTagToPath(p, tagTitle);
    }

    void MainWindow::OnTagsDragCompleted(ListViewBase const&, DragItemsCompletedEventArgs const&)
    {
        ResetSidebarDragVisuals();
        m_draggingSidebarItem = false;
        m_draggingSidebarSection.clear();
        m_dragSourceTagIndex = -1;
        m_dragTargetTagIndex = -1;
    }

    void MainWindow::OnSidebarItemRightTapped(IInspectable const& sender, RightTappedRoutedEventArgs const& e)
    {
        auto fe = sender.try_as<FrameworkElement>();
        if (!fe) return;
        auto si = fe.DataContext().try_as<winrt::Founder::SidebarItem>();
        if (!si) return;

        e.Handled(true);
        std::wstring path = si.Path().c_str();
        MenuFlyout mf;

        MenuFlyoutItem openWin;
        openWin.Text(::FounderCore::I18n::HTr(L"在新窗口中打开", L"Open in New Window"));
        openWin.Click([path](auto&&, auto&&) { ::FounderCore::WindowManager::Instance().CreateNewWindow(path); });
        mf.Items().Append(openWin);

        if (path.rfind(L"TAG:", 0) == 0)
        {
            std::wstring tagName = path.substr(4);
            mf.Items().Append(MenuFlyoutSeparator());

            MenuFlyoutItem renItem;
            renItem.Text(::FounderCore::I18n::Tr(L"重命名 \"", L"Rename \"") + tagName + L"\"...");
            renItem.Click([this, tagName](auto&&, auto&&) { ShowRenameTagDialog(tagName); });
            mf.Items().Append(renItem);

            MenuFlyoutSubItem colorSub;
            colorSub.Text(::FounderCore::I18n::HTr(L"更改颜色", L"Change Color"));
            static const std::pair<wchar_t const*, wchar_t const*> kPalette[] = {
                { L"红色", L"#FF3B30" }, { L"橙色", L"#FF9500" }, { L"黄色", L"#FFCC00" },
                { L"绿色", L"#34C759" }, { L"蓝色", L"#007AFF" }, { L"紫色", L"#AF52DE" }, { L"灰色", L"#8E8E93" }
            };
            for (auto const& [cname, chex] : kPalette)
            {
                MenuFlyoutItem ci;
                ci.Text(cname);
                FontIcon dot;
                dot.Glyph(L"\uEA3B");
                dot.FontSize(12);
                dot.Foreground(SolidColorBrush(ParseHexColor(chex)));
                ci.Icon(dot);
                std::wstring hexStr = chex;
                ci.Click([tagName, hexStr](auto&&, auto&&)
                {
                    ::FounderCore::SettingsStore::Instance().UpdateTagColor(tagName, hexStr);
                });
                colorSub.Items().Append(ci);
            }
            mf.Items().Append(colorSub);

            mf.Items().Append(MenuFlyoutSeparator());

            MenuFlyoutItem hideItem;
            hideItem.Text(::FounderCore::I18n::HTr(L"从边栏移除", L"Remove from Sidebar"));
            hideItem.Click([this, tagName](auto&&, auto&&)
            {
                ResetSidebarDragVisuals();
                ::FounderCore::SettingsStore::Instance().SetTagShowInSidebarByName(tagName, false);
            });
            mf.Items().Append(hideItem);

            MenuFlyoutItem delItem;
            delItem.Text(::FounderCore::I18n::HTr(L"删除标签", L"Delete Tag"));
            delItem.Click([tagName](auto&&, auto&&)
            {
                ::FounderCore::SettingsStore::Instance().RemoveTagByName(tagName);
            });
            mf.Items().Append(delItem);
        }
        else if (si.IsPinned())
        {
            mf.Items().Append(MenuFlyoutSeparator());
            MenuFlyoutItem unpin;
            unpin.Text(::FounderCore::I18n::HTr(L"从边栏移除", L"Remove from Sidebar"));
            unpin.Click([this, path](auto&&, auto&&)
            {
                ResetSidebarDragVisuals();
                ::FounderCore::SettingsStore::Instance().UnpinFolder(path);
            });
            mf.Items().Append(unpin);
        }

        mf.ShowAt(fe, e.GetPosition(fe));
    }

    void MainWindow::RebuildPathBar()
    {
        PathBarPanel().Children().Clear();
        std::wstring path = CurrentTab().currentPath;
        if (path == L"THIS_PC" || path == L"RECENTS" || path == L"APPS" || path.rfind(L"TAG:", 0) == 0)
        {
            TextBlock tb;
            tb.Text(FolderDisplayName(path));
            tb.FontSize(12);
            tb.VerticalAlignment(VerticalAlignment::Center);
            PathBarPanel().Children().Append(tb);
            return;
        }

        if (::FounderCore::ZipService::IsZipVirtualPath(path))
        {
            auto zCrumbs = ::FounderCore::ZipService::GetBreadcrumbs(path);
            for (size_t i = 0; i < zCrumbs.size(); ++i)
            {
                if (i > 0)
                {
                    FontIcon sep;
                    sep.Glyph(L"\uE76C");
                    sep.FontSize(9);
                    sep.Opacity(0.5);
                    sep.VerticalAlignment(VerticalAlignment::Center);
                    PathBarPanel().Children().Append(sep);
                }
                Button b;
                b.Padding({ 6, 2, 6, 2 });
                b.BorderThickness({ 0 });
                b.CornerRadius({ 4, 4, 4, 4 });
                b.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
                b.Content(box_value(zCrumbs[i].first));
                b.FontSize(12);
                std::wstring target = zCrumbs[i].second;
                b.Click([this, target](auto&&, auto&&) { NavigateTo(target); });
                PathBarPanel().Children().Append(b);
            }
            return;
        }

        std::vector<std::filesystem::path> crumbs;
        std::filesystem::path p(path);
        while (!p.empty())
        {
            crumbs.push_back(p);
            auto parent = p.parent_path();
            if (parent == p) break;
            p = parent;
        }
        std::reverse(crumbs.begin(), crumbs.end());

        for (size_t i = 0; i < crumbs.size(); ++i)
        {
            if (i > 0)
            {
                FontIcon sep;
                sep.Glyph(L"\uE76C");
                sep.FontSize(9);
                sep.Opacity(0.5);
                sep.VerticalAlignment(VerticalAlignment::Center);
                PathBarPanel().Children().Append(sep);
            }
            Button b;
            b.Padding({ 6, 2, 6, 2 });
            b.BorderThickness({ 0 });
            b.CornerRadius({ 4, 4, 4, 4 });
            b.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
            std::wstring crumbPath = crumbs[i].wstring();
            auto label = ::FounderCore::FileSystemService::GetLocalizedFolderName(crumbPath);
            if (label.empty()) label = crumbs[i].filename().wstring();
            if (label.empty()) label = crumbPath;
            b.Content(box_value(label));
            b.FontSize(12);
            std::wstring target = crumbs[i].wstring();
            b.Click([this, target](auto&&, auto&&) { NavigateTo(target); });
            PathBarPanel().Children().Append(b);
        }
    }

    void MainWindow::RebuildToolbarTagFlyout()
    {
        // ToolbarTagFlyout is now a dynamic macOS-style Multi-Tag Popover populated on Opening
    }

    void MainWindow::ShowRenameTagDialog(std::wstring const& oldTagName)
    {
        ContentDialog dlg;
        dlg.XamlRoot(RootGrid().XamlRoot());
        dlg.Title(box_value(::FounderCore::I18n::HTr(L"重命名标签", L"Rename Tag")));
        dlg.PrimaryButtonText(::FounderCore::I18n::HTr(L"重命名", L"Rename"));
        dlg.CloseButtonText(::FounderCore::I18n::HTr(L"取消", L"Cancel"));
        dlg.DefaultButton(ContentDialogButton::Primary);

        TextBox input;
        input.Text(oldTagName);
        input.SelectAll();
        dlg.Content(input);

        auto op = dlg.ShowAsync();
        op.Completed([oldTagName, input](Windows::Foundation::IAsyncOperation<ContentDialogResult> const& asyncOp, Windows::Foundation::AsyncStatus status)
        {
            if (status == Windows::Foundation::AsyncStatus::Completed && asyncOp.GetResults() == ContentDialogResult::Primary)
            {
                std::wstring newName = input.Text().c_str();
                size_t a = newName.find_first_not_of(L" \t\r\n");
                size_t b = newName.find_last_not_of(L" \t\r\n");
                if (a != std::wstring::npos)
                {
                    newName = newName.substr(a, b - a + 1);
                    ::FounderCore::SettingsStore::Instance().RenameTag(oldTagName, newName);
                }
            }
        });
    }

    UIElement MainWindow::BuildMultiTagPopoverContent(std::vector<std::wstring> const& paths, Flyout const& hostFlyout)
    {
        StackPanel root;
        root.MinWidth(268);
        root.MaxWidth(304);
        root.Width(280);
        root.Spacing(8);
        root.Padding({ 2, 0, 2, 2 });

        if (paths.empty())
        {
            TextBlock emptyTb;
            emptyTb.Text(::FounderCore::I18n::HTr(L"请先选择至少一个文件或文件夹", L"Select at least one file or folder first"));
            emptyTb.FontSize(12);
            emptyTb.Opacity(0.68);
            root.Children().Append(emptyTb);
            return root;
        }

        // Authentic macOS Finder top muted header: 将标签分配给 "<filename>" / N 个项目
        TextBlock headerTb;
        headerTb.FontSize(12);
        headerTb.Opacity(0.72);
        headerTb.TextTrimming(TextTrimming::CharacterEllipsis);
        if (paths.size() == 1)
        {
            std::wstring fn = std::filesystem::path(paths[0]).filename().wstring();
            if (fn.empty()) fn = paths[0];
            headerTb.Text(::FounderCore::I18n::Tr(L"将标签分配给 \"", L"Assign Tags to \"") + fn + L"\"");
        }
        else
        {
            headerTb.Text(::FounderCore::I18n::IsChinese() ? (L"将标签分配给 " + std::to_wstring(paths.size()) + L" 个项目") : (L"Assign Tags to " + ::FounderCore::I18n::FormatItemsCount(static_cast<int>(paths.size()))));
        }
        root.Children().Append(headerTb);

        // Authentic macOS rounded token/input box: removable pills + inline borderless TextBox
        Border tokenBox;
        tokenBox.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
        tokenBox.BorderThickness({ 1, 1, 1, 1 });
        tokenBox.Padding({ 6, 4, 6, 4 });
        tokenBox.Background(Application::Current().Resources().TryLookup(box_value(L"ControlFillColorDefaultBrush")).try_as<Brush>());
        tokenBox.BorderBrush(Application::Current().Resources().TryLookup(box_value(L"ControlStrokeColorDefaultBrush")).try_as<Brush>());

        StackPanel tokenInner;
        tokenInner.Spacing(4);

        StackPanel pillsHost;
        pillsHost.Spacing(4);
        tokenInner.Children().Append(pillsHost);

        TextBox filterBox;
        filterBox.PlaceholderText(::FounderCore::I18n::HTr(L"添加标签...", L"Add Tags..."));
        filterBox.FontSize(12.5);
        filterBox.MinHeight(24);
        filterBox.Padding({ 2, 2, 2, 2 });
        filterBox.BorderThickness({ 0, 0, 0, 0 });
        filterBox.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
        auto transparentBrush = SolidColorBrush(Windows::UI::Colors::Transparent());
        filterBox.Resources().Insert(box_value(L"TextControlBackground"), transparentBrush);
        filterBox.Resources().Insert(box_value(L"TextControlBackgroundPointerOver"), transparentBrush);
        filterBox.Resources().Insert(box_value(L"TextControlBackgroundFocused"), transparentBrush);
        filterBox.Resources().Insert(box_value(L"TextControlBorderThickness"), box_value(Thickness{ 0, 0, 0, 0 }));
        filterBox.Resources().Insert(box_value(L"TextControlBorderThicknessFocused"), box_value(Thickness{ 0, 0, 0, 0 }));
        tokenInner.Children().Append(filterBox);

        tokenBox.Child(tokenInner);
        root.Children().Append(tokenBox);

        // Scrollable tag list below input box
        ScrollViewer listScroll;
        listScroll.MinHeight(120);
        listScroll.MaxHeight(240);
        listScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        StackPanel listStack;
        listStack.Spacing(2);
        listScroll.Content(listStack);
        root.Children().Append(listScroll);

        auto appliedState = std::make_shared<std::vector<std::wstring>>();
        auto rebuild = std::make_shared<std::function<void(std::wstring const&)>>();
        *rebuild = [this, paths, pillsHost, listStack, filterBox, hostFlyout, appliedState, rebuild](std::wstring const& filter)
        {
            auto& store = ::FounderCore::SettingsStore::Instance();

            pillsHost.Children().Clear();
            appliedState->clear();
            for (auto const& p : paths)
            {
                for (auto const& tn : store.GetTagsForPath(p))
                {
                    if (std::find(appliedState->begin(), appliedState->end(), tn) == appliedState->end())
                        appliedState->push_back(tn);
                }
            }
            if (!appliedState->empty())
            {
                pillsHost.Visibility(Visibility::Visible);
                StackPanel row;
                row.Orientation(Orientation::Horizontal);
                row.Spacing(4);
                double rowEstW = 0.0;
                constexpr double kMaxRowW = 252.0;

                for (auto const& tn : *appliedState)
                {
                    double estW = 44.0 + static_cast<double>(tn.size()) * 12.0;
                    if (row.Children().Size() > 0 && rowEstW + estW > kMaxRowW)
                    {
                        pillsHost.Children().Append(row);
                        row = StackPanel();
                        row.Orientation(Orientation::Horizontal);
                        row.Spacing(4);
                        rowEstW = 0.0;
                    }

                    auto c = ParseHexColor(store.GetTagColorHex(tn));
                    Border pill;
                    pill.CornerRadius(CornerRadiusHelper::FromUniformRadius(10));
                    pill.Padding(ThicknessHelper::FromLengths(7, 2, 4, 2));
                    pill.Background(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(30, c.R, c.G, c.B)));

                    StackPanel inner;
                    inner.Orientation(Orientation::Horizontal);
                    inner.Spacing(4);

                    Shapes::Ellipse dot;
                    dot.Width(8);
                    dot.Height(8);
                    dot.Fill(SolidColorBrush(c));
                    dot.VerticalAlignment(VerticalAlignment::Center);

                    TextBlock lbl;
                    lbl.Text(tn);
                    lbl.FontSize(11.5);
                    lbl.VerticalAlignment(VerticalAlignment::Center);

                    Button rm;
                    rm.Width(16);
                    rm.Height(16);
                    rm.Padding({ 0, 0, 0, 0 });
                    rm.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
                    rm.BorderThickness({ 0 });
                    FontIcon x;
                    x.Glyph(L"\uE711");
                    x.FontSize(8);
                    rm.Content(x);
                    rm.Click([this, paths, tn, filterBox, rebuild](auto&&, auto&&)
                    {
                        for (auto const& p : paths)
                            ::FounderCore::SettingsStore::Instance().RemoveTagFromPath(p, tn);
                        RefreshAllVisibleItemTags();
                        (*rebuild)(filterBox.Text().c_str());
                    });

                    inner.Children().Append(dot);
                    inner.Children().Append(lbl);
                    inner.Children().Append(rm);
                    pill.Child(inner);
                    row.Children().Append(pill);
                    rowEstW += estW + 4.0;
                }
                if (row.Children().Size() > 0) pillsHost.Children().Append(row);
            }
            else
            {
                pillsHost.Visibility(Visibility::Collapsed);
            }

            listStack.Children().Clear();
            std::wstring lowerFilter = filter;
            std::transform(lowerFilter.begin(), lowerFilter.end(), lowerFilter.begin(), ::towlower);

            bool exactMatch = false;
            for (auto const& td : store.TagDefinitions())
            {
                std::wstring lowerName = td.name;
                std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::towlower);
                if (!lowerFilter.empty() && lowerName.find(lowerFilter) == std::wstring::npos) continue;
                if (lowerName == lowerFilter) exactMatch = true;

                size_t matchCount = 0;
                for (auto const& p : paths)
                    if (store.PathHasTag(p, td.name)) ++matchCount;
                bool allHave = (matchCount == paths.size());
                bool someHave = (matchCount > 0 && !allHave);

                Button rowBtn;
                rowBtn.HorizontalAlignment(HorizontalAlignment::Stretch);
                rowBtn.HorizontalContentAlignment(HorizontalAlignment::Stretch);
                rowBtn.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
                rowBtn.BorderThickness({ 0 });
                rowBtn.Padding({ 8, 5, 8, 5 });
                rowBtn.CornerRadius(CornerRadiusHelper::FromUniformRadius(5));

                Grid g;
                ColumnDefinition c0, c1, c2;
                c0.Width(GridLengthHelper::Auto());
                c1.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
                c2.Width(GridLengthHelper::Auto());
                g.ColumnDefinitions().Append(c0);
                g.ColumnDefinitions().Append(c1);
                g.ColumnDefinitions().Append(c2);
                g.ColumnSpacing(9);

                Shapes::Ellipse dot;
                dot.Width(10);
                dot.Height(10);
                dot.Fill(SolidColorBrush(ParseHexColor(td.colorHex)));
                dot.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetColumn(dot, 0);
                g.Children().Append(dot);

                TextBlock nameTb;
                nameTb.Text(td.name);
                nameTb.FontSize(12.5);
                nameTb.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetColumn(nameTb, 1);
                g.Children().Append(nameTb);

                if (allHave || someHave)
                {
                    FontIcon chk;
                    chk.Glyph(allHave ? L"\uE73E" : L"\uE949");
                    chk.FontSize(11);
                    chk.Opacity(0.8);
                    chk.VerticalAlignment(VerticalAlignment::Center);
                    Grid::SetColumn(chk, 2);
                    g.Children().Append(chk);
                }

                rowBtn.Content(g);
                std::wstring tn = td.name;
                rowBtn.Click([this, paths, tn, allHave, filterBox, rebuild](auto&&, auto&&)
                {
                    for (auto const& p : paths)
                    {
                        if (allHave) ::FounderCore::SettingsStore::Instance().RemoveTagFromPath(p, tn);
                        else ::FounderCore::SettingsStore::Instance().AddTagToPath(p, tn);
                    }
                    RefreshAllVisibleItemTags();
                    (*rebuild)(filterBox.Text().c_str());
                });
                listStack.Children().Append(rowBtn);
            }

            if (!lowerFilter.empty() && !exactMatch)
            {
                Button createBtn;
                createBtn.HorizontalAlignment(HorizontalAlignment::Stretch);
                createBtn.HorizontalContentAlignment(HorizontalAlignment::Left);
                createBtn.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
                createBtn.BorderThickness({ 0 });
                createBtn.Padding({ 8, 6, 8, 6 });
                createBtn.CornerRadius(CornerRadiusHelper::FromUniformRadius(5));
                createBtn.Content(box_value(::FounderCore::I18n::Tr(L"创建新标签 \"", L"Create New Tag \"") + filter + L"\""));
                std::wstring newTag = filter;
                createBtn.Click([this, paths, newTag, filterBox, rebuild](auto&&, auto&&)
                {
                    for (auto const& p : paths)
                        ::FounderCore::SettingsStore::Instance().AddTagToPath(p, newTag);
                    RefreshAllVisibleItemTags();
                    filterBox.Text(L"");
                    (*rebuild)(L"");
                });
                listStack.Children().Append(createBtn);
            }
        };

        filterBox.TextChanged([filterBox, rebuild](auto&&, auto&&)
        {
            (*rebuild)(filterBox.Text().c_str());
        });
        filterBox.PreviewKeyDown([this, paths, filterBox, appliedState, rebuild](auto&&, KeyRoutedEventArgs const& e)
        {
            if (e.Key() == VirtualKey::Back && filterBox.Text().empty() && !appliedState->empty())
            {
                std::wstring lastTag = appliedState->back();
                for (auto const& p : paths)
                    ::FounderCore::SettingsStore::Instance().RemoveTagFromPath(p, lastTag);
                RefreshAllVisibleItemTags();
                (*rebuild)(L"");
                e.Handled(true);
            }
        });
        filterBox.KeyDown([this, paths, filterBox, rebuild](auto&&, KeyRoutedEventArgs const& e)
        {
            if (e.Key() == VirtualKey::Enter)
            {
                std::wstring raw = filterBox.Text().c_str();
                size_t a = raw.find_first_not_of(L" \t\r\n");
                size_t b = raw.find_last_not_of(L" \t\r\n");
                if (a != std::wstring::npos)
                {
                    std::wstring tagName = raw.substr(a, b - a + 1);
                    for (auto const& p : paths)
                        ::FounderCore::SettingsStore::Instance().AddTagToPath(p, tagName);
                    RefreshAllVisibleItemTags();
                    filterBox.Text(L"");
                    (*rebuild)(L"");
                }
                e.Handled(true);
            }
        });

        (*rebuild)(L"");
        return root;
    }

    void MainWindow::OnToolbarTagFlyoutOpening(IInspectable const&, IInspectable const&)
    {
        ToolbarTagFlyout().Content(BuildMultiTagPopoverContent(GetSelectedPaths(), ToolbarTagFlyout()));
    }

    void MainWindow::ApplyBarsVisibility()
    {
        auto const& s = ::FounderCore::SettingsStore::Instance().Get();
        PathBarBorder().Visibility(s.showPathBar ? Visibility::Visible : Visibility::Collapsed);
        if (s.showHiddenFiles || s.showDotFiles)
        {
            FontIcon chk;
            chk.Glyph(L"\uE73E");
            ToggleHiddenItem().Icon(chk);
        }
        else
        {
            ToggleHiddenItem().Icon(nullptr);
        }
    }

    void MainWindow::UpdateNavButtons()
    {
        auto const& tab = CurrentTab();
        BackBtn().IsEnabled(tab.historyIndex > 0);
        ForwardBtn().IsEnabled(tab.historyIndex + 1 < static_cast<int>(tab.history.size()));
    }

    std::vector<winrt::Founder::FileItem> MainWindow::GetSelectedItems()
    {
        std::vector<winrt::Founder::FileItem> out;
        auto mode = m_tabs.empty() ? 0 : m_tabs[m_activeTabIndex].viewMode;
        if (mode == 0)
        {
            for (auto const& obj : IconGridView().SelectedItems())
                if (auto it = obj.try_as<winrt::Founder::FileItem>()) out.push_back(it);
        }
        else if (mode == 1)
        {
            for (auto const& obj : FileListView().SelectedItems())
                if (auto it = obj.try_as<winrt::Founder::FileItem>()) out.push_back(it);
        }
        else if (mode == 3)
        {
            if (auto it = GalleryFilmstrip().SelectedItem().try_as<winrt::Founder::FileItem>())
                out.push_back(it);
        }
        return out;
    }

    std::vector<std::wstring> MainWindow::GetSelectedPaths()
    {
        std::vector<std::wstring> out;
        if (!m_tabs.empty() && m_tabs[m_activeTabIndex].viewMode == 2)
        {
            if (!m_selectedMillerPath.empty()) out.push_back(m_selectedMillerPath);
            return out;
        }
        for (auto const& it : GetSelectedItems())
            out.push_back(it.FullPath().c_str());
        return out;
    }

    winrt::Founder::FileItem MainWindow::GetPrimarySelectedItem()
    {
        auto items = GetSelectedItems();
        return items.empty() ? nullptr : items.front();
    }

    void MainWindow::StepSelectionForQuickLook(int delta)
    {
        if (m_items.Size() == 0) return;
        int cur = (CurrentTab().viewMode == 1) ? FileListView().SelectedIndex() : IconGridView().SelectedIndex();
        if (cur < 0) cur = 0;
        int next = std::clamp(cur + delta, 0, static_cast<int>(m_items.Size()) - 1);
        IconGridView().SelectedIndex(next);
        FileListView().SelectedIndex(next);
        GalleryFilmstrip().SelectedIndex(next);
        auto it = m_items.GetAt(next);
        ::FounderCore::WindowManager::Instance().UpdateQuickLookIfOpen(it.FullPath().c_str());
    }

    void MainWindow::OpenSelectedItems()
    {
        auto items = GetSelectedItems();
        if (items.empty() && CurrentTab().viewMode == 2 && !m_selectedMillerPath.empty())
        {
            auto info = ::FounderCore::FileSystemService::GetDetailedInfo(m_selectedMillerPath);
            OpenPathFromUI(m_selectedMillerPath, info.isDirectory);
            return;
        }
        for (auto const& it : items)
        {
            std::wstring p = it.FullPath().c_str();
            bool isDir = it.IsDirectory();
            OpenPathFromUI(p, isDir);
            if (isDir || ::FounderCore::ZipService::IsZipFilePath(p) || ::FounderCore::ZipService::IsZipVirtualPath(p))
                return;
        }
    }

    void MainWindow::ShowItemContextMenu(FrameworkElement const& target, Windows::Foundation::Point pt, winrt::Founder::FileItem const& item)
    {
        MenuFlyout mf;
        std::wstring path = item.FullPath().c_str();
        auto selPaths = GetSelectedPaths();
        if (selPaths.empty()) selPaths.push_back(path);

        auto add = [&](std::wstring const& text, std::wstring const& glyph, auto handler)
        {
            MenuFlyoutItem mi;
            mi.Text(text);
            if (!glyph.empty()) { FontIcon ic; ic.Glyph(glyph); mi.Icon(ic); }
            mi.Click([handler](auto&&, auto&&) { handler(); });
            mf.Items().Append(mi);
        };

        if (CurrentTab().currentPath == L"founder://recyclebin")
        {
            add(::FounderCore::I18n::Tr(L"放回原处", L"Put Back"), L"\uE7A7", [this, selPaths]()
            {
                for (auto const& p : selPaths)
                    ::FounderCore::FileSystemService::RestoreRecycleBinItem(GetHwnd(), p);
                RefreshCurrentDirectory(L"", true);
            });
            add(::FounderCore::I18n::Tr(L"立即删除", L"Delete Immediately"), L"\uE74D", [this, selPaths]()
            {
                for (auto const& p : selPaths)
                    ::FounderCore::FileSystemService::DeleteRecycleBinItemPermanently(GetHwnd(), p);
                RefreshCurrentDirectory(L"", true);
            });
            mf.ShowAt(target, pt);
            return;
        }

        if (::FounderCore::ZipService::IsZipVirtualPath(path))
        {
            std::wstring zipFile, rel;
            ::FounderCore::ZipService::ParseZipVirtualPath(path, zipFile, rel);
            add(::FounderCore::I18n::Tr(L"打开", L"Open"), L"\uE8E5", [this]() { OpenSelectedItems(); });
            add(::FounderCore::I18n::Tr(L"快速查看", L"Quick Look"), L"\uE7B3", [this, path]()
            {
                ::FounderCore::WindowManager::Instance().ToggleQuickLook(path, [this](int d) { StepSelectionForQuickLook(d); }, GetPrimarySelectedItemScreenRect());
            });
            add(::FounderCore::I18n::Tr(L"显示简介", L"Get Info"), L"\uE946", [selPaths]() { ::FounderCore::WindowManager::Instance().ShowGetInfoWindows(selPaths); });
            mf.Items().Append(MenuFlyoutSeparator());
            if (!zipFile.empty())
            {
                add(::FounderCore::I18n::Tr(L"全部解压缩...", L"Extract All..."), L"\uE8B7", [this, zipFile]() { ShowExtractAllDialog(zipFile); });
            }
            if (!item.IsDirectory())
            {
                add(::FounderCore::I18n::Tr(L"拷贝", L"Copy"), L"\uE8C8", [path]()
                {
                    std::thread([path]()
                    {
                        std::wstring extracted;
                        if (::FounderCore::ZipService::ExtractEntryToTempCache(path, extracted) && !extracted.empty())
                            ::FounderCore::FileSystemService::CopyPathsToClipboard({ extracted }, false);
                    }).detach();
                });
            }
            add(::FounderCore::I18n::Tr(L"拷贝路径", L"Copy Path"), L"\uE71B", [path]() { ::FounderCore::FileSystemService::CopyTextToClipboard(path); });
            mf.ShowAt(target, pt);
            return;
        }

        auto cap = ::FounderCore::FileSystemService::GetItemCapabilities(path);
        bool allCanDelete = true;
        bool allCanModifyInPlace = true;
        for (auto const& sp : selPaths)
        {
            auto c = ::FounderCore::FileSystemService::GetItemCapabilities(sp);
            if (!c.canDelete) allCanDelete = false;
            if (!c.canModifyInPlace) allCanModifyInPlace = false;
        }

        // 1. Drive roots (C:\, D:\, G:\, etc.): ONLY show safe drive commands!
        if (selPaths.size() == 1 && cap.isDriveRoot)
        {
            add(::FounderCore::I18n::Tr(L"打开", L"Open"), L"\uE8E5", [this]() { OpenSelectedItems(); });
            add(::FounderCore::I18n::Tr(L"在新窗口中打开", L"Open in New Window"), L"\uE8A7", [path]() { ::FounderCore::WindowManager::Instance().CreateNewWindow(path); });
            mf.Items().Append(MenuFlyoutSeparator());
            add(::FounderCore::I18n::Tr(L"显示简介", L"Get Info"), L"\uE946", [selPaths]() { ::FounderCore::WindowManager::Instance().ShowGetInfoWindows(selPaths); });
            if (cap.canEject)
            {
                add(::FounderCore::I18n::Tr(L"推出", L"Eject"), L"\uF847", [this, path]() { EjectDriveAsync(path); });
            }
            mf.Items().Append(MenuFlyoutSeparator());
            add(::FounderCore::I18n::Tr(L"在终端中打开", L"Open in Terminal"), L"\uE756", [path]() { ::FounderCore::FileSystemService::OpenInTerminal(path); });
            mf.ShowAt(target, pt);
            return;
        }

        // 2. Regular files & folders (macOS Finder order + Windows Run as Admin + capability filtering)
        add(::FounderCore::I18n::Tr(L"打开", L"Open"), L"\uE8E5", [this]() { OpenSelectedItems(); });

        if (selPaths.size() == 1 && !item.IsDirectory() && ::FounderCore::ZipService::IsZipFilePath(path))
        {
            add(::FounderCore::I18n::Tr(L"全部解压缩...", L"Extract All..."), L"\uE8B7", [this, path]() { ShowExtractAllDialog(path); });
        }

        if (selPaths.size() == 1 && !item.IsDirectory())
        {
            std::wstring ext = std::filesystem::path(path).extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            if (ext == L".exe" || ext == L".msi" || ext == L".bat" || ext == L".cmd" ||
                ext == L".ps1" || ext == L".msc" || ext == L".com" || ext == L".lnk")
            {
                add(::FounderCore::I18n::Tr(L"以管理员身份运行", L"Run as Administrator"), L"\uEA18", [path]()
                {
                    SHELLEXECUTEINFOW sei{ sizeof(sei) };
                    sei.lpVerb = L"runas";
                    sei.lpFile = path.c_str();
                    sei.nShow = SW_SHOWNORMAL;
                    ShellExecuteExW(&sei);
                });
            }
        }

        if (selPaths.size() == 1 && item.IsDirectory())
        {
            add(::FounderCore::I18n::Tr(L"在新窗口中打开", L"Open in New Window"), L"\uE8A7", [path]() { ::FounderCore::WindowManager::Instance().CreateNewWindow(path); });
        }
        if (::FounderCore::FileSystemService::HasClipboardFiles() && !cap.isReadOnlyVolume)
        {
            std::wstring dest = (selPaths.size() == 1 && item.IsDirectory()) ? path : CurrentTab().currentPath;
            if (!::FounderCore::FileSystemService::GetItemCapabilities(dest).isReadOnlyVolume)
            {
                add(::FounderCore::I18n::Tr(L"粘贴项目", L"Paste Item"), L"\uE77F", [this, dest]()
                {
                    ::FounderCore::FileSystemService::PasteFromClipboard(GetHwnd(), dest);
                    RefreshCurrentDirectory();
                });
            }
        }

        mf.Items().Append(MenuFlyoutSeparator());
        add(::FounderCore::I18n::Tr(L"显示简介", L"Get Info"), L"\uE946", [selPaths]() { ::FounderCore::WindowManager::Instance().ShowGetInfoWindows(selPaths); });

        if (allCanModifyInPlace)
        {
            std::wstring compressLabel = (selPaths.size() == 1)
                ? (::FounderCore::I18n::Tr(L"压缩\"", L"Compress \"") + std::wstring(item.Name().c_str()) + L"\"")
                : (::FounderCore::I18n::IsChinese() ? (L"压缩 " + std::to_wstring(selPaths.size()) + L" 个项目") : (L"Compress " + ::FounderCore::I18n::FormatItemsCount(static_cast<int>(selPaths.size()))));
            add(compressLabel, L"\uF012", [this, selPaths]()
            {
                CompressItemsAsync(selPaths, CurrentTab().currentPath);
            });
            add(::FounderCore::I18n::Tr(L"制作替身", L"Make Alias"), L"\uE71B", [this, selPaths]()
            {
                std::wstring lastCreated;
                for (auto const& sp : selPaths)
                {
                    std::wstring created;
                    if (::FounderCore::FileSystemService::CreateAliasShortcut(sp, created))
                        lastCreated = created;
                }
                if (!lastCreated.empty())
                    RefreshCurrentDirectory(lastCreated, true);
            });
        }

        add(::FounderCore::I18n::Tr(L"快速查看", L"Quick Look"), L"\uE7B3", [this, path]()
        {
            ::FounderCore::WindowManager::Instance().ToggleQuickLook(path, [this](int d) { StepSelectionForQuickLook(d); }, GetPrimarySelectedItemScreenRect());
        });

        // macOS Option-key equivalent on Windows: live dynamic Alt toggle ("拷贝" <-> "拷贝路径") while MenuFlyout is open!
        {
            auto altMode = std::make_shared<bool>((GetAsyncKeyState(VK_MENU) & 0x8000) != 0);
            MenuFlyoutItem copyItem;
            FontIcon copyIcon;
            copyItem.Text(*altMode ? ::FounderCore::I18n::HTr(L"拷贝路径", L"Copy Path") : ::FounderCore::I18n::HTr(L"拷贝", L"Copy"));
            copyIcon.Glyph(*altMode ? L"\uE71B" : L"\uE8C8");
            copyItem.Icon(copyIcon);
            copyItem.Click([this, selPaths, altMode](auto&&, auto&&)
            {
                bool usePath = *altMode || ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0);
                if (usePath)
                {
                    std::wstring joined;
                    for (size_t i = 0; i < selPaths.size(); ++i)
                    {
                        if (i > 0) joined += L"\n";
                        joined += selPaths[i];
                    }
                    ::FounderCore::FileSystemService::CopyTextToClipboard(joined);
                }
                else
                {
                    ::FounderCore::FileSystemService::CopyPathsToClipboard(selPaths, false);
                }
            });
            mf.Items().Append(copyItem);

            auto timerHolder = std::make_shared<DispatcherTimer>(nullptr);
            mf.Opened([copyItem, copyIcon, altMode, timerHolder](auto&&, auto&&)
            {
                DispatcherTimer t;
                t.Interval(std::chrono::milliseconds(50));
                t.Tick([copyItem, copyIcon, altMode](auto&&, auto&&)
                {
                    bool nowAlt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                    if (nowAlt != *altMode)
                    {
                        *altMode = nowAlt;
                        copyItem.Text(nowAlt ? ::FounderCore::I18n::HTr(L"拷贝路径", L"Copy Path") : ::FounderCore::I18n::HTr(L"拷贝", L"Copy"));
                        copyIcon.Glyph(nowAlt ? L"\uE71B" : L"\uE8C8");
                    }
                });
                t.Start();
                *timerHolder = t;
            });
            mf.Closed([timerHolder](auto&&, auto&&)
            {
                if (*timerHolder)
                {
                    timerHolder->Stop();
                    *timerHolder = nullptr;
                }
            });
        }

        if (selPaths.size() == 1 && cap.canRename)
        {
            add(::FounderCore::I18n::Tr(L"重命名", L"Rename"), L"\uE8AC", [this, item]() { StartInlineRename(item); });
        }

        mf.Items().Append(MenuFlyoutSeparator());
        add(::FounderCore::I18n::Tr(L"共享...", L"Share..."), L"\uE72D", [path]() { ::FounderCore::FileSystemService::CopyTextToClipboard(path); });

        if (!cap.isVirtual)
        {
            auto& store = ::FounderCore::SettingsStore::Instance();
            auto favTags = store.GetFavoriteTags();
            mf.Items().Append(MenuFlyoutSeparator());

            if (!favTags.empty())
            {
                // Authentic macOS Finder Horizontal Favorite Tag Color-Dot Row (ONLY user's favorite tags, exact order, up to 7!)
                StackPanel tagBlock;
                tagBlock.Spacing(4);

                StackPanel dotRow;
                dotRow.Orientation(Orientation::Horizontal);
                dotRow.Spacing(8);

                TextBlock hoverHint;
                hoverHint.Text(::FounderCore::I18n::HTr(L"标签...", L"Tags..."));
                hoverHint.FontSize(11.5);
                hoverHint.Opacity(0.68);
                hoverHint.Margin({ 2, 0, 0, 0 });

                size_t limit = std::min<size_t>(favTags.size(), 7);
                for (size_t di = 0; di < limit; ++di)
                {
                    auto const& td = favTags[di];
                    std::wstring tagName = td.name;
                    std::wstring colorHex = td.colorHex;

                    auto allHave = std::make_shared<bool>(true);
                    for (auto const& sp : selPaths)
                    {
                        if (!store.PathHasTag(sp, tagName)) { *allHave = false; break; }
                    }

                    Button dotBtn;
                    dotBtn.Width(20);
                    dotBtn.Height(20);
                    dotBtn.Padding({ 0, 0, 0, 0 });
                    dotBtn.CornerRadius(CornerRadiusHelper::FromUniformRadius(10));
                    dotBtn.BorderThickness({ 0 });
                    dotBtn.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));

                    Grid dotVisual;
                    dotVisual.Width(18);
                    dotVisual.Height(18);

                    Shapes::Ellipse circle;
                    circle.Width(16);
                    circle.Height(16);
                    circle.Fill(SolidColorBrush(ParseHexColor(colorHex)));
                    circle.Stroke(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(56, 0, 0, 0)));
                    circle.StrokeThickness(0.8);
                    circle.HorizontalAlignment(HorizontalAlignment::Center);
                    circle.VerticalAlignment(VerticalAlignment::Center);
                    dotVisual.Children().Append(circle);

                    FontIcon chk;
                    chk.Glyph(L"\uE73E");
                    chk.FontSize(9);
                    chk.Foreground(SolidColorBrush(Windows::UI::Colors::White()));
                    chk.HorizontalAlignment(HorizontalAlignment::Center);
                    chk.VerticalAlignment(VerticalAlignment::Center);
                    chk.Visibility(*allHave ? Visibility::Visible : Visibility::Collapsed);
                    dotVisual.Children().Append(chk);

                    dotBtn.Content(dotVisual);

                    dotBtn.PointerEntered([hoverHint, tagName, allHave](auto&&, auto&&)
                    {
                        hoverHint.Text((*allHave ? ::FounderCore::I18n::Tr(L"移除 \"", L"Remove \"") : ::FounderCore::I18n::Tr(L"添加 \"", L"Add \"")) + tagName + L"\"");
                    });
                    dotBtn.PointerExited([hoverHint](auto&&, auto&&)
                    {
                        hoverHint.Text(::FounderCore::I18n::HTr(L"标签...", L"Tags..."));
                    });
                    dotBtn.Click([this, selPaths, tagName, allHave, chk, hoverHint](auto&&, auto&&)
                    {
                        bool removing = *allHave;
                        for (auto const& sp : selPaths)
                        {
                            if (removing) ::FounderCore::SettingsStore::Instance().RemoveTagFromPath(sp, tagName);
                            else ::FounderCore::SettingsStore::Instance().AddTagToPath(sp, tagName);
                        }
                        RefreshAllVisibleItemTags();
                        *allHave = !removing;
                        chk.Visibility(*allHave ? Visibility::Visible : Visibility::Collapsed);
                        hoverHint.Text((*allHave ? ::FounderCore::I18n::Tr(L"移除 \"", L"Remove \"") : ::FounderCore::I18n::Tr(L"添加 \"", L"Add \"")) + tagName + L"\"");
                    });

                    dotRow.Children().Append(dotBtn);
                }

                tagBlock.Children().Append(dotRow);
                tagBlock.Children().Append(hoverHint);

                MenuFlyoutItem dotRowHost;
                dotRowHost.Tag(tagBlock);
                static ControlTemplate s_dotRowTemplate{ nullptr };
                if (!s_dotRowTemplate)
                {
                    s_dotRowTemplate = Markup::XamlReader::Load(
                        L"<ControlTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' TargetType='MenuFlyoutItem'>"
                        L"<Border Padding='12,6,12,4' Background='Transparent'>"
                        L"<ContentPresenter Content='{TemplateBinding Tag}' />"
                        L"</Border></ControlTemplate>"
                    ).as<ControlTemplate>();
                }
                dotRowHost.Template(s_dotRowTemplate);
                mf.Items().Append(dotRowHost);
            }

            add(::FounderCore::I18n::Tr(L"标签...", L"Tags..."), L"\uE8EC", [this, target, selPaths]()
            {
                Flyout popover;
                popover.Placement(Primitives::FlyoutPlacementMode::Bottom);
                popover.ShouldConstrainToRootBounds(false);
                Style presenterStyle(xaml_typename<FlyoutPresenter>());
                presenterStyle.Setters().Append(Setter(FrameworkElement::MinWidthProperty(), box_value(276.0)));
                presenterStyle.Setters().Append(Setter(FrameworkElement::MaxWidthProperty(), box_value(310.0)));
                presenterStyle.Setters().Append(Setter(FrameworkElement::MinHeightProperty(), box_value(240.0)));
                presenterStyle.Setters().Append(Setter(FrameworkElement::MaxHeightProperty(), box_value(420.0)));
                presenterStyle.Setters().Append(Setter(Control::PaddingProperty(), box_value(Thickness{ 12, 10, 12, 10 })));
                presenterStyle.Setters().Append(Setter(Control::CornerRadiusProperty(), box_value(CornerRadiusHelper::FromUniformRadius(10))));
                popover.FlyoutPresenterStyle(presenterStyle);
                popover.Content(BuildMultiTagPopoverContent(selPaths, popover));
                popover.ShowAt(target);
            });
        }

        if (allCanDelete)
        {
            mf.Items().Append(MenuFlyoutSeparator());
            add(::FounderCore::I18n::Tr(L"移到回收站", L"Move to Recycle Bin"), L"\uE74D", [this]()
            {
                ::FounderCore::FileSystemService::DeleteItems(GetHwnd(), GetSelectedPaths(), false);
                RefreshCurrentDirectory();
            });
        }

        ::FounderCore::Win11ContextMenuService::Instance().AppendModernCommandsToFlyout(mf, selPaths, false, CurrentTab().currentPath);
        mf.ShowAt(target, pt);
    }

    void MainWindow::ShowCanvasContextMenu(FrameworkElement const& target, Windows::Foundation::Point pt)
    {
        MenuFlyout mf;
        auto add = [&](std::wstring const& text, std::wstring const& glyph, auto handler)
        {
            MenuFlyoutItem mi;
            mi.Text(text);
            if (!glyph.empty()) { FontIcon ic; ic.Glyph(glyph); mi.Icon(ic); }
            mi.Click([handler](auto&&, auto&&) { handler(); });
            mf.Items().Append(mi);
        };

        if (CurrentTab().currentPath == L"founder://recyclebin")
        {
            add(::FounderCore::I18n::Tr(L"清倒回收站", L"Empty Recycle Bin"), L"\uE74D", [this]() { OnEmptyRecycleBinClick(nullptr, nullptr); });
            mf.ShowAt(target, pt);
            return;
        }

        if (::FounderCore::ZipService::IsZipVirtualPath(CurrentTab().currentPath))
        {
            std::wstring zipFile, rel;
            if (::FounderCore::ZipService::ParseZipVirtualPath(CurrentTab().currentPath, zipFile, rel) && !zipFile.empty())
            {
                add(::FounderCore::I18n::Tr(L"全部解压缩...", L"Extract All..."), L"\uE8B7", [this, zipFile]() { ShowExtractAllDialog(zipFile); });
                mf.Items().Append(MenuFlyoutSeparator());
            }
            add(::FounderCore::I18n::Tr(L"显示简介", L"Get Info"), L"\uE946", [this]() { ::FounderCore::WindowManager::Instance().ShowGetInfoWindow(CurrentTab().currentPath); });
            MenuFlyoutSubItem sortSub;
            sortSub.Text(::FounderCore::I18n::HTr(L"排序方式", L"Sort By"));
            FontIcon sortIc; sortIc.Glyph(L"\uE8CB"); sortSub.Icon(sortIc);
            PopulateSortSubMenu(sortSub);
            mf.Items().Append(sortSub);
            mf.ShowAt(target, pt);
            return;
        }

        add(::FounderCore::I18n::Tr(L"新建文件夹", L"New Folder"), L"\uE8F4", [this]() { OnNewFolderClick(nullptr, nullptr); });
        if (::FounderCore::UndoManager::Instance().CanUndo())
            add(::FounderCore::UndoManager::Instance().UndoMenuLabel(), L"\uE7A7", [this]() { OnUndoClick(nullptr, nullptr); });
        if (::FounderCore::UndoManager::Instance().CanRedo())
            add(::FounderCore::UndoManager::Instance().RedoMenuLabel(), L"\uE7A6", [this]() { OnRedoClick(nullptr, nullptr); });
        if (::FounderCore::FileSystemService::HasClipboardFiles())
        {
            add(::FounderCore::I18n::Tr(L"粘贴项目", L"Paste Item"), L"\uE77F", [this]()
            {
                ::FounderCore::FileSystemService::PasteFromClipboard(GetHwnd(), CurrentTab().currentPath);
                RefreshCurrentDirectory();
            });
        }

        mf.Items().Append(MenuFlyoutSeparator());
        add(::FounderCore::I18n::Tr(L"显示简介", L"Get Info"), L"\uE946", [this]() { ::FounderCore::WindowManager::Instance().ShowGetInfoWindow(CurrentTab().currentPath); });

        MenuFlyoutSubItem sortSub;
        sortSub.Text(::FounderCore::I18n::HTr(L"排序方式", L"Sort By"));
        FontIcon sortIc; sortIc.Glyph(L"\uE8CB"); sortSub.Icon(sortIc);
        PopulateSortSubMenu(sortSub);
        mf.Items().Append(sortSub);

        ::FounderCore::Win11ContextMenuService::Instance().AppendModernCommandsToFlyout(mf, {}, true, CurrentTab().currentPath);
        mf.ShowAt(target, pt);
    }

    // ==================== RUBBER-BAND MARQUEE DRAG SELECTION ====================
    bool MainWindow::IsHitOnIconOrLabel(DependencyObject const& orig) const
    {
        DependencyObject curObj = orig;
        while (curObj)
        {
            if (auto fe = curObj.try_as<FrameworkElement>())
            {
                auto n = fe.Name();
                if (n == L"IconHitBox" || n == L"NameHitBox" || fe.try_as<TextBlock>() || fe.try_as<TextBox>() || fe.try_as<Image>())
                    return true;
            }
            if (curObj.try_as<GridViewItem>()) break;
            curObj = VisualTreeHelper::GetParent(curObj);
        }
        return false;
    }

    void MainWindow::OnIconGridPointerPressed(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        auto ptProps = e.GetCurrentPoint(IconGridView()).Properties();
        auto orig = e.OriginalSource().try_as<DependencyObject>();

        // Middle-click on folder icon/label -> open in genuine new window!
        if (ptProps.IsMiddleButtonPressed())
        {
            if (IsHitOnIconOrLabel(orig))
            {
                if (auto gvi = FindAncestor<GridViewItem>(orig))
                {
                    if (auto fi = gvi.Content().try_as<winrt::Founder::FileItem>())
                    {
                        if (fi.IsDirectory())
                        {
                            e.Handled(true);
                            ::FounderCore::WindowManager::Instance().CreateNewWindow(fi.FullPath().c_str());
                            return;
                        }
                    }
                }
            }
            return;
        }

        if (!ptProps.IsLeftButtonPressed()) return;

        // Ignore ScrollBar; on GridViewItem, ONLY clicks on IconHitBox or NameHitBox count as item hits!
        if (FindAncestor<Primitives::ScrollBar>(orig))
            return;
        if (FindAncestor<GridViewItem>(orig))
        {
            if (IsHitOnIconOrLabel(orig)) return;
            // Clicked blank gap inside GridViewItem -> block GridView from selecting this item!
            e.Handled(true);
        }

        auto pos = e.GetCurrentPoint(ViewsHost()).Position();
        ClearClickScrollLock();
        m_iconScrollViewer = FindChildScrollViewer(IconGridView());
        double scrollX = m_iconScrollViewer ? m_iconScrollViewer.HorizontalOffset() : 0.0;
        double scrollY = m_iconScrollViewer ? m_iconScrollViewer.VerticalOffset() : 0.0;

        m_isMarqueeDragging = true;
        m_marqueePointerId = e.Pointer().PointerId();
        m_marqueeStart = pos;
        m_marqueeCurrentPos = pos;
        m_marqueeStartContent = {
            static_cast<float>(pos.X + scrollX),
            static_cast<float>(pos.Y + scrollY)
        };
        m_marqueeAdditive = IsCtrlDown() || IsShiftDown();
        m_marqueeBaseSelection.clear();

        if (m_marqueeAdditive)
        {
            for (auto const& obj : IconGridView().SelectedItems())
                if (auto fi = obj.try_as<winrt::Founder::FileItem>()) m_marqueeBaseSelection.push_back(fi);
        }
        else
        {
            IconGridView().SelectedItems().Clear();
        }

        IconGridView().CapturePointer(e.Pointer());
        Canvas::SetLeft(MarqueeRect(), pos.X);
        Canvas::SetTop(MarqueeRect(), pos.Y);
        MarqueeRect().Width(0);
        MarqueeRect().Height(0);
        MarqueeRect().Visibility(Visibility::Visible);
    }

    void MainWindow::OnIconGridPointerMoved(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        if (!m_isMarqueeDragging || e.Pointer().PointerId() != m_marqueePointerId) return;
        auto raw = e.GetCurrentPoint(ViewsHost()).Position();
        double maxW = std::max(0.0, ViewsHost().ActualWidth());
        double maxH = std::max(0.0, ViewsHost().ActualHeight());
        Windows::Foundation::Point cur{
            static_cast<float>(std::clamp<double>(raw.X, 0.0, maxW)),
            static_cast<float>(std::clamp<double>(raw.Y, 0.0, maxH))
        };
        m_marqueeCurrentPos = cur;

        UpdateMarqueeVisualAndSelection();

        // Start/stop smooth auto-scroll when near top or bottom 36px edge
        if (cur.Y < 36.0 || cur.Y > maxH - 36.0)
        {
            EnsureMarqueeAutoScrollTimer();
            if (m_marqueeScrollTimer && !m_marqueeScrollTimer.IsEnabled())
                m_marqueeScrollTimer.Start();
        }
        else if (m_marqueeScrollTimer && m_marqueeScrollTimer.IsEnabled())
        {
            m_marqueeScrollTimer.Stop();
        }
    }

    void MainWindow::OnIconGridPointerReleased(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        if (!m_isMarqueeDragging || e.Pointer().PointerId() != m_marqueePointerId) return;
        IconGridView().ReleasePointerCapture(e.Pointer());
        EndMarqueeSelection();
    }

    void MainWindow::OnIconGridPointerCaptureLost(IInspectable const&, PointerRoutedEventArgs const&)
    {
        if (m_isMarqueeDragging) EndMarqueeSelection();
    }

    void MainWindow::UpdateMarqueeVisualAndSelection()
    {
        if (!m_iconScrollViewer)
            m_iconScrollViewer = FindChildScrollViewer(IconGridView());
        double scrollX = m_iconScrollViewer ? m_iconScrollViewer.HorizontalOffset() : 0.0;
        double scrollY = m_iconScrollViewer ? m_iconScrollViewer.VerticalOffset() : 0.0;
        double maxW = std::max(0.0, ViewsHost().ActualWidth());
        double maxH = std::max(0.0, ViewsHost().ActualHeight());

        // Visual marquee box is clamped to viewport, while selection rect stays in full content space!
        double visStartX = std::clamp(static_cast<double>(m_marqueeStartContent.X) - scrollX, 0.0, maxW);
        double visStartY = std::clamp(static_cast<double>(m_marqueeStartContent.Y) - scrollY, 0.0, maxH);
        double visLeft = std::min(visStartX, static_cast<double>(m_marqueeCurrentPos.X));
        double visTop = std::min(visStartY, static_cast<double>(m_marqueeCurrentPos.Y));
        double visW = std::abs(static_cast<double>(m_marqueeCurrentPos.X) - visStartX);
        double visH = std::abs(static_cast<double>(m_marqueeCurrentPos.Y) - visStartY);

        Canvas::SetLeft(MarqueeRect(), visLeft);
        Canvas::SetTop(MarqueeRect(), visTop);
        MarqueeRect().Width(visW);
        MarqueeRect().Height(visH);

        double curContentX = static_cast<double>(m_marqueeCurrentPos.X) + scrollX;
        double curContentY = static_cast<double>(m_marqueeCurrentPos.Y) + scrollY;
        double cLeft = std::min(static_cast<double>(m_marqueeStartContent.X), curContentX);
        double cTop = std::min(static_cast<double>(m_marqueeStartContent.Y), curContentY);
        double cW = std::abs(curContentX - static_cast<double>(m_marqueeStartContent.X));
        double cH = std::abs(curContentY - static_cast<double>(m_marqueeStartContent.Y));

        if (cW >= 4.0 || cH >= 4.0)
        {
            UpdateMarqueeSelection({
                static_cast<float>(cLeft),
                static_cast<float>(cTop),
                static_cast<float>(cW),
                static_cast<float>(cH)
            });
        }
    }

    void MainWindow::UpdateMarqueeSelection(Windows::Foundation::Rect const& contentRect)
    {
        if (!m_items) return;
        if (!m_iconScrollViewer)
            m_iconScrollViewer = FindChildScrollViewer(IconGridView());
        double scrollX = m_iconScrollViewer ? m_iconScrollViewer.HorizontalOffset() : 0.0;
        double scrollY = m_iconScrollViewer ? m_iconScrollViewer.VerticalOffset() : 0.0;

        std::vector<winrt::Founder::FileItem> targetSel;
        std::unordered_set<void*> targetSet;
        auto addTarget = [&](winrt::Founder::FileItem const& fi)
        {
            if (!fi) return;
            void* key = winrt::get_abi(fi);
            if (targetSet.insert(key).second)
                targetSel.push_back(fi);
        };

        if (m_marqueeAdditive)
        {
            for (auto const& fi : m_marqueeBaseSelection)
                addTarget(fi);
        }

        auto wrapGrid = IconGridView().ItemsPanelRoot().try_as<ItemsWrapGrid>();
        bool hasGridMetrics = false;
        double originX = 0.0, originY = 0.0;
        double tileW = 98.0, tileH = 118.0;
        int cols = 1;

        if (wrapGrid)
        {
            tileW = wrapGrid.ItemWidth();
            tileH = wrapGrid.ItemHeight();
            if (std::isnan(tileW) || tileW <= 0.0) tileW = 98.0;
            if (std::isnan(tileH) || tileH <= 0.0) tileH = 118.0;

            double panelW = wrapGrid.ActualWidth();
            if (panelW <= 0.0)
            {
                auto pad = IconGridView().Padding();
                panelW = std::max(tileW, IconGridView().ActualWidth() - pad.Left - pad.Right);
            }
            cols = std::max(1, static_cast<int>(std::floor((panelW + 0.5) / tileW)));

            // Anchor exact content-space origin from a realized container (accounts for padding/DPI)
            bool anchored = false;
            int total = static_cast<int>(m_items.Size());
            int firstVis = std::clamp(wrapGrid.FirstVisibleIndex(), 0, std::max(0, total - 1));
            int lastVis = std::clamp(wrapGrid.LastVisibleIndex(), firstVis, std::max(0, total - 1));
            for (int k = firstVis; k <= lastVis; ++k)
            {
                if (auto c = IconGridView().ContainerFromIndex(k).try_as<GridViewItem>())
                {
                    if (c.ActualWidth() > 0 && c.ActualHeight() > 0)
                    {
                        auto tl = c.TransformToVisual(ViewsHost()).TransformPoint({ 0, 0 });
                        int cCol = k % cols;
                        int cRow = k / cols;
                        originX = (tl.X + scrollX) - cCol * tileW;
                        originY = (tl.Y + scrollY) - cRow * tileH;
                        anchored = true;
                        break;
                    }
                }
            }
            if (!anchored)
            {
                auto tl = wrapGrid.TransformToVisual(ViewsHost()).TransformPoint({ 0, 0 });
                originX = tl.X + scrollX;
                originY = tl.Y + scrollY;
            }
            hasGridMetrics = true;
        }

        double rectRight = contentRect.X + contentRect.Width;
        double rectBottom = contentRect.Y + contentRect.Height;

        for (uint32_t i = 0; i < m_items.Size(); ++i)
        {
            double rLeft = 0.0, rTop = 0.0, rRight = 0.0, rBottom = 0.0;
            if (hasGridMetrics)
            {
                int col = static_cast<int>(i) % cols;
                int row = static_cast<int>(i) / cols;
                rLeft = originX + col * tileW;
                rTop = originY + row * tileH;
                rRight = rLeft + tileW;
                rBottom = rTop + tileH;
            }
            else
            {
                auto container = IconGridView().ContainerFromIndex(i).try_as<GridViewItem>();
                if (!container || container.ActualWidth() <= 0 || container.ActualHeight() <= 0) continue;
                auto tl = container.TransformToVisual(ViewsHost()).TransformPoint({ 0, 0 });
                rLeft = tl.X + scrollX;
                rTop = tl.Y + scrollY;
                rRight = rLeft + container.ActualWidth();
                rBottom = rTop + container.ActualHeight();
            }

            bool intersects = !(rRight < contentRect.X || rLeft > rectRight || rBottom < contentRect.Y || rTop > rectBottom);
            if (intersects)
                addTarget(m_items.GetAt(i));
        }

        // Sync IconGridView().SelectedItems() minimally (O(N) via hash set)
        auto sel = IconGridView().SelectedItems();
        std::unordered_set<void*> currentSet;
        for (int i = static_cast<int>(sel.Size()) - 1; i >= 0; --i)
        {
            auto fi = sel.GetAt(static_cast<uint32_t>(i)).try_as<winrt::Founder::FileItem>();
            if (!fi || targetSet.find(winrt::get_abi(fi)) == targetSet.end())
                sel.RemoveAt(static_cast<uint32_t>(i));
            else
                currentSet.insert(winrt::get_abi(fi));
        }
        for (auto const& fi : targetSel)
        {
            if (currentSet.find(winrt::get_abi(fi)) == currentSet.end())
                sel.Append(fi);
        }
    }

    void MainWindow::EndMarqueeSelection()
    {
        m_isMarqueeDragging = false;
        if (m_marqueeScrollTimer) m_marqueeScrollTimer.Stop();
        m_marqueeBaseSelection.clear();
        MarqueeRect().Visibility(Visibility::Collapsed);
    }

    // ==================== XAML EVENT HANDLERS ====================
    // ==================== RESIZABLE SIDEBAR SPLITTER ====================
    void MainWindow::OnSplitterPointerPressed(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        if (!e.GetCurrentPoint(RootGrid()).Properties().IsLeftButtonPressed()) return;
        m_isResizingSidebar = true;
        m_splitterStartX = e.GetCurrentPoint(RootGrid()).Position().X;
        m_splitterStartWidth = SidebarColumn().ActualWidth();
        SidebarSplitter().CapturePointer(e.Pointer());
        e.Handled(true);
    }

    void MainWindow::OnSplitterPointerMoved(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        if (!m_isResizingSidebar) return;
        if (!e.GetCurrentPoint(RootGrid()).Properties().IsLeftButtonPressed())
        {
            m_isResizingSidebar = false;
            SidebarSplitter().ReleasePointerCaptures();
            return;
        }
        double curX = e.GetCurrentPoint(RootGrid()).Position().X;
        double nextW = std::clamp(m_splitterStartWidth + (curX - m_splitterStartX), 160.0, 360.0);
        SidebarColumn().Width(GridLengthHelper::FromPixels(nextW));
        e.Handled(true);
    }

    void MainWindow::OnSplitterPointerReleased(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        if (!m_isResizingSidebar) return;
        m_isResizingSidebar = false;
        SidebarSplitter().ReleasePointerCaptures();
        auto& s = ::FounderCore::SettingsStore::Instance().Get();
        s.sidebarWidth = std::clamp(SidebarColumn().ActualWidth(), 160.0, 360.0);
        ::FounderCore::SettingsStore::Instance().Save();
        m_lastTitleBarWidth = -1.0;
        UpdateTitleBarLayout();
        e.Handled(true);
    }

    void MainWindow::OnSplitterPointerCaptureLost(IInspectable const&, PointerRoutedEventArgs const&)
    {
        if (!m_isResizingSidebar) return;
        m_isResizingSidebar = false;
        auto& s = ::FounderCore::SettingsStore::Instance().Get();
        s.sidebarWidth = std::clamp(SidebarColumn().ActualWidth(), 160.0, 360.0);
        ::FounderCore::SettingsStore::Instance().Save();
        m_lastTitleBarWidth = -1.0;
        UpdateTitleBarLayout();
    }

    void MainWindow::OnEmptyRecycleBinClick(IInspectable const&, RoutedEventArgs const&)
    {
        EmptyRecycleBinAsync();
    }

    winrt::fire_and_forget MainWindow::EmptyRecycleBinAsync()
    {
        if (m_isEmptyingTrash) co_return;
        m_isEmptyingTrash = true;
        auto strong = get_strong();
        auto resetFlag = [strong]() { strong->m_isEmptyingTrash = false; };

        try
        {
            auto count = ::FounderCore::FileSystemService::GetRecycleBinItemCount();
            if (count == 0)
            {
                RefreshCurrentDirectory(L"", true);
                resetFlag();
                co_return;
            }

            bool confirm = ::FounderCore::SettingsStore::Instance().Get().warnBeforeEmptyTrash;
            if (confirm)
            {
                ContentDialog dlg;
                dlg.XamlRoot(RootGrid().XamlRoot());
                dlg.RequestedTheme(ElementTheme::Default);
                dlg.Title(box_value(::FounderCore::I18n::HTr(L"清倒回收站", L"Empty Recycle Bin")));
                dlg.Content(box_value(::FounderCore::I18n::IsChinese() ? (L"确定要永久删除回收站中的这 " + std::to_wstring(count) + L" 个项目吗？此操作无法撤销。") : (L"Are you sure you want to permanently erase the " + ::FounderCore::I18n::FormatItemsCount(static_cast<int>(count)) + L" in the Recycle Bin? You cannot undo this action.")));
                dlg.PrimaryButtonText(::FounderCore::I18n::HTr(L"清倒回收站", L"Empty Recycle Bin"));
                dlg.CloseButtonText(::FounderCore::I18n::HTr(L"取消", L"Cancel"));
                dlg.DefaultButton(ContentDialogButton::Close);
                auto result = co_await dlg.ShowAsync();
                if (result != ContentDialogResult::Primary)
                {
                    resetFlag();
                    co_return;
                }
            }

            HWND hwnd = GetHwnd();
            auto queue = DispatcherQueue();
            co_await winrt::resume_background();
            ::FounderCore::FileSystemService::EmptyRecycleBin(hwnd, false);

            // Back to the UI thread to refresh this window and every other open window.
            bool queued = queue && queue.TryEnqueue([strong, resetFlag]()
            {
                try
                {
                    std::wstring cur = strong->CurrentTab().currentPath;
                    ::FounderCore::WindowManager::Instance().RefreshAllMainWindows();
                    if (cur == L"founder://recyclebin" || cur == L"RECYCLE_BIN")
                    {
                        resetFlag();
                        strong->Close();
                        return;
                    }
                    strong->RefreshCurrentDirectory(L"", true);
                }
                catch (...)
                {
                }
                resetFlag();
            });
            if (queued) co_return;
        }
        catch (...)
        {
        }
        resetFlag();
    }

    void MainWindow::OnToggleDotFilesClick(IInspectable const&, RoutedEventArgs const&)
    {
        auto& s = ::FounderCore::SettingsStore::Instance().Get();
        bool next = !(s.showHiddenFiles || s.showDotFiles);
        s.showHiddenFiles = next;
        s.showDotFiles = next;
        ::FounderCore::SettingsStore::Instance().Save();
        ::FounderCore::SettingsStore::Instance().NotifyChanged();
        ApplyBarsVisibility();
    }

    void MainWindow::ApplyListColumnsVisibility()
    {
        auto const& s = ::FounderCore::SettingsStore::Instance().Get();
        ColModifiedDef().Width(s.showColModified ? GridLengthHelper::FromPixels(m_colModifiedW) : GridLengthHelper::FromPixels(0));
        HeaderModifiedBtn().Visibility(s.showColModified ? Visibility::Visible : Visibility::Collapsed);
        ColCreatedDef().Width(s.showColCreated ? GridLengthHelper::FromPixels(m_colCreatedW) : GridLengthHelper::FromPixels(0));
        HeaderCreatedBtn().Visibility(s.showColCreated ? Visibility::Visible : Visibility::Collapsed);
        ColSizeDef().Width(s.showColSize ? GridLengthHelper::FromPixels(m_colSizeW) : GridLengthHelper::FromPixels(0));
        HeaderSizeBtn().Visibility(s.showColSize ? Visibility::Visible : Visibility::Collapsed);
        ColKindDef().Width(s.showColKind ? GridLengthHelper::FromPixels(m_colKindW) : GridLengthHelper::FromPixels(0));
        HeaderKindBtn().Visibility(s.showColKind ? Visibility::Visible : Visibility::Collapsed);
        ColTagsDef().Width(s.showColTags ? GridLengthHelper::FromPixels(m_colTagsW) : GridLengthHelper::FromPixels(0));
        HeaderTagsBtn().Visibility(s.showColTags ? Visibility::Visible : Visibility::Collapsed);
        SyncAllListRowColumnWidths();
    }

    void MainWindow::ApplyListColumnWidthsToRow(DependencyObject const& rowRoot)
    {
        if (!rowRoot) return;
        std::function<Grid(DependencyObject const&)> findRowGrid = [&](DependencyObject const& node) -> Grid
        {
            if (auto g = node.try_as<Grid>())
            {
                if (g.Name() == L"ListRowGrid") return g;
            }
            int cnt = VisualTreeHelper::GetChildrenCount(node);
            for (int i = 0; i < cnt; ++i)
            {
                if (auto found = findRowGrid(VisualTreeHelper::GetChild(node, i))) return found;
            }
            return nullptr;
        };
        auto g = findRowGrid(rowRoot);
        if (!g || g.ColumnDefinitions().Size() < 6) return;
        auto const& s = ::FounderCore::SettingsStore::Instance().Get();
        g.ColumnDefinitions().GetAt(1).Width(s.showColModified ? GridLengthHelper::FromPixels(m_colModifiedW) : GridLengthHelper::FromPixels(0));
        g.ColumnDefinitions().GetAt(2).Width(s.showColCreated ? GridLengthHelper::FromPixels(m_colCreatedW) : GridLengthHelper::FromPixels(0));
        g.ColumnDefinitions().GetAt(3).Width(s.showColSize ? GridLengthHelper::FromPixels(m_colSizeW) : GridLengthHelper::FromPixels(0));
        g.ColumnDefinitions().GetAt(4).Width(s.showColKind ? GridLengthHelper::FromPixels(m_colKindW) : GridLengthHelper::FromPixels(0));
        g.ColumnDefinitions().GetAt(5).Width(s.showColTags ? GridLengthHelper::FromPixels(m_colTagsW) : GridLengthHelper::FromPixels(0));
    }

    void MainWindow::SyncAllListRowColumnWidths()
    {
        uint32_t count = m_items.Size();
        for (uint32_t i = 0; i < count; ++i)
        {
            if (auto c = FileListView().ContainerFromIndex(static_cast<int32_t>(i)))
                ApplyListColumnWidthsToRow(c);
        }
    }

    void MainWindow::OnListColSplitterPressed(IInspectable const& sender, PointerRoutedEventArgs const& e)
    {
        if (!e.GetCurrentPoint(ListHeaderGrid()).Properties().IsLeftButtonPressed()) return;
        auto fe = sender.try_as<FrameworkElement>();
        if (!fe) return;
        auto tag = fe.Tag().try_as<hstring>();
        if (!tag) return;
        int col = std::stoi(tag->c_str());
        m_isResizingListCol = true;
        m_resizingListColIndex = col;
        m_listColStartX = e.GetCurrentPoint(ListHeaderGrid()).Position().X;
        if (col == 0) m_listColStartWidth = m_colModifiedW;
        else if (col == 1) m_listColStartWidth = m_colModifiedW;
        else if (col == 2) m_listColStartWidth = m_colCreatedW;
        else if (col == 3) m_listColStartWidth = m_colSizeW;
        else if (col == 4) m_listColStartWidth = m_colKindW;
        fe.CapturePointer(e.Pointer());
        e.Handled(true);
    }

    void MainWindow::OnListColSplitterMoved(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        if (!m_isResizingListCol) return;
        double dx = e.GetCurrentPoint(ListHeaderGrid()).Position().X - m_listColStartX;
        if (m_resizingListColIndex == 0)
            m_colModifiedW = std::clamp(m_listColStartWidth - dx, 80.0, 320.0);
        else if (m_resizingListColIndex == 1)
            m_colModifiedW = std::clamp(m_listColStartWidth + dx, 80.0, 320.0);
        else if (m_resizingListColIndex == 2)
            m_colCreatedW = std::clamp(m_listColStartWidth + dx, 80.0, 320.0);
        else if (m_resizingListColIndex == 3)
            m_colSizeW = std::clamp(m_listColStartWidth + dx, 64.0, 220.0);
        else if (m_resizingListColIndex == 4)
            m_colKindW = std::clamp(m_listColStartWidth + dx, 80.0, 280.0);
        ApplyListColumnsVisibility();
        e.Handled(true);
    }

    void MainWindow::OnListColSplitterReleased(IInspectable const& sender, PointerRoutedEventArgs const& e)
    {
        if (!m_isResizingListCol) return;
        m_isResizingListCol = false;
        m_resizingListColIndex = -1;
        if (auto fe = sender.try_as<FrameworkElement>()) fe.ReleasePointerCaptures();
        e.Handled(true);
    }

    void MainWindow::RefreshAlternateRowStripes()
    {
        for (uint32_t i = 0; i < m_items.Size(); ++i)
            m_items.GetAt(i).IsAlternateRow((i % 2) == 1);
    }

    void MainWindow::OnListHeaderRightTapped(IInspectable const& sender, RightTappedRoutedEventArgs const& e)
    {
        e.Handled(true);
        auto fe = sender.try_as<FrameworkElement>();
        if (!fe) return;
        auto& s = ::FounderCore::SettingsStore::Instance().Get();
        MenuFlyout mf;
        auto addColToggle = [&](std::wstring const& title, bool& flag) {
            ToggleMenuFlyoutItem item;
            item.Text(title);
            item.IsChecked(flag);
            item.Click([this, &flag](auto&&, auto&&) {
                flag = !flag;
                ::FounderCore::SettingsStore::Instance().Save();
                ApplyListColumnsVisibility();
            });
            mf.Items().Append(item);
        };
        addColToggle(::FounderCore::I18n::Tr(L"修改日期", L"Date Modified"), s.showColModified);
        addColToggle(::FounderCore::I18n::Tr(L"创建日期", L"Date Created"), s.showColCreated);
        addColToggle(::FounderCore::I18n::Tr(L"大小", L"Size"), s.showColSize);
        addColToggle(::FounderCore::I18n::Tr(L"种类", L"Kind"), s.showColKind);
        addColToggle(::FounderCore::I18n::Tr(L"标签", L"Tags"), s.showColTags);
        mf.ShowAt(fe, e.GetPosition(fe));
    }

    void MainWindow::OnListExpandChevronClick(IInspectable const& sender, RoutedEventArgs const&)
    {
        auto btn = sender.try_as<Button>();
        if (!btn) return;
        auto pathOpt = btn.Tag().try_as<hstring>();
        if (!pathOpt) return;
        std::wstring targetPath = pathOpt->c_str();

        uint32_t idx = 0;
        bool found = false;
        for (; idx < m_items.Size(); ++idx)
        {
            if (m_items.GetAt(idx).FullPath() == targetPath) { found = true; break; }
        }
        if (!found) return;

        auto parent = m_items.GetAt(idx);
        int32_t parentDepth = parent.Depth();
        std::wstring lowerTarget = targetPath;
        std::transform(lowerTarget.begin(), lowerTarget.end(), lowerTarget.begin(), ::towlower);

        if (m_collapsingPaths.count(lowerTarget)) return;

        constexpr float kRowH = 30.0f;

        if (parent.IsExpanded())
        {
            m_expandedListFolders.erase(lowerTarget);
            parent.IsExpanded(false);

            uint32_t removeCount = 0;
            while (idx + 1 + removeCount < m_items.Size() && m_items.GetAt(idx + 1 + removeCount).Depth() > parentDepth)
            {
                std::wstring childLower = m_items.GetAt(idx + 1 + removeCount).FullPath().c_str();
                std::transform(childLower.begin(), childLower.end(), childLower.begin(), ::towlower);
                m_expandedListFolders.erase(childLower);
                ++removeCount;
            }
            if (removeCount == 0) return;

            auto doRemove = [this, targetPath, parentDepth, lowerTarget]()
            {
                m_collapsingPaths.erase(lowerTarget);
                uint32_t pIdx = 0;
                bool ok = false;
                for (; pIdx < m_items.Size(); ++pIdx)
                {
                    if (m_items.GetAt(pIdx).FullPath() == targetPath) { ok = true; break; }
                }
                if (ok)
                {
                    while (pIdx + 1 < m_items.Size() && m_items.GetAt(pIdx + 1).Depth() > parentDepth)
                        m_items.RemoveAt(pIdx + 1);
                }
                FileListView().UpdateLayout();
                for (uint32_t i = 0; i < m_items.Size(); ++i)
                {
                    if (auto c = FileListView().ContainerFromIndex(static_cast<int32_t>(i)).try_as<UIElement>())
                    {
                        c.Opacity(1.0);
                        try
                        {
                            Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(c, true);
                            auto vis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(c);
                            vis.StopAnimation(L"Translation.Y");
                            vis.StopAnimation(L"Opacity");
                            vis.Opacity(1.0f);
                            vis.Properties().InsertVector3(L"Translation", { 0.0f, 0.0f, 0.0f });
                        }
                        catch (...) {}
                    }
                }
                RefreshAlternateRowStripes();
            };

            if (!::FounderCore::FluentMotion::AreAnimationsEnabled())
            {
                doRemove();
                return;
            }

            m_collapsingPaths.insert(lowerTarget);
            try
            {
                auto hostVis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(FileListView());
                auto comp = hostVis.Compositor();
                auto batch = comp.CreateScopedBatch(Microsoft::UI::Composition::CompositionBatchTypes::Animation);
                auto ease = comp.CreateCubicBezierEasingFunction({ 0.4f, 0.0f }, { 0.2f, 1.0f });
                auto dur = std::chrono::milliseconds(160);
                float totalShift = -kRowH * static_cast<float>(std::min<uint32_t>(removeCount, 24));

                // Animate child rows gliding up into parent folder + fading out
                for (uint32_t k = 0; k < removeCount && k < 24; ++k)
                {
                    if (auto c = FileListView().ContainerFromIndex(static_cast<int32_t>(idx + 1 + k)).try_as<UIElement>())
                    {
                        Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(c, true);
                        auto vis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(c);
                        auto ty = comp.CreateScalarKeyFrameAnimation();
                        ty.InsertKeyFrame(0.0f, 0.0f);
                        ty.InsertKeyFrame(1.0f, -kRowH * static_cast<float>(k + 1), ease);
                        ty.Duration(dur);
                        auto op = comp.CreateScalarKeyFrameAnimation();
                        op.InsertKeyFrame(0.0f, 1.0f);
                        op.InsertKeyFrame(1.0f, 0.0f, ease);
                        op.Duration(std::chrono::milliseconds(130));
                        vis.StartAnimation(L"Translation.Y", ty);
                        vis.StartAnimation(L"Opacity", op);
                    }
                }

                // Simultaneously animate visible rows BELOW gliding smoothly upward
                for (uint32_t r = idx + 1 + removeCount; r < m_items.Size() && r < idx + 1 + removeCount + 30; ++r)
                {
                    if (auto c = FileListView().ContainerFromIndex(static_cast<int32_t>(r)).try_as<UIElement>())
                    {
                        Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(c, true);
                        auto vis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(c);
                        auto ty = comp.CreateScalarKeyFrameAnimation();
                        ty.InsertKeyFrame(0.0f, 0.0f);
                        ty.InsertKeyFrame(1.0f, totalShift, ease);
                        ty.Duration(dur);
                        vis.StartAnimation(L"Translation.Y", ty);
                    }
                }

                batch.End();
                auto dq = DispatcherQueue();
                batch.Completed([dq, doRemove](auto&&, auto&&)
                {
                    dq.TryEnqueue([doRemove]() { doRemove(); });
                });
            }
            catch (...)
            {
                doRemove();
            }
        }
        else
        {
            m_expandedListFolders.insert(lowerTarget);
            parent.IsExpanded(true);
            auto const& s = ::FounderCore::SettingsStore::Instance().Get();
            auto children = ::FounderCore::FileSystemService::ListDirectory(targetPath, s.showHiddenFiles, s.showFileExtensions, s.showDotFiles);
            SortEntries(children);
            if (children.empty()) return;

            uint64_t gen = m_thumbGen->load();
            uint32_t insertAt = idx + 1;
            for (auto const& c : children)
            {
                auto fi = make<FileItem>();
                fi.Name(c.name);
                fi.FullPath(c.fullPath);
                fi.Kind(c.kind);
                fi.SizeText(c.sizeText);
                fi.DateModifiedText(c.dateModifiedText);
                fi.DateCreatedText(c.dateCreatedText);
                fi.Extension(c.extension);
                fi.IsDirectory(c.isDirectory);
                fi.IsHidden(c.isHidden);
                fi.SizeBytes(c.sizeBytes);
                fi.ModifiedTicks(c.modifiedTicks);
                fi.IconGlyph(c.iconGlyph);
                fi.Depth(parentDepth + 1);
                m_items.InsertAt(insertAt++, fi);
                RequestItemThumbnailLazy(fi, 48, gen);
            }
            RefreshAlternateRowStripes();

            uint32_t animStart = idx + 1;
            uint32_t childCount = static_cast<uint32_t>(children.size());
            uint32_t animChildCap = std::min<uint32_t>(childCount, 24);
            DispatcherQueue().TryEnqueue([this, animStart, childCount, animChildCap, kRowH]()
            {
                FileListView().UpdateLayout();
                if (!::FounderCore::FluentMotion::AreAnimationsEnabled()) return;

                try
                {
                    auto hostVis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(FileListView());
                    auto comp = hostVis.Compositor();
                    auto ease = comp.CreateCubicBezierEasingFunction({ 0.22f, 1.0f }, { 0.36f, 1.0f });
                    auto dur = std::chrono::milliseconds(200);
                    float totalShift = -kRowH * static_cast<float>(animChildCap);

                    // 1. Child rows unfurl smoothly downward from the parent folder row
                    for (uint32_t k = 0; k < animChildCap; ++k)
                    {
                        if (auto c = FileListView().ContainerFromIndex(static_cast<int32_t>(animStart + k)).try_as<UIElement>())
                        {
                            ApplyListColumnWidthsToRow(c);
                            Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(c, true);
                            auto vis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(c);
                            float startY = -kRowH * static_cast<float>(k + 1);

                            auto ty = comp.CreateScalarKeyFrameAnimation();
                            ty.InsertKeyFrame(0.0f, startY);
                            ty.InsertKeyFrame(1.0f, 0.0f, ease);
                            ty.Duration(dur);

                            auto op = comp.CreateScalarKeyFrameAnimation();
                            op.InsertKeyFrame(0.0f, 0.0f);
                            op.InsertKeyFrame(1.0f, 1.0f, ease);
                            op.Duration(std::chrono::milliseconds(170));

                            vis.StartAnimation(L"Translation.Y", ty);
                            vis.StartAnimation(L"Opacity", op);
                        }
                    }

                    // 2. Simultaneously glide ALL visible rows below from their exact pre-expand Y down to their new Y (ZERO white gap jump!)
                    uint32_t belowStart = animStart + childCount;
                    for (uint32_t r = belowStart; r < m_items.Size() && r < belowStart + 30; ++r)
                    {
                        if (auto c = FileListView().ContainerFromIndex(static_cast<int32_t>(r)).try_as<UIElement>())
                        {
                            Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetIsTranslationEnabled(c, true);
                            auto vis = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(c);
                            auto ty = comp.CreateScalarKeyFrameAnimation();
                            ty.InsertKeyFrame(0.0f, totalShift);
                            ty.InsertKeyFrame(1.0f, 0.0f, ease);
                            ty.Duration(dur);
                            vis.StartAnimation(L"Translation.Y", ty);
                        }
                    }
                }
                catch (...) {}
            });
        }
    }

    // ==================== IN-PLACE INLINE RENAME (3-LINE SCROLLABLE NON-CLIPPED OVERLAY IN ICON VIEW) ====================
    void MainWindow::StartInlineRename(winrt::Founder::FileItem const& item)
    {
        if (!item) return;
        if (m_renamingItem && m_renamingItem != item)
            CancelInlineRename(m_renamingItem);

        m_renamingItem = item;
        std::filesystem::path fp(item.FullPath().c_str());
        std::wstring fileName = fp.filename().wstring();
        item.EditName(fileName);
        item.IsRenaming(true);

        if (CurrentTab().viewMode == 0)
        {
            // Anchor floating inline-rename TextBox to exact original NameHitBox top Y (NEVER shifts upward over the icon!)
            m_renameUsingOverlay = true;
            double left = 24.0;
            double top = 96.0;
            if (auto container = IconGridView().ContainerFromItem(item).try_as<FrameworkElement>())
            {
                try
                {
                    FrameworkElement nameBox{ nullptr };
                    std::deque<DependencyObject> q;
                    q.push_back(container);
                    while (!q.empty())
                    {
                        auto cur = q.front(); q.pop_front();
                        if (auto fe = cur.try_as<FrameworkElement>(); fe && fe.Name() == L"NameHitBox")
                        {
                            nameBox = fe;
                            break;
                        }
                        int cc = VisualTreeHelper::GetChildrenCount(cur);
                        for (int i = 0; i < cc; ++i)
                            q.push_back(VisualTreeHelper::GetChild(cur, i));
                    }

                    if (nameBox)
                    {
                        auto t = nameBox.TransformToVisual(ViewsHost());
                        auto pt = t.TransformPoint({ 0.0f, 0.0f });
                        double nw = nameBox.ActualWidth();
                        left = std::clamp(pt.X + (nw - 104.0) * 0.5, 4.0, std::max(4.0, ViewsHost().ActualWidth() - 108.0));
                        // Align first line of text inside TextBox to exact same Y as NameHitBox text (expand strictly downward)
                        top = std::clamp(static_cast<double>(pt.Y) - 2.0, 4.0, std::max(4.0, ViewsHost().ActualHeight() - 30.0));
                    }
                    else
                    {
                        auto t = container.TransformToVisual(ViewsHost());
                        auto pt = t.TransformPoint({ 0.0f, 0.0f });
                        double cw = container.ActualWidth();
                        left = std::clamp(pt.X + (cw - 104.0) * 0.5, 4.0, std::max(4.0, ViewsHost().ActualWidth() - 108.0));
                        top = std::clamp(pt.Y + 78.0, 4.0, std::max(4.0, ViewsHost().ActualHeight() - 30.0));
                    }
                }
                catch (...) {}
            }

            InlineRenameOverlayBox().Text(fileName);
            Canvas::SetLeft(InlineRenameOverlayBox(), left);
            Canvas::SetTop(InlineRenameOverlayBox(), top);
            InlineRenameOverlayCanvas().Visibility(Visibility::Visible);
            InlineRenameOverlayBox().Focus(FocusState::Programmatic);

            auto dot = fileName.rfind(L'.');
            if (dot != std::wstring::npos && dot > 0 && !item.IsDirectory())
                InlineRenameOverlayBox().Select(0, static_cast<int32_t>(dot));
            else
                InlineRenameOverlayBox().SelectAll();
        }
        else
        {
            m_renameUsingOverlay = false;
        }
    }

    void MainWindow::OnInlineRenameBoxLoaded(IInspectable const& sender, RoutedEventArgs const&)
    {
        auto tb = sender.try_as<TextBox>();
        if (!tb || tb.Visibility() != Visibility::Visible) return;
        tb.Focus(FocusState::Programmatic);
        std::wstring txt = tb.Text().c_str();
        auto dot = txt.rfind(L'.');
        if (dot != std::wstring::npos && dot > 0 && m_renamingItem && !m_renamingItem.IsDirectory())
            tb.Select(0, static_cast<int32_t>(dot));
        else
            tb.SelectAll();
    }

    void MainWindow::OnInlineRenameKeyDown(IInspectable const&, KeyRoutedEventArgs const& e)
    {
        if (!m_renamingItem) return;
        if (e.Key() == Windows::System::VirtualKey::Enter)
        {
            e.Handled(true);
            CommitInlineRenameAsync(m_renamingItem);
        }
        else if (e.Key() == Windows::System::VirtualKey::Escape)
        {
            e.Handled(true);
            CancelInlineRename(m_renamingItem);
        }
    }

    void MainWindow::OnInlineRenameTextChanged(IInspectable const& sender, TextChangedEventArgs const&)
    {
        if (auto tb = sender.try_as<TextBox>())
        {
            std::wstring txt = tb.Text().c_str();
            if (txt.find(L'\r') != std::wstring::npos || txt.find(L'\n') != std::wstring::npos)
            {
                std::wstring cleaned;
                cleaned.reserve(txt.size());
                for (wchar_t ch : txt)
                    if (ch != L'\r' && ch != L'\n') cleaned.push_back(ch);
                int sel = tb.SelectionStart();
                tb.Text(cleaned);
                tb.SelectionStart(std::min<int>(sel, static_cast<int>(cleaned.size())));
            }
        }
    }

    void MainWindow::OnInlineRenameLostFocus(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_renamingItem && !m_committingRename)
            CommitInlineRenameAsync(m_renamingItem);
    }

    void MainWindow::CancelInlineRename(winrt::Founder::FileItem const& item)
    {
        if (m_renameUsingOverlay)
        {
            InlineRenameOverlayCanvas().Visibility(Visibility::Collapsed);
            m_renameUsingOverlay = false;
        }
        if (item) item.IsRenaming(false);
        if (m_renamingItem == item) m_renamingItem = nullptr;
    }

    winrt::fire_and_forget MainWindow::CommitInlineRenameAsync(winrt::Founder::FileItem item)
    {
        auto lifetime = get_strong();
        if (!item || m_committingRename) co_return;
        m_committingRename = true;

        std::wstring oldPath = item.FullPath().c_str();
        std::filesystem::path oldFp(oldPath);
        std::wstring oldFileName = oldFp.filename().wstring();
        std::wstring newName = m_renameUsingOverlay
            ? std::wstring(InlineRenameOverlayBox().Text().c_str())
            : std::wstring(item.EditName().c_str());

        if (m_renameUsingOverlay)
        {
            InlineRenameOverlayCanvas().Visibility(Visibility::Collapsed);
            m_renameUsingOverlay = false;
        }
        item.IsRenaming(false);
        if (m_renamingItem == item) m_renamingItem = nullptr;

        if (!newName.empty() && newName != oldFileName)
        {
            auto const& s = ::FounderCore::SettingsStore::Instance().Get();
            if (s.warnOnExtensionChange && !item.IsDirectory())
            {
                std::wstring oldExt = oldFp.extension().wstring();
                std::wstring newExt = std::filesystem::path(newName).extension().wstring();
                if (_wcsicmp(oldExt.c_str(), newExt.c_str()) != 0)
                {
                    ContentDialog warn;
                    warn.XamlRoot(RootGrid().XamlRoot());
                    warn.Title(box_value(::FounderCore::I18n::HTr(L"确定要更改扩展名吗？", L"Are you sure you want to change the extension?")));
                    warn.Content(box_value(::FounderCore::I18n::HTr(L"如果更改文件扩展名，文件可能会无法用原来的应用打开。", L"If you change a file name extension, the file might become unusable.")));
                    warn.PrimaryButtonText(::FounderCore::I18n::HTr(L"更改", L"Change"));
                    warn.CloseButtonText(::FounderCore::I18n::HTr(L"保留原扩展名", L"Keep Original"));
                    if (co_await warn.ShowAsync() != ContentDialogResult::Primary)
                    {
                        m_committingRename = false;
                        co_return;
                    }
                }
            }

            std::wstring outNewPath;
            if (::FounderCore::FileSystemService::RenameItem(oldPath, newName, outNewPath))
            {
                RefreshCurrentDirectory(outNewPath, false);
            }
        }
        m_committingRename = false;
    }

    void MainWindow::OnMoreFlyoutOpening(IInspectable const&, IInspectable const&)
    {
        auto& um = ::FounderCore::UndoManager::Instance();
        MoreUndoItem().Text(um.UndoMenuLabel());
        MoreUndoItem().IsEnabled(um.CanUndo());
        MoreRedoItem().Text(um.RedoMenuLabel());
        MoreRedoItem().IsEnabled(um.CanRedo());
        bool hasFolderPrefs = !m_tabs.empty() && ::FounderCore::SettingsStore::Instance().HasFolderViewPrefs(CurrentTab().currentPath);
        MoreResetFolderDefaultsItem().IsEnabled(hasFolderPrefs);
    }

    void MainWindow::OnUndoClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (::FounderCore::UndoManager::Instance().Undo(GetHwnd()))
            ::FounderCore::WindowManager::Instance().RefreshAllMainWindows();
    }

    void MainWindow::OnRedoClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (::FounderCore::UndoManager::Instance().Redo(GetHwnd()))
            ::FounderCore::WindowManager::Instance().RefreshAllMainWindows();
    }

    void MainWindow::OnBackClick(IInspectable const&, RoutedEventArgs const&)
    {
        auto& tab = CurrentTab();
        if (tab.historyIndex > 0)
        {
            tab.historyIndex--;
            NavigateTo(tab.history[tab.historyIndex], false);
        }
    }

    void MainWindow::OnForwardClick(IInspectable const&, RoutedEventArgs const&)
    {
        auto& tab = CurrentTab();
        if (tab.historyIndex + 1 < static_cast<int>(tab.history.size()))
        {
            tab.historyIndex++;
            NavigateTo(tab.history[tab.historyIndex], false);
        }
    }

    void MainWindow::OnViewModeClick(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto fe = sender.try_as<FrameworkElement>())
        {
            if (auto tag = fe.Tag().try_as<hstring>())
            {
                int mode = std::clamp(std::stoi(tag->c_str()), 0, 3);
                ApplyViewMode(mode);
                // Per-folder memory: remember for this folder only; the global default stays unchanged.
                RememberCurrentFolderViewMode();
            }
        }
    }

    void MainWindow::SyncSortMenuCheckmarks()
    {
        if (m_sortColumn < 0) m_sortColumn = 0;
        int col = m_sortColumn;
        SortNameItem().IsChecked(col == 0);
        SortDateModifiedItem().IsChecked(col == 1);
        SortSizeItem().IsChecked(col == 2);
        SortKindItem().IsChecked(col == 3);
        SortAppItem().IsChecked(col == 4);
        SortLastOpenedItem().IsChecked(col == 5);
        SortDateAddedItem().IsChecked(col == 6);
        SortDateCreatedItem().IsChecked(col == 7);
        SortTagsItem().IsChecked(col == 8);
        SortAscItem().IsChecked(m_sortAsc);
        SortDescItem().IsChecked(!m_sortAsc);

        MoreSortNameItem().IsChecked(col == 0);
        MoreSortDateModifiedItem().IsChecked(col == 1);
        MoreSortSizeItem().IsChecked(col == 2);
        MoreSortKindItem().IsChecked(col == 3);
        MoreSortAppItem().IsChecked(col == 4);
        MoreSortLastOpenedItem().IsChecked(col == 5);
        MoreSortDateAddedItem().IsChecked(col == 6);
        MoreSortDateCreatedItem().IsChecked(col == 7);
        MoreSortTagsItem().IsChecked(col == 8);
        MoreSortAscItem().IsChecked(m_sortAsc);
        MoreSortDescItem().IsChecked(!m_sortAsc);
    }

    void MainWindow::PopulateSortSubMenu(MenuFlyoutSubItem const& sub)
    {
        sub.Items().Clear();
        if (m_sortColumn < 0) m_sortColumn = 0;
        struct SortOpt { wchar_t const* label; int col; };
        const SortOpt kOpts[] = {
            { ::FounderCore::I18n::IsChinese() ? L"名称" : L"Name", 0 },
            { ::FounderCore::I18n::IsChinese() ? L"种类" : L"Kind", 3 },
            { ::FounderCore::I18n::IsChinese() ? L"应用程序" : L"Application", 4 },
            { ::FounderCore::I18n::IsChinese() ? L"上次打开日期" : L"Date Last Opened", 5 },
            { ::FounderCore::I18n::IsChinese() ? L"添加日期" : L"Date Added", 6 },
            { ::FounderCore::I18n::IsChinese() ? L"修改日期" : L"Date Modified", 1 },
            { ::FounderCore::I18n::IsChinese() ? L"创建日期" : L"Date Created", 7 },
            { ::FounderCore::I18n::IsChinese() ? L"大小" : L"Size", 2 },
            { ::FounderCore::I18n::IsChinese() ? L"标签" : L"Tags", 8 },
        };
        for (auto const& opt : kOpts)
        {
            ToggleMenuFlyoutItem ti;
            ti.Text(opt.label);
            ti.IsChecked(m_sortColumn == opt.col);
            int col = opt.col;
            ti.Click([this, col](auto&&, auto&&)
            {
                m_sortColumn = col;
                SyncSortMenuCheckmarks();
                RememberCurrentFolderSort();
                RefreshCurrentDirectory();
            });
            sub.Items().Append(ti);
        }
        sub.Items().Append(MenuFlyoutSeparator());

        ToggleMenuFlyoutItem asc;
        asc.Text(::FounderCore::I18n::HTr(L"升序", L"Ascending"));
        asc.IsChecked(m_sortAsc);
        asc.Click([this](auto&&, auto&&) { m_sortAsc = true; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); });
        sub.Items().Append(asc);

        ToggleMenuFlyoutItem desc;
        desc.Text(::FounderCore::I18n::HTr(L"降序", L"Descending"));
        desc.IsChecked(!m_sortAsc);
        desc.Click([this](auto&&, auto&&) { m_sortAsc = false; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); });
        sub.Items().Append(desc);
    }

    void MainWindow::OnSortModeClick(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto fe = sender.try_as<FrameworkElement>())
        {
            if (auto tag = fe.Tag().try_as<hstring>())
            {
                m_sortColumn = std::max(0, std::stoi(tag->c_str()));
                SyncSortMenuCheckmarks();
                RememberCurrentFolderSort();
                RefreshCurrentDirectory();
            }
        }
    }

    void MainWindow::OnSortAscClick(IInspectable const&, RoutedEventArgs const&) { m_sortAsc = true; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); }
    void MainWindow::OnSortDescClick(IInspectable const&, RoutedEventArgs const&) { m_sortAsc = false; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); }
    void MainWindow::OnSortByNameClick(IInspectable const&, RoutedEventArgs const&) { if (m_sortColumn == 0) m_sortAsc = !m_sortAsc; else m_sortColumn = 0; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); }
    void MainWindow::OnSortByDateClick(IInspectable const&, RoutedEventArgs const&) { if (m_sortColumn == 1) m_sortAsc = !m_sortAsc; else m_sortColumn = 1; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); }
    void MainWindow::OnSortByCreatedClick(IInspectable const&, RoutedEventArgs const&) { if (m_sortColumn == 7) m_sortAsc = !m_sortAsc; else m_sortColumn = 7; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); }
    void MainWindow::OnSortBySizeClick(IInspectable const&, RoutedEventArgs const&) { if (m_sortColumn == 2) m_sortAsc = !m_sortAsc; else m_sortColumn = 2; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); }
    void MainWindow::OnSortByKindClick(IInspectable const&, RoutedEventArgs const&) { if (m_sortColumn == 3) m_sortAsc = !m_sortAsc; else m_sortColumn = 3; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); }
    void MainWindow::OnSortByTagsClick(IInspectable const&, RoutedEventArgs const&) { if (m_sortColumn == 8) m_sortAsc = !m_sortAsc; else m_sortColumn = 8; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); }
    void MainWindow::OnToggleSortDirectionClick(IInspectable const&, RoutedEventArgs const&) { m_sortAsc = !m_sortAsc; SyncSortMenuCheckmarks(); RememberCurrentFolderSort(); RefreshCurrentDirectory(); }


    // ---- macOS Finder-style per-folder view & sort memory ----
    void MainWindow::RememberCurrentFolderViewMode()
    {
        if (m_isApplyingFolderPrefs || m_tabs.empty()) return;
        auto const& path = CurrentTab().currentPath;
        if (path.empty()) return;
        ::FounderCore::SettingsStore::Instance().RememberFolderViewMode(path, CurrentTab().viewMode);
    }

    void MainWindow::RememberCurrentFolderSort()
    {
        if (m_isApplyingFolderPrefs || m_tabs.empty()) return;
        auto const& path = CurrentTab().currentPath;
        if (path.empty()) return;
        ::FounderCore::SettingsStore::Instance().RememberFolderSort(path, std::max(0, m_sortColumn), m_sortAsc);
    }

    void MainWindow::ApplyResolvedViewModeForPopulatedFolder()
    {
        if (!m_hasPendingFolderViewApply) return;
        m_hasPendingFolderViewApply = false;
        int mode = std::clamp(m_pendingFolderViewMode, 0, 3);
        m_isApplyingFolderPrefs = true;
        // Column view is rebuilt by PopulateItems right after this, so skip the eager rebuild here.
        bool wasSkipping = m_skipMillerRebuildInApplyViewMode;
        m_skipMillerRebuildInApplyViewMode = true;
        ApplyViewMode(mode);
        m_skipMillerRebuildInApplyViewMode = wasSkipping;
        m_isApplyingFolderPrefs = false;
    }

    void MainWindow::OnUseViewSortAsDefaultsClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_tabs.empty()) return;
        ::FounderCore::SettingsStore::Instance().SetGlobalViewSortDefaults(
            std::clamp(CurrentTab().viewMode, 0, 3), std::max(0, m_sortColumn), m_sortAsc);
    }

    void MainWindow::OnResetFolderViewSortClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_tabs.empty()) return;
        auto& store = ::FounderCore::SettingsStore::Instance();
        auto const path = CurrentTab().currentPath;
        store.ClearFolderViewPrefs(path);
        auto eff = store.ResolveFolderView(path);
        m_isApplyingFolderPrefs = true;
        ApplyViewMode(eff.viewMode);
        m_sortColumn = eff.sortColumn;
        m_sortAsc = eff.sortAscending;
        SyncSortMenuCheckmarks();
        m_isApplyingFolderPrefs = false;
        RefreshCurrentDirectory(L"", true);
    }

    void MainWindow::OnCopyPathClick(IInspectable const&, RoutedEventArgs const&)
    {
        auto paths = GetSelectedPaths();
        if (paths.empty()) paths.push_back(CurrentTab().currentPath);
        std::wstring joined;
        for (size_t i = 0; i < paths.size(); ++i)
        {
            if (i > 0) joined += L"\r\n";
            joined += paths[i];
        }
        ::FounderCore::FileSystemService::CopyTextToClipboard(joined);
    }

    void MainWindow::OnNewFolderClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (::FounderCore::ZipService::IsZipVirtualPath(CurrentTab().currentPath)) return;
        std::wstring created;
        if (::FounderCore::FileSystemService::CreateNewFolder(CurrentTab().currentPath, created))
            RefreshCurrentDirectory(created, false);
    }

    void MainWindow::OnNewTabClick(IInspectable const&, RoutedEventArgs const&)
    {
        ::FounderCore::WindowManager::Instance().CreateNewWindow(CurrentTab().currentPath);
    }

    void MainWindow::OnNewWindowClick(IInspectable const&, RoutedEventArgs const&)
    {
        ::FounderCore::WindowManager::Instance().CreateNewWindow(::FounderCore::FileSystemService::GetDefaultStartFolder());
    }

    std::optional<RECT> MainWindow::GetPrimarySelectedItemScreenRect()
    {
        if (!m_hwnd) return std::nullopt;
        auto item = GetPrimarySelectedItem();
        if (!item) return std::nullopt;
        FrameworkElement container{ nullptr };
        if (CurrentTab().viewMode == 0)
            container = IconGridView().ContainerFromItem(item).try_as<FrameworkElement>();
        else if (CurrentTab().viewMode == 1)
            container = FileListView().ContainerFromItem(item).try_as<FrameworkElement>();
        else if (CurrentTab().viewMode == 3)
            container = GalleryFilmstrip().ContainerFromItem(item).try_as<FrameworkElement>();
        if (!container || container.ActualWidth() <= 0 || container.ActualHeight() <= 0)
            return std::nullopt;

        FrameworkElement targetEl = container;
        if (CurrentTab().viewMode == 0)
        {
            std::vector<DependencyObject> stack{ container };
            while (!stack.empty())
            {
                auto cur = stack.back();
                stack.pop_back();
                if (auto fe = cur.try_as<FrameworkElement>())
                {
                    if (fe.Name() == L"IconHitBox" && fe.ActualWidth() > 0 && fe.ActualHeight() > 0)
                    {
                        targetEl = fe;
                        break;
                    }
                }
                int cnt = VisualTreeHelper::GetChildrenCount(cur);
                for (int i = 0; i < cnt; ++i)
                    stack.push_back(VisualTreeHelper::GetChild(cur, i));
            }
        }

        try
        {
            auto pt = targetEl.TransformToVisual(nullptr).TransformPoint({ 0, 0 });
            UINT dpi = GetDpiForWindow(m_hwnd);
            double scale = static_cast<double>(dpi) / 96.0;
            POINT tl{ static_cast<LONG>(std::lround(pt.X * scale)), static_cast<LONG>(std::lround(pt.Y * scale)) };
            POINT br{
                static_cast<LONG>(std::lround((pt.X + targetEl.ActualWidth()) * scale)),
                static_cast<LONG>(std::lround((pt.Y + targetEl.ActualHeight()) * scale))
            };
            ClientToScreen(m_hwnd, &tl);
            ClientToScreen(m_hwnd, &br);
            return RECT{ tl.x, tl.y, br.x, br.y };
        }
        catch (...) { return std::nullopt; }
    }

    void MainWindow::OnQuickLookClick(IInspectable const&, RoutedEventArgs const&)
    {
        auto paths = GetSelectedPaths();
        if (paths.empty()) return;
        ::FounderCore::WindowManager::Instance().ToggleQuickLook(paths.front(), [this](int d) { StepSelectionForQuickLook(d); }, GetPrimarySelectedItemScreenRect());
    }

    void MainWindow::OnGetInfoClick(IInspectable const&, RoutedEventArgs const&)
    {
        auto paths = GetSelectedPaths();
        if (paths.empty())
            ::FounderCore::WindowManager::Instance().ShowGetInfoWindow(CurrentTab().currentPath);
        else
            ::FounderCore::WindowManager::Instance().ShowGetInfoWindows(paths);
    }

    
    void MainWindow::OnTogglePathBarClick(IInspectable const&, RoutedEventArgs const&)
    {
        auto& s = ::FounderCore::SettingsStore::Instance().Get();
        s.showPathBar = !s.showPathBar;
        ::FounderCore::SettingsStore::Instance().Save();
        ApplyBarsVisibility();
    }

    void MainWindow::OnToggleHiddenFilesClick(IInspectable const&, RoutedEventArgs const&)
    {
        auto& s = ::FounderCore::SettingsStore::Instance().Get();
        bool next = !(s.showHiddenFiles || s.showDotFiles);
        s.showHiddenFiles = next;
        s.showDotFiles = next;
        ::FounderCore::SettingsStore::Instance().Save();
        ::FounderCore::SettingsStore::Instance().NotifyChanged();
        ApplyBarsVisibility();
    }

    void MainWindow::OnOpenSettingsClick(IInspectable const&, RoutedEventArgs const&)
    {
        ::FounderCore::WindowManager::Instance().ShowSettingsWindow();
    }

    
    void MainWindow::CancelActiveSearch()
    {
        if (m_searchDebounceTimer)
            m_searchDebounceTimer.Stop();
        if (m_searchCancelToken)
            m_searchCancelToken->store(true);
    }

    void MainWindow::RunSearchAsync(std::wstring const& query, bool forceFullReload)
    {
        if (query.empty())
        {
            CancelActiveSearch();
            RefreshCurrentDirectory(L"", true);
            return;
        }

        if (m_searchCancelToken)
            m_searchCancelToken->store(true);
        auto cancelToken = std::make_shared<std::atomic<bool>>(false);
        m_searchCancelToken = cancelToken;

        auto const& s = ::FounderCore::SettingsStore::Instance().Get();
        std::wstring root = (s.searchScope == 0)
            ? ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Profile)
            : CurrentTab().currentPath;
        bool showHidden = s.showHiddenFiles;
        bool showDotFiles = s.showDotFiles;
        bool keepFoldersOnTop = s.keepFoldersOnTop;
        int sortCol = m_sortColumn;
        bool sortAsc = m_sortAsc;
        uint64_t gen = ++(*m_activeGen);
        auto activeGen = m_activeGen;
        auto dq = DispatcherQueue();
        auto weakThis = get_weak();

        std::wstring searchKey = L"SEARCH:" + CurrentTab().currentPath + L"|" + query;
        // If we are switching from a previous search query to a new one, immediately prune
        // non-matching stale items so old results (e.g. from typing "f") never linger while
        // the refined query (e.g. "founder") is scanning.
        if (m_populatedPath.rfind(L"SEARCH:", 0) == 0 && m_populatedPath != searchKey && m_items)
        {
            std::wstring qLower = query;
            std::transform(qLower.begin(), qLower.end(), qLower.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
            for (int i = static_cast<int>(m_items.Size()) - 1; i >= 0; --i)
            {
                std::wstring n = m_items.GetAt(static_cast<uint32_t>(i)).Name().c_str();
                std::transform(n.begin(), n.end(), n.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
                if (n.find(qLower) == std::wstring::npos)
                    m_items.RemoveAt(static_cast<uint32_t>(i));
            }
            m_populatedPath = searchKey;
        }

        auto sortResults = [keepFoldersOnTop, sortCol, sortAsc](std::vector<::FounderCore::FileEntry>& list)
        {
            auto const& sortStore = ::FounderCore::SettingsStore::Instance();
            std::sort(list.begin(), list.end(), [keepFoldersOnTop, sortCol, sortAsc, &sortStore](auto const& a, auto const& b)
            {
                bool foldersFirst = (sortCol == 0) && keepFoldersOnTop;
                if (foldersFirst && a.isDirectory != b.isDirectory)
                    return a.isDirectory > b.isDirectory;
                int cmp = 0;
                switch (sortCol)
                {
                case 1: cmp = (a.modifiedTicks < b.modifiedTicks) ? -1 : (a.modifiedTicks > b.modifiedTicks ? 1 : 0); break;
                case 2: cmp = (a.sizeBytes < b.sizeBytes) ? -1 : (a.sizeBytes > b.sizeBytes ? 1 : 0); break;
                case 3: cmp = _wcsicmp(a.kind.c_str(), b.kind.c_str()); break;
                case 4: cmp = _wcsicmp(a.extension.c_str(), b.extension.c_str()); break;
                case 5: cmp = (a.accessedTicks < b.accessedTicks) ? -1 : (a.accessedTicks > b.accessedTicks ? 1 : 0); break;
                case 6:
                case 7: cmp = (a.createdTicks < b.createdTicks) ? -1 : (a.createdTicks > b.createdTicks ? 1 : 0); break;
                case 8:
                {
                    auto ta = sortStore.GetTagForPath(a.fullPath);
                    auto tb = sortStore.GetTagForPath(b.fullPath);
                    cmp = _wcsicmp(ta.c_str(), tb.c_str());
                    break;
                }
                default: cmp = StrCmpLogicalW(a.name.c_str(), b.name.c_str()); break;
                }
                if (cmp == 0) cmp = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
                return sortAsc ? (cmp < 0) : (cmp > 0);
            });
        };

        std::thread([weakThis, dq, activeGen, cancelToken, root, query, searchKey, showHidden, showDotFiles, sortResults, gen, forceFullReload]()
        {
            auto pushBatch = [&](std::vector<::FounderCore::FileEntry> batch, bool fullReload)
            {
                if (cancelToken->load() || activeGen->load() != gen) return;
                sortResults(batch);
                if (cancelToken->load() || activeGen->load() != gen) return;
                auto shared = std::make_shared<std::vector<::FounderCore::FileEntry>>(std::move(batch));
                dq.TryEnqueue([weakThis, activeGen, cancelToken, gen, query, searchKey, shared, fullReload]()
                {
                    auto strong = weakThis.get();
                    if (!strong || strong->m_isClosing || cancelToken->load() || activeGen->load() != gen) return;
                    if (strong->CurrentTab().searchQuery != query) return;
                    strong->PopulateItems(searchKey, std::move(*shared), L"", fullReload);
                });
            };

            bool streamed = false;
            auto results = ::FounderCore::FileSystemService::SearchDirectory(
                root,
                query,
                true,
                *cancelToken,
                250,
                showHidden,
                showDotFiles,
                [&](std::vector<::FounderCore::FileEntry> partial)
                {
                    bool firstBatch = !streamed;
                    streamed = true;
                    // First batch replaces folder items if needed; subsequent streaming batches diff in-place
                    // so scroll position and thumbnails never jump!
                    pushBatch(std::move(partial), firstBatch ? forceFullReload : false);
                });

            if (cancelToken->load() || activeGen->load() != gen) return;
            pushBatch(std::move(results), streamed ? false : forceFullReload);
        }).detach();
    }

    void MainWindow::OnSearchTextChanged(AutoSuggestBox const& sender, AutoSuggestBoxTextChangedEventArgs const&)
    {
        if (m_suppressSearchTextChanged) return;
        std::wstring q = sender.Text().c_str();
        CurrentTab().searchQuery = q;
        if (q.empty())
        {
            CancelActiveSearch();
            RefreshCurrentDirectory(L"", true);
            return;
        }

        if (!m_searchDebounceTimer)
        {
            m_searchDebounceTimer = DispatcherTimer();
            m_searchDebounceTimer.Interval(std::chrono::milliseconds(180));
            auto weakThis = get_weak();
            m_searchDebounceTimer.Tick([weakThis](auto&&, auto&&)
            {
                if (auto strong = weakThis.get())
                {
                    strong->m_searchDebounceTimer.Stop();
                    if (!strong->m_isClosing && !strong->CurrentTab().searchQuery.empty())
                        strong->RunSearchAsync(strong->CurrentTab().searchQuery, true);
                }
            });
        }
        m_searchDebounceTimer.Stop();
        m_searchDebounceTimer.Start();
    }

    void MainWindow::OnItemDoubleTapped(IInspectable const&, DoubleTappedRoutedEventArgs const&)
    {
        OpenSelectedItems();
    }

    void MainWindow::OnViewSelectionChanged(IInspectable const&, SelectionChangedEventArgs const& e)
    {
        // O(k) delta update for macOS Finder Icon View selection visuals!
        for (auto const& obj : e.RemovedItems())
        {
            if (auto fi = obj.try_as<winrt::Founder::FileItem>())
                fi.IsSelected(false);
        }
        for (auto const& obj : e.AddedItems())
        {
            if (auto fi = obj.try_as<winrt::Founder::FileItem>())
                fi.IsSelected(true);
        }
        if (auto sel = GetPrimarySelectedItem())
        {
            ::FounderCore::WindowManager::Instance().UpdateQuickLookIfOpen(sel.FullPath().c_str());
        }
    }

    void MainWindow::OnGallerySelectionChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        if (auto sel = GalleryFilmstrip().SelectedItem().try_as<winrt::Founder::FileItem>())
        {
            UpdateGalleryStage(sel);
            ::FounderCore::WindowManager::Instance().UpdateQuickLookIfOpen(sel.FullPath().c_str());
        }
    }

    void MainWindow::OnItemRightTapped(IInspectable const& sender, RightTappedRoutedEventArgs const& e)
    {
        auto origObj = e.OriginalSource().try_as<DependencyObject>();
        if (sender == IconGridView() && !IsHitOnIconOrLabel(origObj))
        {
            e.Handled(true);
            ShowCanvasContextMenu(ViewsHost(), e.GetPosition(ViewsHost()));
            return;
        }
        auto orig = e.OriginalSource().try_as<FrameworkElement>();
        winrt::Founder::FileItem item{ nullptr };
        if (orig) item = orig.DataContext().try_as<winrt::Founder::FileItem>();
        if (!item) return;

        // Preserve multi-selection when right-clicking an ALREADY selected item!
        // Only change selection if the right-clicked item is not currently selected.
        auto listViewBase = sender.try_as<ListViewBase>();
        if (listViewBase)
        {
            bool alreadySelected = false;
            for (auto const& obj : listViewBase.SelectedItems())
            {
                if (obj == item) { alreadySelected = true; break; }
            }
            if (!alreadySelected)
            {
                listViewBase.SelectedItems().Clear();
                listViewBase.SelectedItem(item);
            }
        }

        e.Handled(true);
        auto fe = sender.as<FrameworkElement>();
        ShowItemContextMenu(fe, e.GetPosition(fe), item);
    }

    void MainWindow::OnCanvasRightTapped(IInspectable const& sender, RightTappedRoutedEventArgs const& e)
    {
        if (e.Handled()) return;
        auto fe = sender.as<FrameworkElement>();
        ShowCanvasContextMenu(fe, e.GetPosition(fe));
    }

    void MainWindow::OnItemsDragStarting(IInspectable const& sender, DragItemsStartingEventArgs const& e)
    {
        auto extractFileItem = [](IInspectable const& obj) -> winrt::Founder::FileItem
        {
            if (auto direct = obj.try_as<winrt::Founder::FileItem>())
                return direct;
            if (auto lvi = obj.try_as<ListViewItem>())
                return lvi.Tag().try_as<winrt::Founder::FileItem>();
            return nullptr;
        };

        std::vector<winrt::Founder::FileItem> sourceItems;
        for (auto const& obj : e.Items())
        {
            if (auto it = extractFileItem(obj))
                sourceItems.push_back(it);
        }

        // Ensure ALL selected items (including scrolled-out / virtualized ones!) are dragged
        // whenever the drag originates from the current selection.
        auto lvb = sender.try_as<ListViewBase>();
        if (lvb && lvb.SelectedItems().Size() > 1)
        {
            bool draggedIsSelected = false;
            for (auto const& src : sourceItems)
            {
                uint32_t idx = 0;
                if (lvb.SelectedItems().IndexOf(src, idx))
                {
                    draggedIsSelected = true;
                    break;
                }
            }
            if (draggedIsSelected)
            {
                sourceItems.clear();
                std::unordered_set<void*> seen;
                for (auto const& obj : lvb.SelectedItems())
                {
                    if (auto it = extractFileItem(obj))
                    {
                        if (seen.insert(winrt::get_abi(it)).second)
                            sourceItems.push_back(it);
                    }
                }
            }
        }

        std::vector<std::wstring> paths;
        std::vector<winrt::Founder::FileItem> validItems;
        std::wstring joined;
        for (auto const& it : sourceItems)
        {
            std::wstring p = it.FullPath().c_str();
            if (!p.empty() &&
                p != L"THIS_PC" && p != L"RECENTS" && p != L"APPS" &&
                p.rfind(L"founder://", 0) != 0 &&
                p.rfind(L"TAG:", 0) != 0 &&
                !::FounderCore::ZipService::IsZipVirtualPath(p) &&
                GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                paths.push_back(p);
                validItems.push_back(it);
                if (!joined.empty()) joined += L"\n";
                joined += p;
            }
        }
        if (paths.empty())
        {
            e.Cancel(true);
            return;
        }
        m_draggedPaths = paths;

        e.Data().Properties().Insert(L"FounderPaths", box_value(joined));
        e.Data().RequestedOperation(
            Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy |
            Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);

        // Real Windows StorageItems provider using standalone background-resuming coroutine -> ZERO UI deadlock!
        e.Data().SetDataProvider(
            Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems(),
            [paths](Windows::ApplicationModel::DataTransfer::DataProviderRequest const& req)
            {
                ProvideStorageItemsAsync(paths, req);
            });

        // Launch macOS Finder-style flocking drag visual overlay!
        POINT cursorScreen{};
        GetCursorPos(&cursorScreen);
        POINT clientOrigin{ 0, 0 };
        if (HWND hwnd = GetHwnd())
            ClientToScreen(hwnd, &clientOrigin);

        double dpiScale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
        bool isListMode = (sender == FileListView()) || (!m_tabs.empty() && CurrentTab().viewMode == 2);
        bool isDarkTheme = (RootGrid().ActualTheme() == ElementTheme::Dark);
        int thumbBucket = isListMode
            ? 48
            : std::clamp(static_cast<int>(std::round(160.0 * dpiScale)), 160, 256);

        std::vector<::FounderCore::DragFlockItem> flockItems;
        auto lookupThumb = [&](winrt::Founder::FileItem const& fi) -> std::shared_ptr<::FounderCore::DecodedThumbnail>
        {
            std::wstring p = fi.FullPath().c_str();
            auto t = ::FounderCore::ThumbnailCache::Instance().TryGetCached(p, thumbBucket, fi.ModifiedTicks(), fi.TagTintArgb());
            if (!t)
            {
                std::wstring ext = std::filesystem::path(p).extension().wstring();
                t = ::FounderCore::ThumbnailCache::Instance().TryGetCachedExtIcon(ext, fi.IsDirectory(), thumbBucket, fi.TagTintArgb());
            }
            return t;
        };

        // First collect realized containers at their exact screen positions relative to cursor
        for (auto const& fi : validItems)
        {
            if (!lvb) break;
            auto container = lvb.ContainerFromItem(fi).try_as<FrameworkElement>();
            if (!container || container.ActualWidth() <= 0 || container.ActualHeight() <= 0) continue;

            try
            {
                auto tl = container.TransformToVisual(RootGrid()).TransformPoint({ 0, 0 });
                double screenX = static_cast<double>(clientOrigin.x) + tl.X * dpiScale;
                double screenY = static_cast<double>(clientOrigin.y) + tl.Y * dpiScale;
                double itemW = container.ActualWidth() * dpiScale;
                double itemH = container.ActualHeight() * dpiScale;
                if (isListMode)
                    itemW = std::min(itemW, 320.0 * dpiScale);

                ::FounderCore::DragFlockItem df;
                df.displayName = fi.DisplayName().c_str();
                df.isDirectory = fi.IsDirectory();
                df.startOffsetX = static_cast<float>(screenX - cursorScreen.x);
                df.startOffsetY = static_cast<float>(screenY - cursorScreen.y);
                df.width = static_cast<float>(itemW);
                df.height = static_cast<float>(itemH);
                df.thumbnail = lookupThumb(fi);
                flockItems.push_back(std::move(df));
                if (flockItems.size() >= 14) break;
            }
            catch (...) {}
        }

        // Fallback if no realized container was captured (e.g. Miller column ListViewItem wrapper)
        if (flockItems.empty())
        {
            for (size_t i = 0; i < std::min<size_t>(validItems.size(), 6); ++i)
            {
                auto const& fi = validItems[i];
                ::FounderCore::DragFlockItem df;
                df.displayName = fi.DisplayName().c_str();
                df.isDirectory = fi.IsDirectory();
                df.width = static_cast<float>((isListMode ? 220.0 : 88.0) * dpiScale);
                df.height = static_cast<float>((isListMode ? 30.0 : 96.0) * dpiScale);
                df.startOffsetX = -df.width * 0.5f;
                df.startOffsetY = -df.height * 0.5f + static_cast<float>(i) * (isListMode ? 30.0f : 6.0f) * static_cast<float>(dpiScale);
                df.thumbnail = lookupThumb(fi);
                flockItems.push_back(std::move(df));
            }
        }

        ::FounderCore::DragFlockOverlay::Instance().Start(
            GetHwnd(),
            cursorScreen,
            std::move(flockItems),
            static_cast<int>(paths.size()),
            isListMode,
            isDarkTheme,
            static_cast<float>(dpiScale));
    }

    void MainWindow::OnItemsDragCompleted(ListViewBase const&, DragItemsCompletedEventArgs const&)
    {
        ::FounderCore::DragFlockOverlay::Instance().Stop();
    }

    bool MainWindow::IsSameFolderDrag(std::vector<std::wstring> const& srcPaths, std::wstring const& destFolder) const
    {
        if (srcPaths.empty() || destFolder.empty()) return false;
        std::wstring normDest = destFolder;
        while (normDest.size() > 3 && (normDest.back() == L'\\' || normDest.back() == L'/')) normDest.pop_back();
        for (auto const& sp : srcPaths)
        {
            std::wstring normSrc = sp;
            while (normSrc.size() > 3 && (normSrc.back() == L'\\' || normSrc.back() == L'/')) normSrc.pop_back();
            // Dropping onto itself or into its own descendant
            if (_wcsicmp(normSrc.c_str(), normDest.c_str()) == 0) return true;
            if (normDest.size() > normSrc.size() &&
                _wcsnicmp(normDest.c_str(), normSrc.c_str(), normSrc.size()) == 0 &&
                (normDest[normSrc.size()] == L'\\' || normDest[normSrc.size()] == L'/'))
                return true;
            // Dropping into its own parent folder (same folder)
            std::filesystem::path p(normSrc);
            std::wstring parent = p.parent_path().wstring();
            while (parent.size() > 3 && (parent.back() == L'\\' || parent.back() == L'/')) parent.pop_back();
            if (_wcsicmp(parent.c_str(), normDest.c_str()) != 0)
                return false;
        }
        return true;
    }

    void MainWindow::OnItemDragOver(IInspectable const& sender, DragEventArgs const& e)
    {
        if (::FounderCore::DragFlockOverlay::Instance().IsActive())
            e.DragUIOverride().IsContentVisible(false);
        auto fe = sender.try_as<FrameworkElement>();
        if (!fe) return;
        auto fi = fe.DataContext().try_as<winrt::Founder::FileItem>();
        if (!fi || !fi.IsDirectory()) return;

        if (m_draggingSidebarItem || e.DataView().Properties().HasKey(L"FounderSidebarKey"))
        {
            if (m_currentDropTarget) { m_currentDropTarget.IsDropTarget(false); m_currentDropTarget = nullptr; }
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
            return;
        }

        bool hasFiles = e.DataView().Properties().HasKey(L"FounderPaths") ||
            e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems());
        std::wstring destFolder = fi.FullPath().c_str();
        if (!hasFiles || !IsWritableDirectoryDropTarget(destFolder))
        {
            if (m_currentDropTarget) { m_currentDropTarget.IsDropTarget(false); m_currentDropTarget = nullptr; }
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
            return;
        }

        std::vector<std::wstring> srcPaths = ExtractFounderPathsFromDataView(e.DataView());
        if (srcPaths.empty()) srcPaths = m_draggedPaths;
        if (!srcPaths.empty() && (IsSameFolderDrag(srcPaths, destFolder) || IsSelfOrDescendantPath(srcPaths, destFolder)))
        {
            if (m_currentDropTarget) { m_currentDropTarget.IsDropTarget(false); m_currentDropTarget = nullptr; }
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
            return;
        }

        bool wantMove = ShouldMoveByDefault(srcPaths, destFolder);
        auto op = ResolveDropOperation(e.AllowedOperations(), wantMove);
        if (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::None)
        {
            if (m_currentDropTarget) { m_currentDropTarget.IsDropTarget(false); m_currentDropTarget = nullptr; }
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
            return;
        }

        if (m_currentDropTarget != fi)
        {
            if (m_currentDropTarget) m_currentDropTarget.IsDropTarget(false);
            m_currentDropTarget = fi;
            fi.IsDropTarget(true);
        }
        e.AcceptedOperation(op);
        e.DragUIOverride().IsCaptionVisible(false);
        e.DragUIOverride().IsGlyphVisible(false);
        e.Handled(true);
    }

    void MainWindow::OnItemDragLeave(IInspectable const& sender, DragEventArgs const&)
    {
        if (auto fe = sender.try_as<FrameworkElement>())
        {
            if (auto fi = fe.DataContext().try_as<winrt::Founder::FileItem>())
            {
                if (m_currentDropTarget == fi) m_currentDropTarget = nullptr;
                fi.IsDropTarget(false);
            }
        }
    }

    winrt::fire_and_forget MainWindow::OnItemDrop(IInspectable const& sender, DragEventArgs const& e)
    {
        ::FounderCore::DragFlockOverlay::Instance().Stop();
        auto lifetime = get_strong();
        auto fe = sender.try_as<FrameworkElement>();
        if (!fe) co_return;
        auto fi = fe.DataContext().try_as<winrt::Founder::FileItem>();
        if (!fi || !fi.IsDirectory()) co_return;
        fi.IsDropTarget(false);
        if (m_currentDropTarget == fi) m_currentDropTarget = nullptr;
        e.Handled(true);

        if (m_draggingSidebarItem || e.DataView().Properties().HasKey(L"FounderSidebarKey"))
        {
            m_draggedPaths.clear();
            co_return;
        }

        std::wstring destFolder = fi.FullPath().c_str();
        if (!IsWritableDirectoryDropTarget(destFolder))
        {
            m_draggedPaths.clear();
            co_return;
        }

        auto allowedOps = e.AllowedOperations();
        bool wantMoveKey = ((GetKeyState(VK_CONTROL) & 0x8000) == 0);
        bool forceMoveKey = ((GetKeyState(VK_SHIFT) & 0x8000) != 0);

        std::vector<std::wstring> srcPaths = ExtractFounderPathsFromDataView(e.DataView());
        if (srcPaths.empty() && e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))
        {
            auto deferral = e.GetDeferral();
            try
            {
                auto items = co_await e.DataView().GetStorageItemsAsync();
                for (auto const& si : items)
                {
                    std::wstring p = si.Path().c_str();
                    if (!p.empty() && _wcsicmp(p.c_str(), destFolder.c_str()) != 0)
                        srcPaths.push_back(std::move(p));
                }
            }
            catch (...) {}
            deferral.Complete();
        }
        else
        {
            srcPaths.erase(
                std::remove_if(srcPaths.begin(), srcPaths.end(), [&](std::wstring const& p)
                {
                    return p.empty() || _wcsicmp(p.c_str(), destFolder.c_str()) == 0;
                }),
                srcPaths.end());
        }

        m_draggedPaths.clear();
        if (!srcPaths.empty() && !IsSameFolderDrag(srcPaths, destFolder) && !IsSelfOrDescendantPath(srcPaths, destFolder))
        {
            bool wantMove = wantMoveKey;
            if (wantMove && !forceMoveKey && srcPaths.front().size() >= 2 && destFolder.size() >= 2 &&
                srcPaths.front()[1] == L':' && destFolder[1] == L':')
            {
                if (towupper(srcPaths.front()[0]) != towupper(destFolder[0]))
                    wantMove = false;
            }
            auto op = ResolveDropOperation(allowedOps, wantMove);
            if (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::None) co_return;
            bool isMove = (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
            RunCopyOrMoveAsync(std::move(srcPaths), destFolder, isMove, true);
        }
    }

    void MainWindow::OnCanvasDragOver(IInspectable const&, DragEventArgs const& e)
    {
        if (::FounderCore::DragFlockOverlay::Instance().IsActive())
            e.DragUIOverride().IsContentVisible(false);
        if (m_draggingSidebarItem || e.DataView().Properties().HasKey(L"FounderSidebarKey"))
        {
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            return;
        }

        bool hasFiles = e.DataView().Properties().HasKey(L"FounderPaths") ||
            e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems());
        if (!hasFiles)
        {
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            return;
        }

        std::wstring const& cur = CurrentTab().currentPath;
        std::vector<std::wstring> srcPaths = ExtractFounderPathsFromDataView(e.DataView());
        if (srcPaths.empty()) srcPaths = m_draggedPaths;

        // 1. Recycle Bin view -> Move to Recycle Bin
        if (cur == L"founder://recyclebin")
        {
            bool anyDeletable = srcPaths.empty(); // external drag from Explorer/Desktop
            for (auto const& p : srcPaths)
            {
                if (::FounderCore::FileSystemService::GetItemCapabilities(p).canDelete)
                {
                    anyDeletable = true;
                    break;
                }
            }
            if (!anyDeletable)
            {
                e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
                return;
            }
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
            e.DragUIOverride().IsCaptionVisible(true);
            e.DragUIOverride().IsGlyphVisible(true);
            e.DragUIOverride().Caption(::FounderCore::I18n::HTr(L"移到 回收站", L"Move to Recycle Bin"));
            return;
        }

        // 2. Tag virtual view -> Apply that tag to dropped files
        if (cur.rfind(L"TAG:", 0) == 0)
        {
            std::wstring tagName = cur.substr(4);
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
            e.DragUIOverride().IsCaptionVisible(true);
            e.DragUIOverride().IsGlyphVisible(true);
            e.DragUIOverride().Caption(::FounderCore::I18n::Tr(L"添加标签 \"", L"Add Tag \"") + tagName + L"\"");
            return;
        }

        // 3. Reject all other virtual / read-only views (THIS_PC, RECENTS, APPS, network, zip://, CD-ROM)
        if (!IsWritableDirectoryDropTarget(cur))
        {
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            return;
        }

        // 4. Real writable folder: prevent dropping into own parent or self/descendant
        if (!srcPaths.empty() && (IsSameFolderDrag(srcPaths, cur) || IsSelfOrDescendantPath(srcPaths, cur)))
        {
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            return;
        }

        bool wantMove = ShouldMoveByDefault(srcPaths, cur);
        e.AcceptedOperation(ResolveDropOperation(e.AllowedOperations(), wantMove));
    }

    winrt::fire_and_forget MainWindow::OnCanvasDrop(IInspectable const&, DragEventArgs const& e)
    {
        ::FounderCore::DragFlockOverlay::Instance().Stop();
        auto lifetime = get_strong();
        if (e.Handled() || m_draggingSidebarItem || e.DataView().Properties().HasKey(L"FounderSidebarKey"))
        {
            m_draggedPaths.clear();
            co_return;
        }

        bool hasFiles = e.DataView().Properties().HasKey(L"FounderPaths") ||
            e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems());
        if (!hasFiles)
        {
            m_draggedPaths.clear();
            co_return;
        }

        std::wstring cur = CurrentTab().currentPath;
        bool isRecycleBin = (cur == L"founder://recyclebin");
        bool isTagView = (cur.rfind(L"TAG:", 0) == 0);
        if (!isRecycleBin && !isTagView && !IsWritableDirectoryDropTarget(cur))
        {
            m_draggedPaths.clear();
            co_return;
        }

        auto allowedOps = e.AllowedOperations();
        bool wantMoveKey = ((GetKeyState(VK_CONTROL) & 0x8000) == 0);
        bool forceMoveKey = ((GetKeyState(VK_SHIFT) & 0x8000) != 0);

        std::vector<std::wstring> srcPaths = ExtractFounderPathsFromDataView(e.DataView());
        if (srcPaths.empty() && e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))
        {
            auto deferral = e.GetDeferral();
            try
            {
                auto items = co_await e.DataView().GetStorageItemsAsync();
                for (auto const& si : items)
                {
                    std::wstring p = si.Path().c_str();
                    if (!p.empty()) srcPaths.push_back(std::move(p));
                }
            }
            catch (...) {}
            deferral.Complete();
        }
        m_draggedPaths.clear();
        if (srcPaths.empty()) co_return;

        if (isRecycleBin)
        {
            std::vector<std::wstring> deletable;
            for (auto const& p : srcPaths)
            {
                if (::FounderCore::FileSystemService::GetItemCapabilities(p).canDelete)
                    deletable.push_back(p);
            }
            if (!deletable.empty())
                RunDeleteToRecycleBinAsync(std::move(deletable));
            co_return;
        }

        if (isTagView)
        {
            std::wstring tagName = cur.substr(4);
            for (auto const& p : srcPaths)
                ::FounderCore::SettingsStore::Instance().AddTagToPath(p, tagName);
            RefreshCurrentDirectory(L"", true);
            co_return;
        }

        if (!IsSameFolderDrag(srcPaths, cur) && !IsSelfOrDescendantPath(srcPaths, cur))
        {
            bool wantMove = wantMoveKey;
            if (wantMove && !forceMoveKey && srcPaths.front().size() >= 2 && cur.size() >= 2 &&
                srcPaths.front()[1] == L':' && cur[1] == L':')
            {
                if (towupper(srcPaths.front()[0]) != towupper(cur[0]))
                    wantMove = false;
            }
            auto op = ResolveDropOperation(allowedOps, wantMove);
            if (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::None) co_return;
            bool isMove = (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
            RunCopyOrMoveAsync(std::move(srcPaths), cur, isMove, true);
        }
    }

    void MainWindow::OnSidebarDragOver(IInspectable const&, DragEventArgs const& e)
    {
        if (::FounderCore::DragFlockOverlay::Instance().IsActive())
            e.DragUIOverride().IsContentVisible(false);
        int count = static_cast<int>(m_favoriteItems.Size());
        auto pt = e.GetPosition(FavoritesListView());
        float rowH = MeasureFavoritesRowHeight();
        // Untransformed row math: containers may be translated, so never hit-test transformed positions.
        int insertIdx = std::clamp(static_cast<int>(std::floor((static_cast<float>(pt.Y) + rowH * 0.5f) / rowH)), 0, count);
        int rowIdx = (pt.Y >= 0.0 && pt.Y < rowH * count) ? std::clamp(static_cast<int>(std::floor(pt.Y / rowH)), 0, count - 1) : -1;
        double localY = (rowIdx >= 0) ? (pt.Y - rowIdx * rowH) : 0.0;

        if (m_draggingSidebarSection == L"Tags")
        {
            ClearFavoritesDragSpace();
            HighlightSidebarDropContainer(nullptr);
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
            return;
        }

        // Case 1: Internal sidebar drag (Reorder Favorites OR Pin from Locations)
        bool isSidebarDrag = m_draggingSidebarItem || e.DataView().Properties().HasKey(L"FounderSidebarKey");
        if (isSidebarDrag)
        {
            if (m_draggingSidebarSection == L"Locations")
            {
                bool pinnableLocation = !m_draggingSidebarPath.empty() &&
                    m_draggingSidebarPath.rfind(L"founder://", 0) != 0 &&
                    (m_draggingSidebarPath == L"THIS_PC" || std::filesystem::is_directory(m_draggingSidebarPath));
                if (!pinnableLocation)
                {
                    ClearFavoritesDragSpace();
                    HighlightSidebarDropContainer(nullptr);
                    e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
                    e.Handled(true);
                    return;
                }
            }

            bool internalReorder = (m_draggingSidebarSection == L"Favorites" && m_dragSourceFavIndex >= 0);
            int targetIdx = internalReorder
                ? ((count > 0) ? std::clamp(static_cast<int>(std::floor(static_cast<float>(pt.Y) / rowH)), 0, count - 1) : 0)
                : insertIdx;
            m_dragFavDropMode = 1;
            m_dragTargetFavIndex = targetIdx;
            HighlightSidebarDropContainer(nullptr);
            ApplyFavoritesDragSpace(targetIdx, internalReorder ? 1 : 2, rowH);
            e.AcceptedOperation(m_draggingSidebarSection == L"Locations"
                ? Windows::ApplicationModel::DataTransfer::DataPackageOperation::Link
                : Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
            e.DragUIOverride().IsCaptionVisible(false);
            e.DragUIOverride().IsGlyphVisible(false);
            e.Handled(true);
            return;
        }

        // Case 2: Real files/folders dragged from main view or external Explorer
        bool hasFiles = e.DataView().Properties().HasKey(L"FounderPaths") ||
            e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems());
        if (!hasFiles)
        {
            ClearFavoritesDragSpace();
            HighlightSidebarDropContainer(nullptr);
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
            e.Handled(true);
            return;
        }

        std::vector<std::wstring> srcPaths = ExtractFounderPathsFromDataView(e.DataView());
        if (srcPaths.empty()) srcPaths = m_draggedPaths;

        bool allDirs = !srcPaths.empty();
        for (auto const& p : srcPaths)
        {
            if (!std::filesystem::is_directory(p)) { allDirs = false; break; }
        }

        // If dragging folder(s) into the insertion gap (top/bottom 28% of a row or below last item) -> Pin to Favorites
        bool inGap = (rowIdx < 0) || (allDirs && (localY < rowH * 0.28 || localY > rowH * 0.72));
        if (allDirs && inGap)
        {
            m_dragFavDropMode = 1;
            m_dragTargetFavIndex = insertIdx;
            HighlightSidebarDropContainer(nullptr);
            ApplyFavoritesDragSpace(insertIdx, 2, rowH);
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Link);
            e.DragUIOverride().IsCaptionVisible(false);
            e.DragUIOverride().IsGlyphVisible(false);
            e.Handled(true);
            EnsureSidebarDragWatchdog();
            return;
        }

        // Otherwise, drop files/folders INTO the hovered Favorite folder (Move / Copy)
        if (rowIdx >= 0 && rowIdx < count)
        {
            auto si = m_favoriteItems.GetAt(static_cast<uint32_t>(rowIdx));
            std::wstring favPath = si.Path().c_str();
            std::wstring favTitle = si.Title().c_str();
            bool isRealDir = !favPath.empty() && favPath != L"RECENTS" && favPath != L"APPS" &&
                favPath.rfind(L"founder://", 0) != 0 && std::filesystem::is_directory(favPath);
            if (isRealDir && (srcPaths.empty() || (!IsSameFolderDrag(srcPaths, favPath) && !IsSelfOrDescendantPath(srcPaths, favPath))))
            {
                bool isMove = ShouldMoveByDefault(srcPaths, favPath);
                m_dragFavDropMode = 2;
                m_dragTargetFavIndex = rowIdx;
                ClearFavoritesDragSpace();
                HighlightSidebarDropContainer(FavoritesListView().ContainerFromIndex(rowIdx).try_as<Control>());
                e.AcceptedOperation(isMove
                    ? Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move
                    : Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
                e.DragUIOverride().IsCaptionVisible(true);
                e.DragUIOverride().IsGlyphVisible(true);
                e.DragUIOverride().Caption((isMove ? ::FounderCore::I18n::Tr(L"移动到 ", L"Move to ") : ::FounderCore::I18n::Tr(L"拷贝到 ", L"Copy to ")) + favTitle);
                e.Handled(true);
                EnsureSidebarDragWatchdog();
                return;
            }
        }

        m_dragFavDropMode = 0;
        m_dragTargetFavIndex = -1;
        ClearFavoritesDragSpace();
        HighlightSidebarDropContainer(nullptr);
        e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
        e.Handled(true);
    }

    void MainWindow::OnSidebarDragLeave(IInspectable const&, DragEventArgs const&)
    {
        // DragLeave also fires when the pointer crosses onto a child element; only collapse when truly outside.
        if (IsCursorInsideFavoritesDragArea()) return;
        ClearFavoritesDragSpace();
        HighlightSidebarDropContainer(nullptr);
        m_dragTargetFavIndex = -1;
        m_dragFavDropMode = 0;
    }

    winrt::fire_and_forget MainWindow::OnSidebarDrop(IInspectable const&, DragEventArgs const& e)
    {
        auto lifetime = get_strong();
        e.Handled(true);
        int srcIdx = m_dragSourceFavIndex;
        int dstIdx = m_dragTargetFavIndex;
        int dropMode = m_dragFavDropMode;
        bool isSidebarDrag = m_draggingSidebarItem || e.DataView().Properties().HasKey(L"FounderSidebarKey");
        std::wstring sec = m_draggingSidebarSection;
        std::wstring sidebarPath = m_draggingSidebarPath;

        ResetSidebarDragVisuals();
        m_draggingSidebarItem = false;
        m_draggingSidebarSection.clear();
        m_draggingSidebarPath.clear();
        m_dragSourceFavIndex = -1;

        if (sec == L"Tags") co_return;

        auto pinAtIndex = [this](std::wstring const& pathToPin, int insertAt)
        {
            std::wstring key = L"PIN:" + pathToPin;
            std::vector<std::wstring> newOrder;
            newOrder.reserve(m_favoriteItems.Size() + 1);
            for (uint32_t i = 0; i < m_favoriteItems.Size(); ++i)
            {
                std::wstring k = m_favoriteItems.GetAt(i).Section().c_str();
                if (_wcsicmp(k.c_str(), key.c_str()) != 0)
                    newOrder.push_back(std::move(k));
            }
            int pos = (insertAt >= 0) ? std::clamp(insertAt, 0, static_cast<int>(newOrder.size())) : static_cast<int>(newOrder.size());
            newOrder.insert(newOrder.begin() + pos, key);
            ::FounderCore::SettingsStore::Instance().SetSidebarFavoritesOrder(std::move(newOrder));
            ::FounderCore::SettingsStore::Instance().PinFolder(pathToPin);
        };

        // Case 1: Internal sidebar drag — NEVER trigger OS filesystem moves!
        if (isSidebarDrag)
        {
            if (sec == L"Favorites" && srcIdx >= 0 && dstIdx >= 0 &&
                srcIdx < static_cast<int>(m_favoriteItems.Size()))
            {
                int finalIdx = std::clamp(dstIdx, 0, static_cast<int>(m_favoriteItems.Size()) - 1);
                if (finalIdx != srcIdx)
                {
                    auto item = m_favoriteItems.GetAt(static_cast<uint32_t>(srcIdx));
                    m_favoriteItems.RemoveAt(static_cast<uint32_t>(srcIdx));
                    m_favoriteItems.InsertAt(static_cast<uint32_t>(finalIdx), item);

                    std::vector<std::wstring> newOrder;
                    newOrder.reserve(m_favoriteItems.Size());
                    for (uint32_t i = 0; i < m_favoriteItems.Size(); ++i)
                        newOrder.push_back(m_favoriteItems.GetAt(i).Section().c_str());
                    ::FounderCore::SettingsStore::Instance().SetSidebarFavoritesOrder(std::move(newOrder));
                    SyncSidebarSelection();
                }
            }
            else if (sec == L"Locations")
            {
                if (sidebarPath.empty() && e.DataView().Properties().HasKey(L"FounderSidebarKey"))
                    sidebarPath = unbox_value<hstring>(e.DataView().Properties().Lookup(L"FounderSidebarKey")).c_str();
                bool pinnableLocation = !sidebarPath.empty() &&
                    sidebarPath.rfind(L"founder://", 0) != 0 &&
                    (sidebarPath == L"THIS_PC" || std::filesystem::is_directory(sidebarPath));
                if (pinnableLocation)
                {
                    pinAtIndex(sidebarPath, dstIdx);
                }
            }
            co_return;
        }

        // Case 2: Real files/folders dropped from main view or Explorer
        auto allowedOps = e.AllowedOperations();
        bool wantMoveKey = ((GetKeyState(VK_CONTROL) & 0x8000) == 0);
        bool forceMoveKey = ((GetKeyState(VK_SHIFT) & 0x8000) != 0);
        std::vector<std::wstring> srcPaths = ExtractFounderPathsFromDataView(e.DataView());
        if (srcPaths.empty() && e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))
        {
            auto deferral = e.GetDeferral();
            try
            {
                auto items = co_await e.DataView().GetStorageItemsAsync();
                for (auto const& si : items)
                {
                    std::wstring p = si.Path().c_str();
                    if (!p.empty()) srcPaths.push_back(std::move(p));
                }
            }
            catch (...) {}
            deferral.Complete();
        }
        m_draggedPaths.clear();
        if (srcPaths.empty()) co_return;

        if (dropMode == 2 && dstIdx >= 0 && dstIdx < static_cast<int>(m_favoriteItems.Size()))
        {
            std::wstring favPath = m_favoriteItems.GetAt(static_cast<uint32_t>(dstIdx)).Path().c_str();
            if (IsWritableDirectoryDropTarget(favPath) && !IsSameFolderDrag(srcPaths, favPath) && !IsSelfOrDescendantPath(srcPaths, favPath))
            {
                bool wantMove = wantMoveKey;
                if (wantMove && !forceMoveKey && srcPaths.front().size() >= 2 && favPath.size() >= 2 &&
                    srcPaths.front()[1] == L':' && favPath[1] == L':')
                {
                    if (towupper(srcPaths.front()[0]) != towupper(favPath[0]))
                        wantMove = false;
                }
                auto op = ResolveDropOperation(allowedOps, wantMove);
                if (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::None) co_return;
                bool isMove = (op == Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
                RunCopyOrMoveAsync(std::move(srcPaths), favPath, isMove, true);
            }
            co_return;
        }

        if (dropMode == 1)
        {
            int insertPos = dstIdx;
            for (auto const& p : srcPaths)
            {
                if (std::filesystem::is_directory(p))
                {
                    pinAtIndex(p, insertPos);
                    if (insertPos >= 0) ++insertPos;
                }
            }
        }
    }

    // PreviewKeyDown (tunneling) ensures Space NEVER gets swallowed by GridView/ListView!
    void MainWindow::OnRootPreviewKeyDown(IInspectable const&, KeyRoutedEventArgs const& e)
    {
        // Keyboard navigation should be allowed to bring focused items into view.
        m_lastPointerPressTick = 0;
        ClearClickScrollLock();
        if (IsTextInputFocused(RootGrid().XamlRoot()))
            return;

        bool ctrl = IsCtrlDown();
        bool shift = IsShiftDown();
        bool alt = IsAltDown();
        auto key = e.Key();

        // macOS Finder-style gating: item-targeted keys only act when something is selected.
        bool hasSelection = !GetSelectedPaths().empty();

        if (key == VirtualKey::Space && !ctrl && !alt)
        {
            auto& qlWm = ::FounderCore::WindowManager::Instance();
            if (qlWm.IsQuickLookOpen())
            {
                // Space always closes an open Quick Look, like Finder.
                e.Handled(true);
                qlWm.CloseQuickLook();
                return;
            }
            if (!hasSelection)
                return; // Nothing selected: Space does nothing and is not swallowed.
            e.Handled(true);
            OnQuickLookClick(nullptr, nullptr);
            return;
        }
        if (key == VirtualKey::F2 || (key == VirtualKey::Enter && !ctrl && !alt && !shift && !m_renamingItem && !::FounderCore::WindowManager::Instance().IsQuickLookOpen()))
        {
            if (!hasSelection) return;
            if (auto it = GetPrimarySelectedItem())
            {
                if (::FounderCore::FileSystemService::GetItemCapabilities(it.FullPath().c_str()).canRename)
                {
                    e.Handled(true);
                    StartInlineRename(it);
                }
            }
            return;
        }
        if (key == VirtualKey::F5 || (ctrl && key == VirtualKey::R))
        {
            e.Handled(true);
            RefreshCurrentDirectory(L"", true);
            return;
        }
        if (key == VirtualKey::Delete || (ctrl && key == VirtualKey::Back))
        {
            if (!hasSelection) return; // Nothing selected: no delete action.
            e.Handled(true);
            std::vector<std::wstring> deletable;
            for (auto const& p : GetSelectedPaths())
            {
                if (::FounderCore::FileSystemService::GetItemCapabilities(p).canDelete)
                    deletable.push_back(p);
            }
            if (!deletable.empty())
            {
                ::FounderCore::FileSystemService::DeleteItems(GetHwnd(), deletable, shift);
                RefreshCurrentDirectory();
            }
            return;
        }
        if (alt && key == VirtualKey::Left) { e.Handled(true); OnBackClick(nullptr, nullptr); return; }
        if (alt && key == VirtualKey::Right) { e.Handled(true); OnForwardClick(nullptr, nullptr); return; }
        if (alt && key == VirtualKey::Up)
        {
            e.Handled(true);
            std::wstring cur = CurrentTab().currentPath;
            if (::FounderCore::ZipService::IsZipVirtualPath(cur))
            {
                std::wstring parent = ::FounderCore::ZipService::GetParentPath(cur);
                if (!parent.empty()) NavigateTo(parent);
                return;
            }
            std::filesystem::path p(cur);
            if (p.has_parent_path() && p != p.parent_path()) NavigateTo(p.parent_path().wstring());
            return;
        }

        if (!ctrl) return;

        if (key == VirtualKey::A)
        {
            e.Handled(true);
            if (CurrentTab().viewMode == 0) IconGridView().SelectAll();
            else if (CurrentTab().viewMode == 1) FileListView().SelectAll();
            return;
        }
        if (shift && key == VirtualKey::Z) { e.Handled(true); OnRedoClick(nullptr, nullptr); }
        else if (key == VirtualKey::Z) { e.Handled(true); OnUndoClick(nullptr, nullptr); }
        else if (key == VirtualKey::Y) { e.Handled(true); OnRedoClick(nullptr, nullptr); }
        else if (shift && key == VirtualKey::G && !m_renamingItem) { e.Handled(true); OpenGoToFolderOverlay(); }
        else if (shift && key == VirtualKey::N) { e.Handled(true); OnNewFolderClick(nullptr, nullptr); }
        else if (shift && static_cast<int>(key) == 190) { e.Handled(true); OnToggleDotFilesClick(nullptr, nullptr); }
        else if (alt && key == VirtualKey::C) { if (!hasSelection) return; e.Handled(true); OnCopyPathClick(nullptr, nullptr); }
        else if (alt && key == VirtualKey::P) { e.Handled(true); OnTogglePathBarClick(nullptr, nullptr); }
        else if (key == VirtualKey::N) { e.Handled(true); OnNewWindowClick(nullptr, nullptr); }
        else if (key == VirtualKey::T) { e.Handled(true); OnNewTabClick(nullptr, nullptr); }
        else if (key == VirtualKey::W)
        {
            e.Handled(true);
            if (m_tabs.size() <= 1) Close();
            else
            {
                m_tabs.erase(m_tabs.begin() + m_activeTabIndex);
                if (m_activeTabIndex >= static_cast<int>(m_tabs.size())) m_activeTabIndex = static_cast<int>(m_tabs.size()) - 1;
                NavigateTo(CurrentTab().currentPath, false);
            }
        }
        else if (key == VirtualKey::I) { if (!hasSelection) return; e.Handled(true); OnGetInfoClick(nullptr, nullptr); }
        else if (key == VirtualKey::F) { e.Handled(true); OnSearchToggleClick(nullptr, nullptr); }
        else if (static_cast<int>(key) == 188) { e.Handled(true); OnOpenSettingsClick(nullptr, nullptr); }
        else if (shift && static_cast<int>(key) == 190) { e.Handled(true); OnToggleDotFilesClick(nullptr, nullptr); }
        else if (key == VirtualKey::Number1) { e.Handled(true); ApplyViewMode(0); RememberCurrentFolderViewMode(); }
        else if (key == VirtualKey::Number2) { e.Handled(true); ApplyViewMode(1); RememberCurrentFolderViewMode(); }
        else if (key == VirtualKey::Number3) { e.Handled(true); ApplyViewMode(2); RememberCurrentFolderViewMode(); }
        else if (key == VirtualKey::Number4) { e.Handled(true); ApplyViewMode(3); RememberCurrentFolderViewMode(); }
        else if (key == VirtualKey::C) { if (!hasSelection) return; e.Handled(true); ::FounderCore::FileSystemService::CopyPathsToClipboard(GetSelectedPaths(), false); }
        else if (key == VirtualKey::X) { if (!hasSelection) return; e.Handled(true); ::FounderCore::FileSystemService::CopyPathsToClipboard(GetSelectedPaths(), true); }
        else if (key == VirtualKey::V)
        {
            e.Handled(true);
            ::FounderCore::FileSystemService::PasteFromClipboard(GetHwnd(), CurrentTab().currentPath);
            RefreshCurrentDirectory();
        }
        else if (key == VirtualKey::D)
        {
            if (!hasSelection) return;
            e.Handled(true);
            ::FounderCore::FileSystemService::DuplicateItems(GetHwnd(), GetSelectedPaths());
            RefreshCurrentDirectory();
        }

    }

    void MainWindow::OnSearchToggleClick(IInspectable const&, RoutedEventArgs const&)
    {
        m_searchExpanded = true;
        SearchToggleBtn().Visibility(Visibility::Collapsed);
        SearchBox().Visibility(Visibility::Visible);
        m_lastTitleBarWidth = -1.0;
        UpdateTitleBarLayout();
        SearchBox().Focus(FocusState::Programmatic);
    }

    void MainWindow::CollapseSearchIfEmpty()
    {
        if (SearchBox().Text().empty())
        {
            m_searchExpanded = false;
            SearchBox().Visibility(Visibility::Collapsed);
            SearchToggleBtn().Visibility(Visibility::Visible);
            m_lastTitleBarWidth = -1.0;
            UpdateTitleBarLayout();
        }
    }

    void MainWindow::OnSearchLostFocus(IInspectable const&, RoutedEventArgs const&)
    {
        CollapseSearchIfEmpty();
    }

    void MainWindow::OnSearchPreviewKeyDown(IInspectable const&, KeyRoutedEventArgs const& e)
    {
        if (e.Key() == VirtualKey::Escape)
        {
            e.Handled(true);
            SearchBox().Text(L"");
            CollapseSearchIfEmpty();
            IconGridView().Focus(FocusState::Programmatic);
        }
    }

    void MainWindow::ShowTitlePathJumpMenu()
    {
        std::wstring cur = CurrentTab().currentPath;
        if (cur.empty()) return;

        MenuFlyout flyout;
        auto addEntry = [&](std::wstring const& label, std::wstring const& targetPath, std::wstring const& glyph)
        {
            MenuFlyoutItem mi;
            mi.Text(label);
            FontIcon ic;
            ic.Glyph(glyph);
            mi.Icon(ic);
            mi.Click([this, targetPath](auto&&, auto&&) { NavigateTo(targetPath); });
            flyout.Items().Append(mi);
        };

        if (::FounderCore::ZipService::IsZipVirtualPath(cur))
        {
            auto crumbs = ::FounderCore::ZipService::GetBreadcrumbs(cur);
            for (auto it = crumbs.rbegin(); it != crumbs.rend(); ++it)
                addEntry(it->first, it->second, L"\uE8B7");
            addEntry(::FounderCore::I18n::Tr(L"此电脑", L"This PC"), L"THIS_PC", L"\uE7F8");
        }
        else if (cur == L"THIS_PC" || cur == L"RECENTS" || cur == L"APPS" || cur.rfind(L"founder://", 0) == 0 || cur.rfind(L"TAG:", 0) == 0)
        {
            addEntry(FolderDisplayName(cur), cur, L"\uE8B7");
            addEntry(::FounderCore::I18n::Tr(L"此电脑", L"This PC"), L"THIS_PC", L"\uE7F8");
        }
        else
        {
            std::filesystem::path p(cur);
            while (!p.empty())
            {
                std::wstring pStr = p.wstring();
                addEntry(FolderDisplayName(pStr), pStr, L"\uE8B7");
                auto parent = p.parent_path();
                if (parent == p) break;
                p = parent;
            }
            addEntry(::FounderCore::I18n::Tr(L"此电脑", L"This PC"), L"THIS_PC", L"\uE7F8");
        }

        flyout.ShowAt(CurrentFolderTitle());
    }

    void MainWindow::EnsureMarqueeAutoScrollTimer()
    {
        if (m_marqueeScrollTimer) return;
        m_marqueeScrollTimer = DispatcherTimer();
        m_marqueeScrollTimer.Interval(std::chrono::milliseconds(16));
        m_marqueeScrollTimer.Tick([this](auto&&, auto&&) { OnMarqueeAutoScrollTick(); });
    }

    void MainWindow::OnMarqueeAutoScrollTick()
    {
        if (!m_isMarqueeDragging)
        {
            if (m_marqueeScrollTimer) m_marqueeScrollTimer.Stop();
            return;
        }
        if (!m_iconScrollViewer)
            m_iconScrollViewer = FindChildScrollViewer(IconGridView());
        if (!m_iconScrollViewer) return;

        double maxH = ViewsHost().ActualHeight();
        double delta = 0.0;
        if (m_marqueeCurrentPos.Y < 36.0)
            delta = -std::max(4.0, (36.0 - m_marqueeCurrentPos.Y) * 0.45);
        else if (m_marqueeCurrentPos.Y > maxH - 36.0)
            delta = std::max(4.0, (m_marqueeCurrentPos.Y - (maxH - 36.0)) * 0.45);

        if (delta == 0.0) return;
        double nextOffset = std::clamp(m_iconScrollViewer.VerticalOffset() + delta, 0.0, m_iconScrollViewer.ScrollableHeight());
        double actualDelta = nextOffset - m_iconScrollViewer.VerticalOffset();
        if (std::abs(actualDelta) < 0.5) return;

        m_iconScrollViewer.ChangeView(nullptr, nextOffset, nullptr, true);
        UpdateMarqueeVisualAndSelection();
    }

    // ==================== macOS Finder "前往文件夹" (Ctrl+Shift+G) ====================
    namespace
    {
        std::wstring ResolveGoToPathInput(std::wstring raw)
        {
            while (!raw.empty() && iswspace(raw.front())) raw.erase(raw.begin());
            while (!raw.empty() && iswspace(raw.back())) raw.pop_back();
            if (raw.size() >= 2 && raw.front() == L'"' && raw.back() == L'"')
                raw = raw.substr(1, raw.size() - 2);
            if (raw.empty()) return L"";

            for (auto& ch : raw)
                if (ch == L'/') ch = L'\\';

            if (raw[0] == L'~' && (raw.size() == 1 || raw[1] == L'\\'))
            {
                wchar_t profile[MAX_PATH * 2]{};
                if (GetEnvironmentVariableW(L"USERPROFILE", profile, ARRAYSIZE(profile)) > 0)
                    raw = std::wstring(profile) + raw.substr(1);
            }

            if (raw.find(L'%') != std::wstring::npos)
            {
                wchar_t expanded[4096]{};
                DWORD n = ExpandEnvironmentStringsW(raw.c_str(), expanded, ARRAYSIZE(expanded));
                if (n > 0 && n < ARRAYSIZE(expanded))
                    raw = expanded;
            }
            return raw;
        }
    }

    void MainWindow::OnGoToFolderClick(IInspectable const&, RoutedEventArgs const&)
    {
        OpenGoToFolderOverlay();
    }

    void MainWindow::OpenGoToFolderOverlay()
    {
        GoToFolderErrorText().Visibility(Visibility::Collapsed);
        GoToFolderInput().Text(L"");
        GoToFolderBackdrop().Visibility(Visibility::Visible);
        RefreshGoToFolderSuggestions(L"");
        GoToFolderInput().Focus(FocusState::Programmatic);
    }

    void MainWindow::CloseGoToFolderOverlay(bool restoreFocus)
    {
        GoToFolderBackdrop().Visibility(Visibility::Collapsed);
        GoToFolderErrorText().Visibility(Visibility::Collapsed);
        if (restoreFocus)
        {
            int vm = CurrentTab().viewMode;
            if (vm == 0) IconGridView().Focus(FocusState::Programmatic);
            else if (vm == 1) FileListView().Focus(FocusState::Programmatic);
            else RootGrid().Focus(FocusState::Programmatic);
        }
    }

    void MainWindow::OnGoToFolderBackdropPressed(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        CloseGoToFolderOverlay(true);
        e.Handled(true);
    }

    void MainWindow::OnGoToFolderCardPressed(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        e.Handled(true);
    }

    void MainWindow::RefreshGoToFolderSuggestions(std::wstring const& rawInput)
    {
        m_goToSuggestions.clear();
        GoToFolderList().Items().Clear();

        std::wstring resolved = ResolveGoToPathInput(rawInput);

        if (resolved.empty())
        {
            auto addQuick = [&](std::wstring const& label, std::wstring const& p)
            {
                if (p.empty() || !std::filesystem::exists(p)) return;
                for (auto const& ex : m_goToSuggestions)
                    if (_wcsicmp(ex.fullPath.c_str(), p.c_str()) == 0) return;
                m_goToSuggestions.push_back({ label, p, true });
            };

            for (auto const& rec : m_recentGoToPaths)
            {
                if (m_goToSuggestions.size() >= 4) break;
                addQuick(FolderDisplayName(rec), rec);
            }
            addQuick(::FounderCore::I18n::Tr(L"个人文件夹 (~)", L"Home (~)"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Profile));
            addQuick(::FounderCore::I18n::Tr(L"桌面", L"Desktop"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Desktop));
            addQuick(::FounderCore::I18n::Tr(L"文稿", L"Documents"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Documents));
            addQuick(::FounderCore::I18n::Tr(L"下载", L"Downloads"), ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_Downloads));
            addQuick(L"AppData", ::FounderCore::FileSystemService::GetKnownFolder(FOLDERID_RoamingAppData));
            addQuick(::FounderCore::I18n::Tr(L"本地磁盘 (C:)", L"Local Disk (C:)"), L"C:\\");
        }
        else
        {
            std::wstring parentDir;
            std::wstring prefix;
            if (resolved.back() == L'\\')
            {
                parentDir = resolved;
                prefix = L"";
            }
            else
            {
                auto sep = resolved.rfind(L'\\');
                if (sep != std::wstring::npos)
                {
                    parentDir = resolved.substr(0, sep + 1);
                    prefix = resolved.substr(sep + 1);
                }
            }

            if (!parentDir.empty())
            {
                std::wstring lowerPrefix = prefix;
                std::transform(lowerPrefix.begin(), lowerPrefix.end(), lowerPrefix.begin(), ::towlower);

                WIN32_FIND_DATAW fd{};
                std::wstring pattern = parentDir + L"*";
                HANDLE hFind = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
                if (hFind != INVALID_HANDLE_VALUE)
                {
                    std::vector<GoToSuggestion> folders;
                    std::vector<GoToSuggestion> files;
                    do
                    {
                        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                        std::wstring name = fd.cFileName;
                        std::wstring lowerName = name;
                        std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::towlower);
                        if (!lowerPrefix.empty() && lowerName.rfind(lowerPrefix, 0) != 0) continue;

                        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                        std::wstring full = parentDir + name;
                        std::wstring disp = name;
                        if (isDir && (fd.dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM)) != 0)
                        {
                            auto loc = ::FounderCore::FileSystemService::GetLocalizedFolderName(full, fd.dwFileAttributes);
                            if (!loc.empty()) disp = loc;
                        }
                        if (isDir) folders.push_back({ disp, full, true });
                        else files.push_back({ disp, full, false });
                        if (folders.size() + files.size() >= 64) break;
                    } while (FindNextFileW(hFind, &fd));
                    FindClose(hFind);

                    for (auto& f : folders)
                    {
                        if (m_goToSuggestions.size() >= 8) break;
                        m_goToSuggestions.push_back(std::move(f));
                    }
                    for (auto& f : files)
                    {
                        if (m_goToSuggestions.size() >= 8) break;
                        m_goToSuggestions.push_back(std::move(f));
                    }
                }
            }
        }

        for (size_t i = 0; i < m_goToSuggestions.size() && i < 8; ++i)
        {
            auto const& sg = m_goToSuggestions[i];
            Grid row;
            row.Padding({ 6, 4, 6, 4 });
            ColumnDefinition c0, c1;
            c0.Width(GridLengthHelper::FromPixels(22));
            c1.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
            row.ColumnDefinitions().Append(c0);
            row.ColumnDefinitions().Append(c1);

            FontIcon ic;
            ic.Glyph(sg.isDirectory ? L"\uE8B7" : L"\uE8A5");
            ic.FontSize(13);
            ic.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(ic, 0);
            row.Children().Append(ic);

            StackPanel textCol;
            textCol.Spacing(1);
            TextBlock nameTb;
            nameTb.Text(sg.displayName);
            nameTb.FontSize(12.5);
            nameTb.TextTrimming(TextTrimming::CharacterEllipsis);
            TextBlock pathTb;
            pathTb.Text(sg.fullPath);
            pathTb.FontSize(10.5);
            pathTb.Opacity(0.55);
            pathTb.TextTrimming(TextTrimming::CharacterEllipsis);
            textCol.Children().Append(nameTb);
            textCol.Children().Append(pathTb);
            Grid::SetColumn(textCol, 1);
            row.Children().Append(textCol);

            row.Tag(box_value(static_cast<int32_t>(i)));
            ListViewItem lvi;
            lvi.Content(row);
            lvi.Tag(box_value(static_cast<int32_t>(i)));
            lvi.Padding({ 2, 0, 2, 0 });
            lvi.MinHeight(0);
            std::wstring targetPath = sg.fullPath;
            lvi.Tapped([this, targetPath](auto&&, TappedRoutedEventArgs const& te)
            {
                te.Handled(true);
                CommitGoToFolder(targetPath);
            });
            GoToFolderList().Items().Append(lvi);
        }

        if (!m_goToSuggestions.empty())
            GoToFolderList().SelectedIndex(0);
    }

    void MainWindow::OnGoToFolderTextChanged(IInspectable const&, TextChangedEventArgs const&)
    {
        GoToFolderErrorText().Visibility(Visibility::Collapsed);
        RefreshGoToFolderSuggestions(GoToFolderInput().Text().c_str());
    }

    void MainWindow::CommitGoToFolder(std::wstring const& rawInput)
    {
        std::wstring resolved = ResolveGoToPathInput(rawInput);
        if (resolved.empty())
        {
            int idx = GoToFolderList().SelectedIndex();
            if (idx >= 0 && static_cast<size_t>(idx) < m_goToSuggestions.size())
                resolved = m_goToSuggestions[static_cast<size_t>(idx)].fullPath;
        }
        if (resolved.empty())
        {
            GoToFolderErrorText().Visibility(Visibility::Visible);
            return;
        }

        DWORD attrs = GetFileAttributesW(resolved.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES)
        {
            int idx = GoToFolderList().SelectedIndex();
            if (idx >= 0 && static_cast<size_t>(idx) < m_goToSuggestions.size())
            {
                resolved = m_goToSuggestions[static_cast<size_t>(idx)].fullPath;
                attrs = GetFileAttributesW(resolved.c_str());
            }
        }

        if (attrs == INVALID_FILE_ATTRIBUTES)
        {
            GoToFolderErrorText().Visibility(Visibility::Visible);
            return;
        }

        // Remember recent folder
        std::wstring folderToRecord = (attrs & FILE_ATTRIBUTE_DIRECTORY)
            ? resolved
            : std::filesystem::path(resolved).parent_path().wstring();
        m_recentGoToPaths.erase(std::remove_if(m_recentGoToPaths.begin(), m_recentGoToPaths.end(),
            [&](std::wstring const& s) { return _wcsicmp(s.c_str(), folderToRecord.c_str()) == 0; }),
            m_recentGoToPaths.end());
        m_recentGoToPaths.insert(m_recentGoToPaths.begin(), folderToRecord);
        if (m_recentGoToPaths.size() > 8) m_recentGoToPaths.resize(8);

        CloseGoToFolderOverlay(true);
        if (attrs & FILE_ATTRIBUTE_DIRECTORY)
        {
            NavigateTo(resolved, true);
        }
        else
        {
            auto parent = std::filesystem::path(resolved).parent_path().wstring();
            NavigateTo(parent, true, resolved);
        }
    }

    void MainWindow::OnGoToFolderKeyDown(IInspectable const&, KeyRoutedEventArgs const& e)
    {
        auto key = e.Key();
        if (key == VirtualKey::Escape)
        {
            e.Handled(true);
            CloseGoToFolderOverlay(true);
            return;
        }
        if (key == VirtualKey::Down)
        {
            int cnt = static_cast<int>(m_goToSuggestions.size());
            if (cnt > 0)
            {
                int next = std::min(cnt - 1, GoToFolderList().SelectedIndex() + 1);
                GoToFolderList().SelectedIndex(next);
            }
            e.Handled(true);
            return;
        }
        if (key == VirtualKey::Up)
        {
            int cnt = static_cast<int>(m_goToSuggestions.size());
            if (cnt > 0)
            {
                int next = std::max(0, GoToFolderList().SelectedIndex() - 1);
                GoToFolderList().SelectedIndex(next);
            }
            e.Handled(true);
            return;
        }
        if (key == VirtualKey::Tab)
        {
            int idx = GoToFolderList().SelectedIndex();
            if (idx < 0 && !m_goToSuggestions.empty()) idx = 0;
            if (idx >= 0 && static_cast<size_t>(idx) < m_goToSuggestions.size())
            {
                auto const& sg = m_goToSuggestions[static_cast<size_t>(idx)];
                std::wstring completed = sg.fullPath;
                if (sg.isDirectory && !completed.empty() && completed.back() != L'\\')
                    completed += L'\\';
                GoToFolderInput().Text(completed);
                GoToFolderInput().SelectionStart(static_cast<int32_t>(completed.size()));
                e.Handled(true);
            }
            return;
        }
        if (key == VirtualKey::Enter)
        {
            e.Handled(true);
            CommitGoToFolder(GoToFolderInput().Text().c_str());
            return;
        }
    }

    void MainWindow::OnGoToFolderSuggestionClick(IInspectable const&, ItemClickEventArgs const& e)
    {
        if (auto fe = e.ClickedItem().try_as<FrameworkElement>())
        {
            if (auto idx = fe.Tag().try_as<int32_t>())
            {
                if (*idx >= 0 && static_cast<size_t>(*idx) < m_goToSuggestions.size())
                {
                    CommitGoToFolder(m_goToSuggestions[static_cast<size_t>(*idx)].fullPath);
                }
            }
        }
    }

    // ==================== Asynchronous macOS Archive Utility-Style Compression ====================
    void MainWindow::CompressItemsAsync(std::vector<std::wstring> paths, std::wstring parentDir)
    {
        if (paths.empty() || parentDir.empty()) return;

        std::filesystem::path first(paths[0]);
        std::wstring baseLabel = (paths.size() == 1) ? first.filename().wstring() : ::FounderCore::I18n::FormatItemsCount(static_cast<int>(paths.size()));
        std::wstring zipStem = (paths.size() == 1) ? first.stem().wstring() : ::FounderCore::I18n::Tr(L"归档", L"Archive");
        if (zipStem.empty()) zipStem = ::FounderCore::I18n::Tr(L"归档", L"Archive");

        std::filesystem::path zipPath = std::filesystem::path(parentDir) / (zipStem + L".zip");
        int suffix = 2;
        while (std::filesystem::exists(zipPath))
            zipPath = std::filesystem::path(parentDir) / (zipStem + L" " + std::to_wstring(suffix++) + L".zip");
        std::wstring destZip = zipPath.wstring();

        // Build compact macOS Archive Utility-style WinUI 3 progress window (~380x126 DIP, Mica, non-blocking)
        Window progWin;
        progWin.Title(::FounderCore::I18n::HTr(L"归档实用工具", L"Archive Utility"));
        progWin.ExtendsContentIntoTitleBar(true);
        if (Microsoft::UI::Composition::SystemBackdrops::MicaController::IsSupported())
            progWin.SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop());

        Grid root;
        root.Padding({ 18, 14, 18, 14 });
        root.RowSpacing(8);
        RowDefinition r0, r1, r2;
        r0.Height(GridLengthHelper::Auto());
        r1.Height(GridLengthHelper::Auto());
        r2.Height(GridLengthHelper::Auto());
        root.RowDefinitions().Append(r0);
        root.RowDefinitions().Append(r1);
        root.RowDefinitions().Append(r2);

        TextBlock titleTb;
        titleTb.Text(::FounderCore::I18n::Tr(L"正在压缩 \"", L"Compressing \"") + baseLabel + L"\"...");
        titleTb.FontSize(13);
        titleTb.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
        titleTb.TextTrimming(TextTrimming::CharacterEllipsis);
        titleTb.Margin({ 0, 0, 36, 0 });
        Grid::SetRow(titleTb, 0);
        root.Children().Append(titleTb);

        ProgressBar progBar;
        progBar.IsIndeterminate(true);
        progBar.Minimum(0);
        progBar.Maximum(100);
        progBar.HorizontalAlignment(HorizontalAlignment::Stretch);
        Grid::SetRow(progBar, 1);
        root.Children().Append(progBar);

        Grid bottomRow;
        ColumnDefinition bc0, bc1;
        bc0.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        bc1.Width(GridLengthHelper::Auto());
        bottomRow.ColumnDefinitions().Append(bc0);
        bottomRow.ColumnDefinitions().Append(bc1);

        TextBlock subtitleTb;
        subtitleTb.Text(::FounderCore::I18n::HTr(L"正在计算项目数量...", L"Calculating items..."));
        subtitleTb.FontSize(11.5);
        subtitleTb.Opacity(0.7);
        subtitleTb.VerticalAlignment(VerticalAlignment::Center);
        subtitleTb.TextTrimming(TextTrimming::CharacterEllipsis);
        Grid::SetColumn(subtitleTb, 0);
        bottomRow.Children().Append(subtitleTb);

        Button cancelBtn;
        cancelBtn.Content(box_value(::FounderCore::I18n::HTr(L"取消", L"Cancel")));
        cancelBtn.FontSize(12);
        cancelBtn.Padding({ 12, 3, 12, 3 });
        cancelBtn.Margin({ 10, 0, 0, 0 });
        Grid::SetColumn(cancelBtn, 1);
        bottomRow.Children().Append(cancelBtn);

        Grid::SetRow(bottomRow, 2);
        root.Children().Append(bottomRow);

        progWin.Content(root);

        HWND progHwnd = nullptr;
        if (auto native = progWin.try_as<::IWindowNative>()) native->get_WindowHandle(&progHwnd);
        UINT dpi = progHwnd ? GetDpiForWindow(progHwnd) : 96;
        auto appWin = progWin.AppWindow();
        ::FounderCore::WindowManager::ApplyAppIcon(progHwnd, appWin);
        int pw = MulDiv(380, dpi, 96);
        int ph = MulDiv(126, dpi, 96);
        appWin.Resize({ pw, ph });
        if (auto presenter = appWin.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>())
        {
            presenter.IsResizable(false);
            presenter.IsMaximizable(false);
            presenter.IsMinimizable(true);
        }
        auto tb = appWin.TitleBar();
        tb.ButtonBackgroundColor(Windows::UI::Colors::Transparent());
        tb.ButtonInactiveBackgroundColor(Windows::UI::Colors::Transparent());

        if (m_hwnd && IsWindow(m_hwnd))
        {
            RECT ownerRc{};
            if (GetWindowRect(m_hwnd, &ownerRc))
            {
                int cx = (ownerRc.left + ownerRc.right) / 2 - pw / 2;
                int cy = (ownerRc.top + ownerRc.bottom) / 2 - ph / 2;
                appWin.Move({ cx, cy });
            }
        }

        struct CancelState
        {
            std::atomic<bool> cancelled{ false };
            std::mutex procMutex;
            HANDLE hProcess{ nullptr };
        };
        auto cancelState = std::make_shared<CancelState>();

        auto doCancel = [cancelState]()
        {
            cancelState->cancelled.store(true);
            std::lock_guard<std::mutex> lock(cancelState->procMutex);
            if (cancelState->hProcess)
                TerminateProcess(cancelState->hProcess, 1);
        };

        cancelBtn.Click([doCancel, progWin](auto&&, auto&&)
        {
            doCancel();
            try { progWin.Close(); } catch (...) {}
        });
        progWin.Closed([doCancel](auto&&, auto&&) { doCancel(); });
        progWin.Activate();

        auto dq = DispatcherQueue();
        auto weakMain = get_weak();
        std::thread([weakMain, dq, progWin, progBar, subtitleTb, cancelState, paths = std::move(paths), parentDir = std::move(parentDir), destZip = std::move(destZip)]()
        {
            // 1. Fast background count of total items
            uint64_t totalFiles = 0;
            for (auto const& p : paths)
            {
                if (cancelState->cancelled.load()) break;
                std::error_code ec;
                if (std::filesystem::is_directory(p, ec))
                {
                    ++totalFiles;
                    for (auto it = std::filesystem::recursive_directory_iterator(p, std::filesystem::directory_options::skip_permission_denied, ec);
                         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
                    {
                        if (cancelState->cancelled.load()) break;
                        ++totalFiles;
                    }
                }
                else
                {
                    ++totalFiles;
                }
            }
            if (totalFiles == 0) totalFiles = 1;

            if (cancelState->cancelled.load()) return;

            dq.TryEnqueue([progBar, subtitleTb, totalFiles]()
            {
                progBar.IsIndeterminate(false);
                progBar.Value(0);
                subtitleTb.Text(::FounderCore::I18n::IsChinese() ? (L"准备压缩 " + std::to_wstring(totalFiles) + L" 个项目...") : (L"Preparing to compress " + ::FounderCore::I18n::FormatItemsCount(static_cast<int>(totalFiles)) + L"..."));
            });

            // 2. Build tar.exe -a -c -v -f "<destZip>" -C "<parentDir>" "<item1>" ...
            std::wstring cmd = L"tar.exe -a -c -v -f \"" + destZip + L"\" -C \"" + parentDir + L"\"";
            for (auto const& p : paths)
            {
                std::wstring rel = std::filesystem::path(p).filename().wstring();
                if (!rel.empty())
                    cmd += L" \"" + rel + L"\"";
            }

            SECURITY_ATTRIBUTES sa{ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
            HANDLE hReadPipe = nullptr, hWritePipe = nullptr;
            bool ok = false;
            if (CreatePipe(&hReadPipe, &hWritePipe, &sa, 0))
            {
                SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);

                STARTUPINFOW si{ sizeof(STARTUPINFOW) };
                si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
                si.wShowWindow = SW_HIDE;
                si.hStdOutput = hWritePipe;
                si.hStdError = hWritePipe;

                PROCESS_INFORMATION pi{};
                std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
                cmdBuf.push_back(L'\0');

                if (CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, parentDir.c_str(), &si, &pi))
                {
                    CloseHandle(hWritePipe);
                    hWritePipe = nullptr;
                    {
                        std::lock_guard<std::mutex> lock(cancelState->procMutex);
                        cancelState->hProcess = pi.hProcess;
                    }

                    uint64_t processed = 0;
                    uint64_t lastUiTick = 0;
                    std::string partial;
                    char buf[2048];
                    DWORD bytesRead = 0;
                    while (ReadFile(hReadPipe, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0)
                    {
                        if (cancelState->cancelled.load()) break;
                        partial.append(buf, bytesRead);
                        size_t nl = 0;
                        while ((nl = partial.find('\n')) != std::string::npos)
                        {
                            std::string line = partial.substr(0, nl);
                            partial.erase(0, nl + 1);
                            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
                            if (!line.empty())
                            {
                                ++processed;
                                uint64_t now = GetTickCount64();
                                if (now - lastUiTick >= 60)
                                {
                                    lastUiTick = now;
                                    // tar -v lines look like "a folder/file.txt"
                                    std::string display = (line.size() > 2 && line[0] == 'a' && line[1] == ' ') ? line.substr(2) : line;
                                    int wlen = MultiByteToWideChar(CP_UTF8, 0, display.data(), static_cast<int>(display.size()), nullptr, 0);
                                    std::wstring wline;
                                    if (wlen > 0)
                                    {
                                        wline.resize(static_cast<size_t>(wlen));
                                        MultiByteToWideChar(CP_UTF8, 0, display.data(), static_cast<int>(display.size()), wline.data(), wlen);
                                    }
                                    double pct = std::min(99.0, static_cast<double>(processed) * 100.0 / static_cast<double>(totalFiles));
                                    dq.TryEnqueue([progBar, subtitleTb, pct, wline]()
                                    {
                                        progBar.Value(pct);
                                        if (!wline.empty()) subtitleTb.Text(wline);
                                    });
                                }
                            }
                        }
                    }

                    WaitForSingleObject(pi.hProcess, INFINITE);
                    DWORD exitCode = 1;
                    GetExitCodeProcess(pi.hProcess, &exitCode);
                    ok = (!cancelState->cancelled.load() && exitCode == 0);

                    {
                        std::lock_guard<std::mutex> lock(cancelState->procMutex);
                        cancelState->hProcess = nullptr;
                    }
                    CloseHandle(pi.hProcess);
                    CloseHandle(pi.hThread);
                }
                if (hWritePipe) CloseHandle(hWritePipe);
                CloseHandle(hReadPipe);
            }

            if (cancelState->cancelled.load() || !ok)
            {
                std::error_code ec;
                std::filesystem::remove(destZip, ec);
            }

            dq.TryEnqueue([weakMain, progWin, ok, destZip]()
            {
                try { progWin.Close(); } catch (...) {}
                if (ok)
                {
                    if (auto strong = weakMain.get())
                        strong->RefreshCurrentDirectory(destZip, true);
                }
            });
        }).detach();
    }


    void MainWindow::OnExtractAllCurrentZipClick(IInspectable const&, RoutedEventArgs const&)
    {
        std::wstring zipFile, rel;
        if (::FounderCore::ZipService::ParseZipVirtualPath(CurrentTab().currentPath, zipFile, rel))
        {
            ShowExtractAllDialog(zipFile);
        }
    }

    void MainWindow::OpenPathFromUI(std::wstring const& path, bool isDirectory)
    {
        if (path.empty()) return;

        // Double-clicking a disk image (.iso / .img / .vhd / .vhdx) mounts it natively and
        // opens the mounted drive in Founder, instead of popping the Windows "Open With" dialog.
        if (!isDirectory && ::FounderCore::FileSystemService::IsMountableDiskImage(path))
        {
            bool ctrl = IsCtrlDown();
            auto dq = DispatcherQueue();
            auto weakThis = get_weak();
            std::thread([weakThis, dq, path, ctrl]()
            {
                std::wstring root = ::FounderCore::FileSystemService::MountDiskImageAndGetDriveRoot(path);
                dq.TryEnqueue([weakThis, root, ctrl]()
                {
                    auto strong = weakThis.get();
                    if (!strong) return;
                    if (root.empty())
                    {
                        if (!strong->RootGrid().XamlRoot()) return;
                        ContentDialog dlg;
                        dlg.XamlRoot(strong->RootGrid().XamlRoot());
                        dlg.Title(box_value(::FounderCore::I18n::HTr(L"无法装载磁盘映像", L"Unable to Mount Disk Image")));
                        dlg.CloseButtonText(::FounderCore::I18n::HTr(L"好", L"OK"));
                        dlg.ShowAsync();
                        return;
                    }
                    strong->RebuildSidebar();
                    if (ctrl)
                        ::FounderCore::WindowManager::Instance().CreateNewWindow(root);
                    else
                        strong->NavigateTo(root);
                    ::FounderCore::WindowManager::Instance().RefreshAllMainWindows();
                });
            }).detach();
            return;
        }

        if (isDirectory)
        {
            if (IsCtrlDown())
                ::FounderCore::WindowManager::Instance().CreateNewWindow(path);
            else
                NavigateTo(path);
            return;
        }

        // Double-clicking a .zip file opens it inside Founder like a folder (Windows Explorer style)
        if (::FounderCore::ZipService::IsZipFilePath(path))
        {
            std::wstring zipRoot = ::FounderCore::ZipService::MakeZipVirtualPath(path, L"");
            if (IsCtrlDown())
                ::FounderCore::WindowManager::Instance().CreateNewWindow(zipRoot);
            else
                NavigateTo(zipRoot);
            return;
        }

        // Double-clicking a file inside a .zip archive
        if (::FounderCore::ZipService::IsZipVirtualPath(path))
        {
            if (::FounderCore::ZipService::IsExecutableExtension(path))
            {
                ShowZipExecutablePrompt(path);
            }
            else
            {
                OpenZipEntryAsync(path);
            }
            return;
        }

        ::FounderCore::FileSystemService::OpenItem(path);
    }

    void MainWindow::OpenZipEntryAsync(std::wstring const& zipVirtualPath)
    {
        auto dq = DispatcherQueue();
        auto weakThis = get_weak();
        std::thread([weakThis, dq, zipVirtualPath]()
        {
            std::wstring extracted;
            std::wstring err;
            bool ok = ::FounderCore::ZipService::ExtractEntryToTempCache(zipVirtualPath, extracted, &err);
            if (ok && !extracted.empty())
            {
                ::FounderCore::FileSystemService::OpenItem(extracted);
            }
            else
            {
                dq.TryEnqueue([weakThis, err]()
                {
                    if (auto strong = weakThis.get())
                    {
                        if (!strong->RootGrid().XamlRoot()) return;
                        ContentDialog dlg;
                        dlg.XamlRoot(strong->RootGrid().XamlRoot());
                        dlg.Title(box_value(::FounderCore::I18n::HTr(L"无法打开压缩文件项目", L"Unable to Open Archive Entry")));
                        dlg.Content(box_value(winrt::hstring(err.empty()
                            ? ::FounderCore::I18n::Tr(L"提取该项目失败。", L"Failed to extract this entry.")
                            : err)));
                        dlg.CloseButtonText(::FounderCore::I18n::HTr(L"确定", L"OK"));
                        dlg.ShowAsync();
                    }
                });
            }
        }).detach();
    }

    void MainWindow::ShowZipExecutablePrompt(std::wstring const& zipVirtualPath)
    {
        if (!RootGrid().XamlRoot()) return;

        std::wstring zipFile, rel;
        if (!::FounderCore::ZipService::ParseZipVirtualPath(zipVirtualPath, zipFile, rel))
            return;

        std::wstring fileName = ::FounderCore::ZipService::GetDisplayName(zipVirtualPath);

        ContentDialog dlg;
        dlg.XamlRoot(RootGrid().XamlRoot());
        dlg.Title(box_value(::FounderCore::I18n::HTr(L"压缩文件夹", L"Compressed Folder")));

        StackPanel body;
        body.Spacing(8);
        body.MaxWidth(420);

        TextBlock lead;
        lead.Text(::FounderCore::I18n::Tr(
            L"此应用程序可能依赖于此压缩文件夹中的其他文件。",
            L"This application may depend on other files in this compressed folder."));
        lead.TextWrapping(TextWrapping::Wrap);
        lead.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());

        TextBlock detail;
        detail.Text(::FounderCore::I18n::IsChinese()
            ? (L"要让 \"" + fileName + L"\" 正常运行，建议你先全部解压缩所有文件。")
            : (L"For \"" + fileName + L"\" to run properly, it is recommended that you first extract all files."));
        detail.TextWrapping(TextWrapping::Wrap);
        detail.Opacity(0.85);

        body.Children().Append(lead);
        body.Children().Append(detail);
        dlg.Content(body);

        dlg.PrimaryButtonText(::FounderCore::I18n::HTr(L"全部解压缩", L"Extract All"));
        dlg.SecondaryButtonText(::FounderCore::I18n::HTr(L"直接运行", L"Run"));
        dlg.CloseButtonText(::FounderCore::I18n::HTr(L"取消", L"Cancel"));
        dlg.DefaultButton(ContentDialogButton::Primary);

        auto weakThis = get_weak();
        auto op = dlg.ShowAsync();
        op.Completed([weakThis, zipFile, zipVirtualPath](Windows::Foundation::IAsyncOperation<ContentDialogResult> const& asyncOp, Windows::Foundation::AsyncStatus status)
        {
            if (status != Windows::Foundation::AsyncStatus::Completed) return;
            auto res = asyncOp.GetResults();
            if (auto strong = weakThis.get())
            {
                if (res == ContentDialogResult::Primary)
                {
                    strong->ShowExtractAllDialog(zipFile);
                }
                else if (res == ContentDialogResult::Secondary)
                {
                    strong->OpenZipEntryAsync(zipVirtualPath);
                }
            }
        });
    }

    void MainWindow::ShowExtractAllDialog(std::wstring const& zipFilePath)
    {
        if (zipFilePath.empty() || !RootGrid().XamlRoot()) return;

        std::wstring defaultDest = ::FounderCore::ZipService::GetDefaultExtractDestination(zipFilePath);

        ContentDialog dlg;
        dlg.XamlRoot(RootGrid().XamlRoot());
        dlg.Title(box_value(::FounderCore::I18n::HTr(L"全部解压缩", L"Extract All")));
        dlg.PrimaryButtonText(::FounderCore::I18n::HTr(L"提取", L"Extract"));
        dlg.CloseButtonText(::FounderCore::I18n::HTr(L"取消", L"Cancel"));
        dlg.DefaultButton(ContentDialogButton::Primary);

        StackPanel panel;
        panel.Spacing(10);
        panel.MinWidth(420);

        TextBlock label;
        label.Text(::FounderCore::I18n::HTr(L"文件将被提取到这个文件夹：", L"Files will be extracted to this folder:"));
        label.FontSize(13);

        Grid pathRow;
        pathRow.ColumnSpacing(8);
        ColumnDefinition c0, c1;
        c0.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        c1.Width(GridLengthHelper::Auto());
        pathRow.ColumnDefinitions().Append(c0);
        pathRow.ColumnDefinitions().Append(c1);

        TextBox destBox;
        destBox.Text(defaultDest);
        destBox.HorizontalAlignment(HorizontalAlignment::Stretch);
        Grid::SetColumn(destBox, 0);

        Button browseBtn;
        browseBtn.Content(box_value(::FounderCore::I18n::HTr(L"浏览...", L"Browse...")));
        Grid::SetColumn(browseBtn, 1);

        HWND ownerHwnd = GetHwnd();
        browseBtn.Click([ownerHwnd, destBox](auto&&, auto&&)
        {
            winrt::com_ptr<IFileOpenDialog> fod;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(fod.put()))) && fod)
            {
                DWORD opts = 0;
                if (SUCCEEDED(fod->GetOptions(&opts)))
                    fod->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);

                std::wstring cur = destBox.Text().c_str();
                std::filesystem::path initDir(cur);
                std::error_code ec;
                if (!std::filesystem::exists(initDir, ec) && initDir.has_parent_path())
                    initDir = initDir.parent_path();
                if (!initDir.empty() && std::filesystem::exists(initDir, ec))
                {
                    winrt::com_ptr<IShellItem> initItem;
                    if (SUCCEEDED(SHCreateItemFromParsingName(initDir.c_str(), nullptr, IID_PPV_ARGS(initItem.put()))) && initItem)
                        fod->SetFolder(initItem.get());
                }

                if (SUCCEEDED(fod->Show(ownerHwnd)))
                {
                    winrt::com_ptr<IShellItem> result;
                    if (SUCCEEDED(fod->GetResult(result.put())) && result)
                    {
                        PWSTR pszPath = nullptr;
                        if (SUCCEEDED(result->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath)
                        {
                            destBox.Text(pszPath);
                            CoTaskMemFree(pszPath);
                        }
                    }
                }
            }
        });

        pathRow.Children().Append(destBox);
        pathRow.Children().Append(browseBtn);

        CheckBox showAfterCb;
        showAfterCb.Content(box_value(::FounderCore::I18n::HTr(L"完成后显示提取的文件", L"Show extracted files when complete")));
        showAfterCb.IsChecked(true);

        panel.Children().Append(label);
        panel.Children().Append(pathRow);
        panel.Children().Append(showAfterCb);
        dlg.Content(panel);

        auto weakThis = get_weak();
        auto op = dlg.ShowAsync();
        op.Completed([weakThis, zipFilePath, destBox, showAfterCb](Windows::Foundation::IAsyncOperation<ContentDialogResult> const& asyncOp, Windows::Foundation::AsyncStatus status)
        {
            if (status != Windows::Foundation::AsyncStatus::Completed || asyncOp.GetResults() != ContentDialogResult::Primary)
                return;
            std::wstring dest = destBox.Text().c_str();
            size_t a = dest.find_first_not_of(L" \t\r\n");
            size_t b = dest.find_last_not_of(L" \t\r\n");
            if (a == std::wstring::npos) return;
            dest = dest.substr(a, b - a + 1);
            bool showAfter = showAfterCb.IsChecked().Value();
            if (auto strong = weakThis.get())
                strong->ExtractZipAsync(zipFilePath, dest, showAfter);
        });
    }

    void MainWindow::ExtractZipAsync(std::wstring zipFilePath, std::wstring destDir, bool showWhenComplete)
    {
        if (zipFilePath.empty() || destDir.empty()) return;

        std::wstring zipName = std::filesystem::path(zipFilePath).filename().wstring();
        if (zipName.empty()) zipName = zipFilePath;

        Window progWin;
        progWin.Title(::FounderCore::I18n::HTr(L"正在提取...", L"Extracting..."));
        progWin.ExtendsContentIntoTitleBar(true);
        if (Microsoft::UI::Composition::SystemBackdrops::MicaController::IsSupported())
            progWin.SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop());

        Grid root;
        root.Padding({ 18, 14, 18, 14 });
        root.RowSpacing(8);
        RowDefinition r0, r1, r2;
        r0.Height(GridLengthHelper::Auto());
        r1.Height(GridLengthHelper::Auto());
        r2.Height(GridLengthHelper::Auto());
        root.RowDefinitions().Append(r0);
        root.RowDefinitions().Append(r1);
        root.RowDefinitions().Append(r2);

        TextBlock titleTb;
        titleTb.Text(::FounderCore::I18n::Tr(L"正在解压 \"", L"Extracting \"") + zipName + L"\"...");
        titleTb.FontSize(13);
        titleTb.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
        titleTb.TextTrimming(TextTrimming::CharacterEllipsis);
        titleTb.Margin({ 0, 0, 36, 0 });
        Grid::SetRow(titleTb, 0);
        root.Children().Append(titleTb);

        ProgressBar progBar;
        progBar.IsIndeterminate(true);
        progBar.Minimum(0);
        progBar.Maximum(100);
        progBar.HorizontalAlignment(HorizontalAlignment::Stretch);
        Grid::SetRow(progBar, 1);
        root.Children().Append(progBar);

        Grid bottomRow;
        ColumnDefinition bc0, bc1;
        bc0.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
        bc1.Width(GridLengthHelper::Auto());
        bottomRow.ColumnDefinitions().Append(bc0);
        bottomRow.ColumnDefinitions().Append(bc1);

        TextBlock subtitleTb;
        subtitleTb.Text(::FounderCore::I18n::HTr(L"正在准备解压...", L"Preparing extraction..."));
        subtitleTb.FontSize(11.5);
        subtitleTb.Opacity(0.7);
        subtitleTb.VerticalAlignment(VerticalAlignment::Center);
        subtitleTb.TextTrimming(TextTrimming::CharacterEllipsis);
        Grid::SetColumn(subtitleTb, 0);
        bottomRow.Children().Append(subtitleTb);

        Button cancelBtn;
        cancelBtn.Content(box_value(::FounderCore::I18n::HTr(L"取消", L"Cancel")));
        cancelBtn.FontSize(12);
        cancelBtn.Padding({ 12, 3, 12, 3 });
        Grid::SetColumn(cancelBtn, 1);
        bottomRow.Children().Append(cancelBtn);

        Grid::SetRow(bottomRow, 2);
        root.Children().Append(bottomRow);
        progWin.Content(root);

        if (auto appWin = progWin.AppWindow())
        {
            HWND ownerHwnd = GetHwnd();
            UINT dpi = ownerHwnd ? GetDpiForWindow(ownerHwnd) : 96;
            int wPx = MulDiv(390, dpi, 96);
            int hPx = MulDiv(132, dpi, 96);
            appWin.Resize({ wPx, hPx });
            if (auto presenter = appWin.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>())
            {
                presenter.IsResizable(false);
                presenter.IsMaximizable(false);
                presenter.IsMinimizable(false);
            }
            RECT rc{};
            if (ownerHwnd && GetWindowRect(ownerHwnd, &rc))
            {
                int x = rc.left + ((rc.right - rc.left) - wPx) / 2;
                int y = rc.top + ((rc.bottom - rc.top) - hPx) / 2;
                appWin.Move({ x, y });
            }
        }

        auto cancelled = std::make_shared<std::atomic<bool>>(false);
        auto closed = std::make_shared<std::atomic<bool>>(false);
        cancelBtn.Click([cancelled, cancelBtn](auto&&, auto&&)
        {
            cancelled->store(true);
            cancelBtn.IsEnabled(false);
        });
        progWin.Closed([cancelled, closed](auto&&, auto&&)
        {
            closed->store(true);
            cancelled->store(true);
        });
        progWin.Activate();

        auto dq = DispatcherQueue();
        auto weakThis = get_weak();
        auto lastUiTick = std::make_shared<std::atomic<uint64_t>>(0);

        std::thread([weakThis, dq, progWin, progBar, subtitleTb, cancelled, closed, lastUiTick, zipFilePath, destDir, showWhenComplete]()
        {
            std::wstring err;
            bool ok = ::FounderCore::ZipService::ExtractAll(
                zipFilePath,
                destDir,
                *cancelled,
                [dq, progBar, subtitleTb, closed, lastUiTick](uint64_t done, uint64_t total, std::wstring const& curName)
                {
                    uint64_t now = GetTickCount64();
                    uint64_t prev = lastUiTick->load();
                    if (done < total && now - prev < 50) return;
                    lastUiTick->store(now);
                    dq.TryEnqueue([progBar, subtitleTb, closed, done, total, curName]()
                    {
                        if (closed->load()) return;
                        if (total > 0)
                        {
                            progBar.IsIndeterminate(false);
                            progBar.Value(static_cast<double>(done) * 100.0 / static_cast<double>(total));
                            std::wstring label = std::to_wstring(done) + L" / " + std::to_wstring(total);
                            if (!curName.empty()) label += L" — " + curName;
                            subtitleTb.Text(label);
                        }
                    });
                },
                &err);

            dq.TryEnqueue([weakThis, progWin, closed, cancelled, ok, err, destDir, showWhenComplete]()
            {
                if (!closed->load())
                {
                    closed->store(true);
                    progWin.Close();
                }
                if (auto strong = weakThis.get())
                {
                    if (ok && !cancelled->load())
                    {
                        if (showWhenComplete)
                            strong->NavigateTo(destDir);
                        else
                            strong->RefreshCurrentDirectory(L"", false);
                    }
                    else if (!cancelled->load() && !err.empty() && strong->RootGrid().XamlRoot())
                    {
                        ContentDialog dlg;
                        dlg.XamlRoot(strong->RootGrid().XamlRoot());
                        dlg.Title(box_value(::FounderCore::I18n::HTr(L"解压失败", L"Extraction Failed")));
                        dlg.Content(box_value(winrt::hstring(err)));
                        dlg.CloseButtonText(::FounderCore::I18n::HTr(L"确定", L"OK"));
                        dlg.ShowAsync();
                    }
                }
            });
        }).detach();
    }

    void MainWindow::ApplyLocalization()
    {
        using ::FounderCore::I18n::HTr;

        // Sidebar section headers
        SbFavoritesHeaderText().Text(HTr(L"个人收藏", L"Favorites"));
        SbLocationsHeaderText().Text(HTr(L"位置", L"Locations"));
        SbTagsHeaderText().Text(HTr(L"标签", L"Tags"));

        // Toolbar tooltips
        ToolTipService::SetToolTip(BackBtn(), box_value(HTr(L"后退", L"Back")));
        ToolTipService::SetToolTip(ForwardBtn(), box_value(HTr(L"前进", L"Forward")));
        ToolTipService::SetToolTip(ViewCompactBtn(), box_value(HTr(L"切换视图", L"Change View")));
        CompactViewIconItem().Text(HTr(L"图标", L"Icons"));
        CompactViewListItem().Text(HTr(L"列表", L"List"));
        CompactViewColumnItem().Text(HTr(L"分栏", L"Columns"));
        CompactViewGalleryItem().Text(HTr(L"画廊", L"Gallery"));
        ToolTipService::SetToolTip(ViewIconBtn(), box_value(HTr(L"图标", L"Icons")));
        ToolTipService::SetToolTip(ViewListBtn(), box_value(HTr(L"列表", L"List")));
        ToolTipService::SetToolTip(ViewColumnBtn(), box_value(HTr(L"分栏", L"Columns")));
        ToolTipService::SetToolTip(ViewGalleryBtn(), box_value(HTr(L"画廊", L"Gallery")));

        // Sort flyout
        ToolTipService::SetToolTip(SortBtn(), box_value(HTr(L"排序方式", L"Sort By")));
        SortNameItem().Text(HTr(L"名称", L"Name"));
        SortKindItem().Text(HTr(L"种类", L"Kind"));
        SortAppItem().Text(HTr(L"应用程序", L"Application"));
        SortLastOpenedItem().Text(HTr(L"上次打开日期", L"Date Last Opened"));
        SortDateAddedItem().Text(HTr(L"添加日期", L"Date Added"));
        SortDateModifiedItem().Text(HTr(L"修改日期", L"Date Modified"));
        SortDateCreatedItem().Text(HTr(L"创建日期", L"Date Created"));
        SortSizeItem().Text(HTr(L"大小", L"Size"));
        SortTagsItem().Text(HTr(L"标签", L"Tags"));
        SortAscItem().Text(HTr(L"升序", L"Ascending"));
        SortDescItem().Text(HTr(L"降序", L"Descending"));

        // Tag & More buttons
        ToolTipService::SetToolTip(TagBtn(), box_value(HTr(L"标签", L"Tags")));
        ToolTipService::SetToolTip(MoreBtn(), box_value(HTr(L"更多操作", L"Action")));
        MoreUndoItem().Text(::FounderCore::UndoManager::Instance().UndoMenuLabel());
        MoreRedoItem().Text(::FounderCore::UndoManager::Instance().RedoMenuLabel());
        MoreNewFolderItem().Text(HTr(L"新建文件夹", L"New Folder"));
        MoreExtractAllItem().Text(HTr(L"全部解压缩...", L"Extract All..."));
        MoreNewWindowItem().Text(HTr(L"新建窗口", L"New Window"));
        MoreGoToFolderItem().Text(HTr(L"前往文件夹...", L"Go to Folder..."));
        MoreQuickLookItem().Text(HTr(L"快速查看", L"Quick Look"));
        MoreGetInfoItem().Text(HTr(L"显示简介", L"Get Info"));
        MoreCopyPathItem().Text(HTr(L"拷贝路径", L"Copy Path"));
        ToggleHiddenItem().Text(HTr(L"显示隐藏文件", L"Show Hidden Files"));

        MoreSortSubItem().Text(HTr(L"排序方式", L"Sort By"));
        MoreSortNameItem().Text(HTr(L"名称", L"Name"));
        MoreSortKindItem().Text(HTr(L"种类", L"Kind"));
        MoreSortAppItem().Text(HTr(L"应用程序", L"Application"));
        MoreSortLastOpenedItem().Text(HTr(L"上次打开日期", L"Date Last Opened"));
        MoreSortDateAddedItem().Text(HTr(L"添加日期", L"Date Added"));
        MoreSortDateModifiedItem().Text(HTr(L"修改日期", L"Date Modified"));
        MoreSortDateCreatedItem().Text(HTr(L"创建日期", L"Date Created"));
        MoreSortSizeItem().Text(HTr(L"大小", L"Size"));
        MoreSortTagsItem().Text(HTr(L"标签", L"Tags"));
        MoreSortAscItem().Text(HTr(L"升序", L"Ascending"));
        MoreSortDescItem().Text(HTr(L"降序", L"Descending"));
        MoreSettingsItem().Text(HTr(L"Founder 设置", L"Founder Settings"));
        MoreUseAsDefaultsItem().Text(HTr(L"设为默认", L"Use as Defaults"));
        MoreResetFolderDefaultsItem().Text(HTr(L"恢复默认", L"Reset to Defaults"));

        // Search
        ToolTipService::SetToolTip(SearchToggleBtn(), box_value(HTr(L"搜索 (Ctrl+F)", L"Search (Ctrl+F)")));
        SearchBox().PlaceholderText(HTr(L"搜索", L"Search"));

        // Recycle Bin Banner
        RecycleBinBannerText().Text(HTr(L"回收站中的项目可以右键 \"放回原处\" 或清倒。", L"Right-click items in the Recycle Bin to Put Back, or empty the bin."));
        EmptyRecycleBinBtn().Content(box_value(HTr(L"清倒回收站", L"Empty Recycle Bin")));
        ZipArchiveBannerText().Text(HTr(L"正在浏览压缩的文件夹。", L"Browsing compressed folder."));
        ExtractAllBannerBtn().Content(box_value(HTr(L"全部解压缩...", L"Extract All...")));

        // List View column headers
        HeaderNameBtn().Content(box_value(HTr(L"名称", L"Name")));
        HeaderModifiedBtn().Content(box_value(HTr(L"修改日期", L"Date Modified")));
        HeaderCreatedBtn().Content(box_value(HTr(L"创建日期", L"Date Created")));
        HeaderSizeBtn().Content(box_value(HTr(L"大小", L"Size")));
        HeaderKindBtn().Content(box_value(HTr(L"种类", L"Kind")));
        HeaderTagsBtn().Content(box_value(HTr(L"标签", L"Tags")));

        // Gallery inspector labels
        GalleryInfoHeaderText().Text(HTr(L"信息", L"Information"));
        GalleryCreatedLabel().Text(HTr(L"创建时间", L"Created"));
        GalleryModifiedLabel().Text(HTr(L"修改时间", L"Modified"));
        GalleryTagLabel().Text(HTr(L"标签", L"Tags"));
        GalleryLocationLabel().Text(HTr(L"位置", L"Where"));

        // Go to Folder sheet
        GoToFolderInput().PlaceholderText(HTr(L"前往文件夹...", L"Go to Folder..."));
        GoToFolderErrorText().Text(HTr(L"找不到该文件夹", L"The folder cannot be found"));

        // Rebuild sidebar & refresh current directory so localized built-in names & kinds update live
        RebuildSidebar();
        if (!m_tabs.empty() && !CurrentTab().currentPath.empty())
        {
            RefreshCurrentDirectory();
        }
    }
}
