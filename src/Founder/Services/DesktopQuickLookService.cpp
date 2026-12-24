#include "pch.h"
#include "DesktopQuickLookService.h"
#include "WindowManager.h"
#include <exdisp.h>
#include <servprov.h>
#include <chrono>

namespace FounderCore
{
    namespace
    {
        DesktopQuickLookService* g_instance = nullptr;

        bool ClassNameIs(HWND hwnd, wchar_t const* name)
        {
            if (!hwnd) return false;
            wchar_t cls[64]{};
            GetClassNameW(hwnd, cls, 64);
            return _wcsicmp(cls, name) == 0;
        }

        bool AnyDesktopDefViewExists()
        {
            HWND progman = FindWindowW(L"Progman", nullptr);
            if (progman && FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr))
                return true;
            HWND worker = nullptr;
            while ((worker = FindWindowExW(nullptr, worker, L"WorkerW", nullptr)) != nullptr)
            {
                if (FindWindowExW(worker, nullptr, L"SHELLDLL_DefView", nullptr))
                    return true;
            }
            return false;
        }

        HWND FindDesktopHost()
        {
            HWND progman = FindWindowW(L"Progman", nullptr);
            if (progman && FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr))
                return progman;
            HWND worker = nullptr;
            while ((worker = FindWindowExW(nullptr, worker, L"WorkerW", nullptr)) != nullptr)
            {
                if (FindWindowExW(worker, nullptr, L"SHELLDLL_DefView", nullptr))
                    return worker;
            }
            return progman;
        }

        HWND FindDesktopListView()
        {
            HWND progman = FindWindowW(L"Progman", nullptr);
            HWND defView = progman ? FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr) : nullptr;
            if (!defView)
            {
                HWND worker = nullptr;
                while ((worker = FindWindowExW(nullptr, worker, L"WorkerW", nullptr)) != nullptr)
                {
                    defView = FindWindowExW(worker, nullptr, L"SHELLDLL_DefView", nullptr);
                    if (defView) break;
                }
            }
            if (!defView) return nullptr;
            HWND lv = FindWindowExW(defView, nullptr, L"SysListView32", L"FolderView");
            if (!lv) lv = FindWindowExW(defView, nullptr, L"SysListView32", nullptr);
            return lv;
        }

        bool ModifierHeld()
        {
            return (GetAsyncKeyState(VK_CONTROL) & 0x8000) ||
                   (GetAsyncKeyState(VK_MENU) & 0x8000) ||
                   (GetAsyncKeyState(VK_SHIFT) & 0x8000) ||
                   (GetAsyncKeyState(VK_LWIN) & 0x8000) ||
                   (GetAsyncKeyState(VK_RWIN) & 0x8000);
        }

        bool IsQuickLookForeground(HWND fg)
        {
            if (!fg) return false;
            auto const& wm = WindowManager::Instance();
            if (!wm.IsQuickLookOpenAtomic()) return false;
            HWND qlHwnd = wm.GetQuickLookHwnd();
            if (!qlHwnd) return false;
            if (fg == qlHwnd) return true;
            HWND root = GetAncestor(fg, GA_ROOT);
            return root == qlHwnd;
        }
    }

    DesktopQuickLookService& DesktopQuickLookService::Instance()
    {
        static DesktopQuickLookService inst;
        g_instance = &inst;
        return inst;
    }

    void DesktopQuickLookService::Start(winrt::Microsoft::UI::Dispatching::DispatcherQueue dq)
    {
        g_instance = this;
        if (dq) m_queue = dq;
        if (!m_queue) m_queue = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        if (m_hook) { m_running.store(true); return; }

        m_spaceDown = false;
        m_swallowSpace = false;
        m_escapeDown = false;
        m_swallowEscape = false;
        // Low-level hooks are called on the thread that installed them, so install on the UI thread.
        m_hook = SetWindowsHookExW(WH_KEYBOARD_LL, &DesktopQuickLookService::LowLevelKeyboardProc, GetModuleHandleW(nullptr), 0);
        m_running.store(m_hook != nullptr);
    }

    void DesktopQuickLookService::Stop()
    {
        StopSelectionWatch();
        if (m_hook)
        {
            UnhookWindowsHookEx(m_hook);
            m_hook = nullptr;
        }
        m_running.store(false);
        m_spaceDown = false;
        m_swallowSpace = false;
        m_escapeDown = false;
        m_swallowEscape = false;
    }

    void DesktopQuickLookService::OnQuickLookHidden()
    {
        StopSelectionWatch();
        RestoreDesktopForeground();
    }

    void DesktopQuickLookService::RestoreDesktopForeground()
    {
        if (!m_desktopModeActive) return;
        m_desktopModeActive = false;

        HWND desktop = m_savedDesktopHwnd;
        m_savedDesktopHwnd = nullptr;
        if (!desktop || !IsWindow(desktop) || !IsDesktopForeground(desktop))
            desktop = FindDesktopHost();
        if (!desktop || !IsWindow(desktop)) return;

        // Only take focus back to the Desktop when nobody else intentionally owns it:
        // foreground is null, Quick Look itself, or another window of this Founder process.
        HWND fg = GetForegroundWindow();
        if (fg && fg != desktop)
        {
            DWORD pid = 0;
            GetWindowThreadProcessId(fg, &pid);
            bool ours = (pid == GetCurrentProcessId());
            if (!ours && !IsDesktopForeground(fg)) return;
        }
        if (fg == desktop) return;

        DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
        DWORD thisThread = GetCurrentThreadId();
        bool attached = false;
        if (fgThread && fgThread != thisThread)
            attached = AttachThreadInput(thisThread, fgThread, TRUE) != FALSE;
        SetForegroundWindow(desktop);
        if (attached)
            AttachThreadInput(thisThread, fgThread, FALSE);
    }

    void DesktopQuickLookService::StartSelectionWatch()
    {
        if (!m_queue) return;
        if (!m_selectionTimer)
        {
            m_selectionTimer = m_queue.CreateTimer();
            m_selectionTimer.Interval(std::chrono::milliseconds(120));
            m_selectionTimer.IsRepeating(true);
            m_selectionTimer.Tick([this](auto&&, auto&&)
            {
                if (!m_running.load() || !m_desktopQuickLookActive || !WindowManager::Instance().IsQuickLookOpen())
                {
                    StopSelectionWatch();
                    return;
                }
                std::wstring cur = TryGetSelectedDesktopItemPath();
                if (!cur.empty() && _wcsicmp(cur.c_str(), m_lastDesktopPath.c_str()) != 0)
                {
                    m_lastDesktopPath = cur;
                    WindowManager::Instance().UpdateQuickLookIfOpen(cur);
                }
            });
        }
        m_selectionTimer.Start();
    }

    void DesktopQuickLookService::StopSelectionWatch()
    {
        m_desktopQuickLookActive = false;
        m_lastDesktopPath.clear();
        if (m_selectionTimer)
        {
            try { m_selectionTimer.Stop(); } catch (...) {}
        }
    }

    bool DesktopQuickLookService::IsDesktopForeground(HWND fg)
    {
        if (!fg) return false;
        HWND root = GetAncestor(fg, GA_ROOT);
        if (!root) root = fg;

        bool rootIsDesktopHost = ClassNameIs(root, L"Progman") || ClassNameIs(root, L"WorkerW");
        if (!rootIsDesktopHost) return false;

        if (FindWindowExW(root, nullptr, L"SHELLDLL_DefView", nullptr)) return true;
        // On some Windows 11 builds SHELLDLL_DefView lives under Progman or a WorkerW sibling.
        if (ClassNameIs(fg, L"SHELLDLL_DefView") || ClassNameIs(fg, L"SysListView32")) return true;
        return AnyDesktopDefViewExists();
    }

    bool DesktopQuickLookService::IsDesktopRenameActive(HWND fg)
    {
        GUITHREADINFO gti{ sizeof(GUITHREADINFO) };
        DWORD tid = GetWindowThreadProcessId(fg, nullptr);
        if (!GetGUIThreadInfo(tid, &gti) || !gti.hwndFocus) return false;
        // The desktop icon rename box is an Edit control.
        return ClassNameIs(gti.hwndFocus, L"Edit");
    }

    LRESULT CALLBACK DesktopQuickLookService::LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam)
    {
        auto* self = g_instance;
        if (nCode != HC_ACTION || !self || !self->m_running.load())
            return CallNextHookEx(nullptr, nCode, wParam, lParam);

        auto const* kb = reinterpret_cast<KBDLLHOOKSTRUCT const*>(lParam);
        if (!kb)
            return CallNextHookEx(nullptr, nCode, wParam, lParam);

        bool isUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        bool isDown = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);

        if (kb->vkCode == VK_ESCAPE)
        {
            if (isUp)
            {
                self->m_escapeDown = false;
                if (self->m_swallowEscape)
                {
                    self->m_swallowEscape = false;
                    return 1;
                }
                return CallNextHookEx(nullptr, nCode, wParam, lParam);
            }
            if (!isDown || (kb->flags & LLKHF_INJECTED))
                return CallNextHookEx(nullptr, nCode, wParam, lParam);
            if (self->m_escapeDown)
                return self->m_swallowEscape ? 1 : CallNextHookEx(nullptr, nCode, wParam, lParam);
            self->m_escapeDown = true;
            self->m_swallowEscape = false;

            if (!ModifierHeld() && IsQuickLookForeground(GetForegroundWindow()))
            {
                if (self->m_queue)
                    self->m_queue.TryEnqueue([self]() { self->OnQuickLookCloseKey(); });
                self->m_swallowEscape = true;
                return 1;
            }
            return CallNextHookEx(nullptr, nCode, wParam, lParam);
        }

        if (kb->vkCode != VK_SPACE)
            return CallNextHookEx(nullptr, nCode, wParam, lParam);

        if (isUp)
        {
            self->m_spaceDown = false;
            if (self->m_swallowSpace)
            {
                self->m_swallowSpace = false;
                return 1;
            }
            return CallNextHookEx(nullptr, nCode, wParam, lParam);
        }

        if (!isDown)
            return CallNextHookEx(nullptr, nCode, wParam, lParam);

        if (kb->flags & LLKHF_INJECTED)
            return CallNextHookEx(nullptr, nCode, wParam, lParam);

        if (self->m_spaceDown)
        {
            // Auto-repeat: keep swallowing repeats of a press we already handled.
            return self->m_swallowSpace ? 1 : CallNextHookEx(nullptr, nCode, wParam, lParam);
        }
        self->m_spaceDown = true;
        self->m_swallowSpace = false;

        if (ModifierHeld())
            return CallNextHookEx(nullptr, nCode, wParam, lParam);

        HWND fg = GetForegroundWindow();

        // If Quick Look itself is foreground, Space always closes it (even when a non-focusable preview is shown).
        if (IsQuickLookForeground(fg))
        {
            if (self->m_queue)
                self->m_queue.TryEnqueue([self]() { self->OnQuickLookCloseKey(); });
            self->m_swallowSpace = true;
            return 1;
        }

        if (!IsDesktopForeground(fg))
            return CallNextHookEx(nullptr, nCode, wParam, lParam);

        if (IsDesktopRenameActive(fg))
            return CallNextHookEx(nullptr, nCode, wParam, lParam);

        // Finder-style gating: with Quick Look closed and NO desktop icon selected,
        // Space is not ours. Pass it straight through (no swallow, no UI dispatch).
        // LVM_GETSELECTEDCOUNT is a plain Win32 message (no COM), answered in well under 1 ms.
        if (!WindowManager::Instance().IsQuickLookOpenAtomic())
        {
            HWND listView = FindDesktopListView();
            DWORD_PTR selCount = 0;
            bool known = listView && SendMessageTimeoutW(listView, LVM_GETSELECTEDCOUNT, 0, 0,
                SMTO_ABORTIFHUNG | SMTO_NORMAL, 20, &selCount) != 0;
            if (!known || selCount == 0)
                return CallNextHookEx(nullptr, nCode, wParam, lParam);
        }

        // Never do COM or heavy work here: hand off to the UI thread.
        if (self->m_queue)
        {
            self->m_queue.TryEnqueue([self]() { self->OnDesktopSpace(); });
        }

        // Swallow Space so the desktop does not scroll / beep / change selection.
        // When nothing is selected, OnDesktopSpace simply does nothing.
        self->m_swallowSpace = true;
        return 1;
    }

    void DesktopQuickLookService::OnQuickLookCloseKey()
    {
        if (!m_running.load()) return;
        StopSelectionWatch();
        WindowManager::Instance().CloseQuickLook();
    }

    void DesktopQuickLookService::OnDesktopSpace()
    {
        if (!m_running.load()) return;
        auto& wm = WindowManager::Instance();

        if (wm.IsQuickLookOpen())
        {
            // Quick Look lost focus back to the desktop: Space closes it, like in Finder.
            StopSelectionWatch();
            wm.CloseQuickLook();
            return;
        }

        std::wstring path = TryGetSelectedDesktopItemPath();
        if (path.empty()) return;

        m_lastDesktopPath = path;
        m_desktopQuickLookActive = true;
        {
            HWND fg = GetForegroundWindow();
            m_savedDesktopHwnd = (fg && IsDesktopForeground(fg)) ? GetAncestor(fg, GA_ROOT) : FindDesktopHost();
            if (!m_savedDesktopHwnd) m_savedDesktopHwnd = FindDesktopHost();
            m_desktopModeActive = true;
        }
        wm.ToggleQuickLook(path, nullptr, std::nullopt, true);
        wm.BringQuickLookToForeground();
        StartSelectionWatch();
    }

    std::wstring DesktopQuickLookService::TryGetSelectedDesktopItemPath()
    {
        std::wstring result;
        try
        {
            winrt::com_ptr<IShellWindows> shellWindows;
            if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(shellWindows.put()))) || !shellWindows)
                return result;

            VARIANT vtEmpty{};
            vtEmpty.vt = VT_EMPTY;
            long hwnd = 0;
            winrt::com_ptr<IDispatch> disp;
            if (FAILED(shellWindows->FindWindowSW(&vtEmpty, &vtEmpty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, disp.put())) || !disp)
                return result;

            winrt::com_ptr<IServiceProvider> sp;
            if (FAILED(disp->QueryInterface(IID_PPV_ARGS(sp.put()))) || !sp)
            {
                winrt::com_ptr<IWebBrowserApp> browserApp;
                if (SUCCEEDED(disp->QueryInterface(IID_PPV_ARGS(browserApp.put()))) && browserApp)
                    browserApp->QueryInterface(IID_PPV_ARGS(sp.put()));
            }
            if (!sp) return result;

            winrt::com_ptr<IShellBrowser> shellBrowser;
            if (FAILED(sp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(shellBrowser.put()))) || !shellBrowser)
                return result;

            winrt::com_ptr<IShellView> shellView;
            if (FAILED(shellBrowser->QueryActiveShellView(shellView.put())) || !shellView)
                return result;

            winrt::com_ptr<IFolderView> folderView;
            if (FAILED(shellView->QueryInterface(IID_PPV_ARGS(folderView.put()))) || !folderView)
                return result;

            winrt::com_ptr<IShellItemArray> items;
            if (FAILED(folderView->Items(SVGIO_SELECTION, IID_PPV_ARGS(items.put()))) || !items)
                return result;

            DWORD count = 0;
            if (FAILED(items->GetCount(&count)) || count < 1)
                return result;

            winrt::com_ptr<IShellItem> item;
            if (FAILED(items->GetItemAt(0, item.put())) || !item)
                return result;

            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path)
            {
                result = path;
                CoTaskMemFree(path);
                return result;
            }

            // Non-filesystem desktop items (This PC, Recycle Bin, ...): use the parsing name if it is a real path.
            path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &path)) && path)
            {
                std::wstring parsing = path;
                CoTaskMemFree(path);
                DWORD attrs = GetFileAttributesW(parsing.c_str());
                if (attrs != INVALID_FILE_ATTRIBUTES)
                    result = parsing;
            }
        }
        catch (...)
        {
            result.clear();
        }
        return result;
    }
}
