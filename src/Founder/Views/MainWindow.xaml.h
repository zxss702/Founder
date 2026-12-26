#pragma once
#include <unordered_set>
#include "MainWindow.g.h"
#include "FileSystemService.h"
#include "ThumbnailCache.h"

namespace winrt::Founder::implementation
{
    struct TabState
    {
        std::wstring currentPath;
        std::vector<std::wstring> history;
        int historyIndex{ -1 };
        int viewMode{ 0 };
        std::wstring searchQuery;
    };

    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow();
        ~MainWindow();

        HWND GetHwnd() const;
        void RestoreViewFocus();
        void ApplyLocalization();
        void RefreshCurrentDirectory(std::wstring const& selectFile = L"", bool forceFullReload = false);
        void OpenInitialLocation(std::wstring const& path, std::wstring const& selectFile = L"");
        void OpenPathInNewTab(std::wstring const& path, std::wstring const& selectFile = L"");
        void NavigateTo(std::wstring const& path, bool recordHistory = true, std::wstring const& selectFile = L"");
        std::wstring CurrentFolderPath() const { return m_tabs.empty() ? L"" : m_tabs[m_activeTabIndex].currentPath; }

        // Toolbar / View Actions
        void OnBackClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnForwardClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnViewModeClick(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnToolbarDoubleTapped(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);
        void OnSortModeClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSortAscClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSortDescClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnUseViewSortAsDefaultsClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnResetFolderViewSortClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSortByNameClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSortByDateClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSortByCreatedClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSortBySizeClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSortByKindClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSortByTagsClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnToggleSortDirectionClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnListColSplitterPressed(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnListColSplitterMoved(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnListColSplitterReleased(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnCopyPathClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnNewFolderClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnExtractAllCurrentZipClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnNewTabClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnNewWindowClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnQuickLookClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnGetInfoClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnTogglePathBarClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnToggleDotFilesClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnToggleHiddenFilesClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnOpenSettingsClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnEmptyRecycleBinClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        winrt::fire_and_forget EmptyRecycleBinAsync();

        // Search
        void OnSearchTextChanged(winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBox const& sender, winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBoxTextChangedEventArgs const& args);
        void OnSearchToggleClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSearchLostFocus(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSearchPreviewKeyDown(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e);

        // Sidebar & Splitter
        void OnSidebarFavoriteClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::ItemClickEventArgs const& e);
        void OnSidebarLocationClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::ItemClickEventArgs const& e);
        void OnSidebarEjectClick(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSidebarTagClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::ItemClickEventArgs const& e);
        void OnFavoritesDragStarting(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::DragItemsStartingEventArgs const& e);
        void OnFavoritesDragCompleted(winrt::Microsoft::UI::Xaml::Controls::ListViewBase const&, winrt::Microsoft::UI::Xaml::Controls::DragItemsCompletedEventArgs const& e);
        void OnLocationsDragStarting(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::DragItemsStartingEventArgs const& e);
        void OnLocationsDragCompleted(winrt::Microsoft::UI::Xaml::Controls::ListViewBase const&, winrt::Microsoft::UI::Xaml::Controls::DragItemsCompletedEventArgs const& e);
        void OnLocationsDragOver(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void OnLocationsDragLeave(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        winrt::fire_and_forget OnLocationsDrop(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void OnTagsDragStarting(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::DragItemsStartingEventArgs const& e);
        void OnTagsDragCompleted(winrt::Microsoft::UI::Xaml::Controls::ListViewBase const&, winrt::Microsoft::UI::Xaml::Controls::DragItemsCompletedEventArgs const& e);
        void OnTagsDragOver(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void OnTagsDragLeave(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        winrt::fire_and_forget OnTagsDrop(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void OnSidebarItemRightTapped(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::RightTappedRoutedEventArgs const& e);

        void OnSplitterPointerPressed(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnSplitterPointerMoved(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnSplitterPointerReleased(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnSplitterPointerCaptureLost(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnToolbarTagFlyoutOpening(winrt::Windows::Foundation::IInspectable const&, winrt::Windows::Foundation::IInspectable const&);
        void OnMoreFlyoutOpening(winrt::Windows::Foundation::IInspectable const&, winrt::Windows::Foundation::IInspectable const&);
        void OnUndoClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnRedoClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSplitterPointerEntered(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnSplitterPointerExited(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);

        // File views
        void OnItemDoubleTapped(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);
        void OnViewSelectionChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
        void OnGallerySelectionChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
        void OnItemRightTapped(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::RightTappedRoutedEventArgs const& e);
        void OnCanvasRightTapped(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::RightTappedRoutedEventArgs const& e);
        void OnContainerContentChanging(winrt::Microsoft::UI::Xaml::Controls::ListViewBase const& sender, winrt::Microsoft::UI::Xaml::Controls::ContainerContentChangingEventArgs const& args);

        // List View expandable folders & column header right-click
        void OnListExpandChevronClick(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnListHeaderRightTapped(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::RightTappedRoutedEventArgs const& e);

        // Inline Rename
        void OnInlineRenameBoxLoaded(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnInlineRenameKeyDown(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e);
        void OnInlineRenameLostFocus(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OnInlineRenameTextChanged(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Controls::TextChangedEventArgs const& e);

        // IconView Rubber-Band Marquee Selection
        void OnIconGridPointerPressed(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnIconGridPointerMoved(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnIconGridPointerReleased(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnIconGridPointerCaptureLost(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);

        // Drag & Drop (External StorageItems + Folder Drop-Target Highlight + Sidebar)
        void OnItemsDragStarting(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Controls::DragItemsStartingEventArgs const& e);
        void OnItemsDragCompleted(winrt::Microsoft::UI::Xaml::Controls::ListViewBase const&, winrt::Microsoft::UI::Xaml::Controls::DragItemsCompletedEventArgs const& e);
        void OnItemDragOver(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void OnItemDragLeave(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        winrt::fire_and_forget OnItemDrop(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void OnCanvasDragOver(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        winrt::fire_and_forget OnCanvasDrop(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void OnSidebarDragOver(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void OnSidebarDragLeave(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        winrt::fire_and_forget OnSidebarDrop(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);

        // Keyboard (PreviewKeyDown catches Space for Quick Look, F2 for Inline Rename, Ctrl+Shift+. for dotfiles, Ctrl+Shift+G for Go to Folder)
        void OnRootPreviewKeyDown(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e);

        // macOS Finder "前往文件夹" (Ctrl+Shift+G)
        void OnGoToFolderClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnGoToFolderBackdropPressed(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnGoToFolderCardPressed(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OnGoToFolderTextChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::TextChangedEventArgs const&);
        void OnGoToFolderKeyDown(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e);
        void OnGoToFolderSuggestionClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::ItemClickEventArgs const& e);

    private:
        TabState& CurrentTab();
        winrt::Founder::FileItem GetPrimarySelectedItem();
        std::wstring GetFriendlyTitle(std::wstring const& path) const;
        void UpdateTitleBarLayout(bool forceRegions = false);
        void PopulateItems(std::wstring const& dirPath, std::vector<::FounderCore::FileEntry> entries, std::wstring const& selectFile = L"", bool forceFullReload = false);
        void DiffItemsInPlace(std::vector<::FounderCore::FileEntry> const& entries, std::wstring const& selectFile);
        void SortEntries(std::vector<::FounderCore::FileEntry>& entries) const;
        void RequestItemThumbnailLazy(winrt::Founder::FileItem const& item, int sizeBucket, uint64_t generation, bool forceReplace = false);
        void RefreshAllVisibleItemTags();
        void ApplyViewMode(int mode);
        void UpdateSymmetricIconGrid(double viewportWidth);
        void ApplyListColumnsVisibility();
        void ApplyListColumnWidthsToRow(winrt::Microsoft::UI::Xaml::DependencyObject const& rowRoot);
        void SyncAllListRowColumnWidths();
        void SyncSortMenuCheckmarks();
        void RememberCurrentFolderViewMode();
        void RememberCurrentFolderSort();
        void ApplyResolvedViewModeForPopulatedFolder();
        void PopulateSortSubMenu(winrt::Microsoft::UI::Xaml::Controls::MenuFlyoutSubItem const& sub);
        void AnimateSidebarReorderGap(winrt::Microsoft::UI::Xaml::Controls::ListView const& lv, int count, int sourceIndex, int targetIndex);
        void ResetSidebarReorderGap(winrt::Microsoft::UI::Xaml::Controls::ListView const& lv, int count);
        void ResetSidebarDragVisuals();
        float MeasureFavoritesRowHeight();
        void ApplyFavoritesDragSpace(int insertIdx, int mode, float rowH);
        void ClearFavoritesDragSpace();
        bool IsCursorInsideFavoritesDragArea();
        void EnsureSidebarDragWatchdog();
        void HighlightSidebarDropContainer(winrt::Microsoft::UI::Xaml::Controls::Control const& container);
        bool IsHitOnIconOrLabel(winrt::Microsoft::UI::Xaml::DependencyObject const& orig) const;
        void EnsureChildCursorSubclass();
        std::optional<RECT> GetPrimarySelectedItemScreenRect();
        bool IsSameFolderDrag(std::vector<std::wstring> const& srcPaths, std::wstring const& destFolder) const;
        void StartRecycleBinWatcher();
        void StopRecycleBinWatcher();
        void StartRecycleBinFsWatcher();
        void StopRecycleBinFsWatcher();
        void SnapshotRecycleBinState();
        void RefreshRecycleBinIfChangedOnActivate();
        void RunDeleteToRecycleBinAsync(std::vector<std::wstring> paths);
        void RunCopyOrMoveAsync(std::vector<std::wstring> srcPaths, std::wstring destFolder, bool isMove, bool recordUndo = true);
        void RefreshAlternateRowStripes();
        void RebuildSidebar();
        void EjectDriveAsync(std::wstring const& driveRoot);
        void RebuildPathBar();
        void RebuildToolbarTagFlyout();
        winrt::Microsoft::UI::Xaml::UIElement BuildMultiTagPopoverContent(std::vector<std::wstring> const& paths, winrt::Microsoft::UI::Xaml::Controls::Flyout const& hostFlyout);
        void ShowRenameTagDialog(std::wstring const& oldTagName);
        void ApplyBarsVisibility();
        void UpdateNavButtons();
        void RebuildMillerColumns(std::wstring const& rootPath);
        void AppendMillerColumn(std::wstring const& folderPath, int columnIndex);
        void ShowMillerPreviewColumn(winrt::Founder::FileItem const& item);
        void UpdateGalleryStage(winrt::Founder::FileItem const& item);
        void SyncSelectionVisuals();
        void SyncSidebarSelection();
        void CollapseAllExpandedListFolders();
        std::vector<winrt::Founder::FileItem> GetSelectedItems();
        std::vector<std::wstring> GetSelectedPaths();
        void OpenSelectedItems();
        void StepSelectionForQuickLook(int delta);
        void StartInlineRename(winrt::Founder::FileItem const& item);
        winrt::fire_and_forget CommitInlineRenameAsync(winrt::Founder::FileItem item);
        void CancelInlineRename(winrt::Founder::FileItem const& item);
        void ShowItemContextMenu(winrt::Microsoft::UI::Xaml::FrameworkElement const& target, winrt::Windows::Foundation::Point pt, winrt::Founder::FileItem const& item);
        void ShowCanvasContextMenu(winrt::Microsoft::UI::Xaml::FrameworkElement const& target, winrt::Windows::Foundation::Point pt);
        void UpdateMarqueeVisualAndSelection();
        void UpdateMarqueeSelection(winrt::Windows::Foundation::Rect const& contentRect);
        void EndMarqueeSelection();
        bool IsPointerAutoScrollSuppressed() const;
        void AttachNoPointerAutoScrollHook(winrt::Microsoft::UI::Xaml::Controls::ListViewBase const& view);
        void ArmClickScrollLock(winrt::Microsoft::UI::Xaml::Controls::ScrollViewer const& sv, uint64_t durationMs = 350);
        void ClearClickScrollLock();
        void ShowTitlePathJumpMenu();
        void CollapseSearchIfEmpty();
        void CancelActiveSearch();
        void RunSearchAsync(std::wstring const& query, bool forceFullReload);
        void OpenGoToFolderOverlay();
        void CloseGoToFolderOverlay(bool restoreFocus = true);
        void RefreshGoToFolderSuggestions(std::wstring const& rawInput);
        void CommitGoToFolder(std::wstring const& rawInput);
        void CompressItemsAsync(std::vector<std::wstring> paths, std::wstring parentDir);
        void OpenPathFromUI(std::wstring const& path, bool isDirectory);
        void OpenZipEntryAsync(std::wstring const& zipVirtualPath);
        void ShowZipExecutablePrompt(std::wstring const& zipVirtualPath);
        void ShowExtractAllDialog(std::wstring const& zipFilePath);
        void ExtractZipAsync(std::wstring zipFilePath, std::wstring destDir, bool showWhenComplete);
        void EnsureMarqueeAutoScrollTimer();
        void OnMarqueeAutoScrollTick();
        bool DiffItemsInPlace(std::vector<::FounderCore::FileEntry> const& entries, std::wstring const& selectFile, bool& outChanged);

        static LRESULT CALLBACK MainMinSizeSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
        static LRESULT CALLBACK ChildCursorSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);

        std::vector<TabState> m_tabs;
        int m_activeTabIndex{ 0 };
        winrt::Windows::Foundation::Collections::IObservableVector<winrt::Founder::FileItem> m_items{ nullptr };
        winrt::Windows::Foundation::Collections::IObservableVector<winrt::Founder::SidebarItem> m_favoriteItems{ nullptr };
        winrt::Windows::Foundation::Collections::IObservableVector<winrt::Founder::SidebarItem> m_locationItems{ nullptr };
        winrt::Windows::Foundation::Collections::IObservableVector<winrt::Founder::SidebarItem> m_tagItems{ nullptr };
        std::wstring m_populatedPath;
        int m_sortColumn{ 0 };
        bool m_sortAsc{ true };
        bool m_isApplyingFolderPrefs{ false };          // true while navigation applies resolved per-folder prefs (never writes back)
        bool m_hasPendingFolderViewApply{ false };      // apply resolved view mode together with the new folder content
        int m_pendingFolderViewMode{ 0 };
        bool m_skipMillerRebuildInApplyViewMode{ false };
        std::shared_ptr<std::atomic<uint64_t>> m_activeGen{ std::make_shared<std::atomic<uint64_t>>(0) };
        std::shared_ptr<std::atomic<uint64_t>> m_thumbGen{ std::make_shared<std::atomic<uint64_t>>(1) };
        struct PendingThumbUpdate
        {
            winrt::Founder::FileItem item{ nullptr };
            std::wstring expectedPath;
            std::shared_ptr<::FounderCore::DecodedThumbnail> decoded;
            bool forceReplace{ false };
        };
        std::mutex m_pendingThumbsMutex;
        std::vector<PendingThumbUpdate> m_pendingThumbs;
        std::atomic<bool> m_thumbFlushScheduled{ false };
        void FlushPendingThumbnails();
        // Scroll recovery: re-request / re-sync thumbnails of realized visible tiles so fast
        // scrolling can never leave permanently blank tiles behind.
        void EnsureThumbnailScrollRecoveryHooks();
        void ScheduleVisibleThumbnailSweep();
        void SweepVisibleRealizedThumbnails();
        void SyncContainerThumbnailVisual(winrt::Microsoft::UI::Xaml::DependencyObject const& container, winrt::Founder::FileItem const& item);
        bool m_thumbScrollHooksAttached{ false };
        bool m_thumbHookIcon{ false };
        bool m_thumbHookList{ false };
        bool m_thumbHookGallery{ false };
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_thumbSweepTimer{ nullptr };
        size_t m_settingsSubId{ 0 };
        ::FounderCore::DirectoryWatcher m_watcher;
        ULONG m_recycleBinNotifyId{ 0 };
        // Kernel-level watcher on X:\$Recycle.Bin\<SID> of every fixed drive.
        std::thread m_recycleBinFsThread;
        HANDLE m_recycleBinFsStopEvent{ nullptr };
        std::atomic<bool> m_recycleBinFsRunning{ false };
        int64_t m_recycleBinSnapshotItems{ -1 };
        int64_t m_recycleBinSnapshotBytes{ -1 };
        std::shared_ptr<std::atomic<bool>> m_searchCancelToken{ std::make_shared<std::atomic<bool>>(false) };
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_searchDebounceTimer{ nullptr };
        bool m_suppressSearchTextChanged{ false };
        std::wstring m_selectedMillerPath;
        HWND m_hwnd{ nullptr };

        // Guard layout updates against feedback loops and teardown after Closed
        bool m_isClosing{ false };
        winrt::event_token m_sizeChangedToken{};
        winrt::event_token m_layoutUpdatedToken{};
        double m_lastTitleBarWidth{ -1.0 };
        double m_lastTitleBarScale{ -1.0 };
        double m_lastTitleBarSidebarWidth{ -1.0 };

        // Resizable sidebar & list column splitter state
        HWND m_childBridgeHwnd{ nullptr };
        bool m_isResizingSidebar{ false };
        bool m_isEmptyingTrash{ false };

        bool m_overSplitter{ false };
        double m_splitterStartX{ 0.0 };
        double m_splitterStartWidth{ 216.0 };

        // List column widths & drag state
        double m_colModifiedW{ 152.0 };
        double m_colCreatedW{ 152.0 };
        double m_colSizeW{ 88.0 };
        double m_colKindW{ 116.0 };
        double m_colTagsW{ 120.0 };
        bool m_overListColSplitter{ false };
        bool m_isResizingListCol{ false };
        int m_resizingListColIndex{ -1 };
        double m_listColStartX{ 0.0 };
        double m_listColStartWidth{ 0.0 };

        // Settings change-detection snapshot
        bool m_lastShowHidden{ false };
        bool m_lastShowDotFiles{ false };
        bool m_lastShowExt{ true };
        bool m_lastKeepFoldersOnTop{ true };
        bool m_lastTintFolders{ false };
        bool m_searchExpanded{ false };
        uint64_t m_lastPointerPressTick{ 0 };
        winrt::Microsoft::UI::Xaml::Controls::ScrollViewer m_clickScrollLockView{ nullptr };
        double m_clickScrollLockOffset{ 0.0 };
        uint64_t m_clickScrollLockUntilTick{ 0 };
        bool m_restoringClickScrollLock{ false };

        // List view folder expansion state
        std::unordered_set<std::wstring> m_expandedListFolders;
        std::unordered_set<std::wstring> m_collapsingPaths;

        // Inline rename state
        winrt::Founder::FileItem m_renamingItem{ nullptr };
        bool m_renameUsingOverlay{ false };
        bool m_committingRename{ false };

        // Drag & drop + sidebar reorder state
        bool m_suppressSidebarNav{ false };
        winrt::Microsoft::UI::Xaml::Controls::Control m_hoveredSidebarDropContainer{ nullptr };
        winrt::Founder::FileItem m_currentDropTarget{ nullptr };
        bool m_draggingSidebarItem{ false };
        std::wstring m_draggingSidebarSection;
        std::wstring m_draggingFavoritePath;
        std::wstring m_draggingSidebarPath;
        std::vector<std::wstring> m_draggedPaths;
        int m_dragSourceFavIndex{ -1 };
        int m_dragTargetFavIndex{ -1 };
        int m_dragFavDropMode{ 0 };
        int m_favSpaceMode{ 0 };
        int m_favSpaceInsertIndex{ -1 };
        float m_favSpaceRowH{ 32.0f };
        bool m_favListExpandedForSpace{ false };
        winrt::Microsoft::UI::Xaml::FrameworkElement m_draggedFavoriteContainer{ nullptr };
        int m_hoveredLocationIndex{ -1 };
        int m_dragSourceTagIndex{ -1 };
        int m_dragTargetTagIndex{ -1 };
        winrt::Microsoft::UI::Xaml::FrameworkElement m_draggedTagContainer{ nullptr };
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_sidebarDragWatchdog{ nullptr };

        // Marquee selection state
        bool m_isMarqueeDragging{ false };
        uint32_t m_marqueePointerId{ 0 };
        winrt::Windows::Foundation::Point m_marqueeStart{};
        winrt::Windows::Foundation::Point m_marqueeStartContent{};
        winrt::Windows::Foundation::Point m_marqueeCurrentPos{};
        bool m_marqueeAdditive{ false };
        std::vector<winrt::Founder::FileItem> m_marqueeBaseSelection;
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_marqueeScrollTimer{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::ScrollViewer m_iconScrollViewer{ nullptr };

        // Go to Folder floating sheet state
        struct GoToSuggestion
        {
            std::wstring displayName;
            std::wstring fullPath;
            bool isDirectory{ true };
        };
        std::vector<GoToSuggestion> m_goToSuggestions;
        std::vector<std::wstring> m_recentGoToPaths;
    };
}

namespace winrt::Founder::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow> {};
}
