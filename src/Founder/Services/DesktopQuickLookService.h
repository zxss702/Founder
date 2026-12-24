#pragma once
#include <atomic>
#include <string>
#include <winrt/Microsoft.UI.Dispatching.h>

namespace FounderCore
{
    // Desktop Spacebar Quick Look: a lightweight WH_KEYBOARD_LL hook that reacts
    // when the Windows desktop (Progman / WorkerW + SHELLDLL_DefView) or Quick Look
    // itself is foreground, queries the desktop selection through IShellWindows
    // (SWC_DESKTOP) on the UI thread, opens/closes Quick Look centered on the
    // screen, and live-updates Quick Look while desktop selection changes.
    class DesktopQuickLookService
    {
    public:
        static DesktopQuickLookService& Instance();

        void Start(winrt::Microsoft::UI::Dispatching::DispatcherQueue dq);
        void Stop();
        bool IsRunning() const { return m_running.load(); }
        void OnQuickLookHidden();

    private:
        DesktopQuickLookService() = default;
        ~DesktopQuickLookService() { Stop(); }

        static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
        static bool IsDesktopForeground(HWND fg);
        static bool IsDesktopRenameActive(HWND fg);
        static std::wstring TryGetSelectedDesktopItemPath();

        void OnDesktopSpace();
        void OnQuickLookCloseKey();
        void StartSelectionWatch();
        void StopSelectionWatch();
        void RestoreDesktopForeground();

        HWND m_savedDesktopHwnd{ nullptr };
        bool m_desktopModeActive{ false };

        HHOOK m_hook{ nullptr };
        std::atomic<bool> m_running{ false };
        bool m_spaceDown{ false };
        bool m_swallowSpace{ false };
        bool m_escapeDown{ false };
        bool m_swallowEscape{ false };
        bool m_desktopQuickLookActive{ false };
        std::wstring m_lastDesktopPath;
        winrt::Microsoft::UI::Dispatching::DispatcherQueue m_queue{ nullptr };
        winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer m_selectionTimer{ nullptr };
    };
}
