#include "pch.h"
#include "QuickLookWin32.h"
#include "I18n.h"
#include "FileSystemService.h"
#include "FluentMotion.h"
#include <windowsx.h>
#include <fstream>
#include <cmath>
#include <algorithm>

namespace FounderCore
{
    namespace
    {
        constexpr wchar_t const* kQuickLookClassName = L"FounderQuickLookWin32Class";
        constexpr UINT_PTR kAnimTimerId = 1;
        constexpr UINT WM_QL_STATS_READY = WM_APP + 42;
        constexpr float kTitleBarHeightDip = 44.0f;
        constexpr float kCaptionBtnW = 46.0f;
        constexpr float kCaptionBtnH = 32.0f;

        // DWM attributes (Windows 11 22H2+ Mica & Rounded Corners)
        constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
        constexpr DWORD kDwmwaWindowCornerPreference = 33;
        constexpr DWORD kDwmwaSystemBackdropType = 38;
        constexpr DWORD kDwmwcpRound = 2;
        constexpr DWORD kDwmsbtMainWindow = 2; // Mica

        bool IsImageExt(std::wstring const& ext)
        {
            return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".webp" ||
                   ext == L".gif" || ext == L".bmp" || ext == L".ico" || ext == L".tif" || ext == L".tiff";
        }

        bool IsVideoExt(std::wstring const& ext)
        {
            return ext == L".mp4" || ext == L".mov" || ext == L".mkv" || ext == L".avi" ||
                   ext == L".webm" || ext == L".wmv" || ext == L".m4v";
        }

        bool IsTextFile(std::wstring const& ext, std::wstring const& fileName)
        {
            if (ext == L".txt" || ext == L".md" || ext == L".markdown" || ext == L".json" ||
                ext == L".xml" || ext == L".xaml" || ext == L".idl" || ext == L".cpp" ||
                ext == L".cc" || ext == L".cxx" || ext == L".c" || ext == L".h" ||
                ext == L".hpp" || ext == L".hh" || ext == L".cs" || ext == L".swift" ||
                ext == L".js" || ext == L".mjs" || ext == L".cjs" || ext == L".ts" ||
                ext == L".tsx" || ext == L".jsx" || ext == L".py" || ext == L".rs" ||
                ext == L".go" || ext == L".java" || ext == L".kt" || ext == L".kts" ||
                ext == L".rb" || ext == L".php" || ext == L".m" || ext == L".mm" ||
                ext == L".dart" || ext == L".lua" || ext == L".r" || ext == L".zig" ||
                ext == L".vue" || ext == L".svelte" || ext == L".astro" ||
                ext == L".ps1" || ext == L".psm1" || ext == L".bat" || ext == L".cmd" ||
                ext == L".sh" || ext == L".zsh" || ext == L".bash" ||
                ext == L".ini" || ext == L".cfg" || ext == L".conf" || ext == L".toml" ||
                ext == L".yaml" || ext == L".yml" || ext == L".log" || ext == L".csv" ||
                ext == L".css" || ext == L".scss" || ext == L".less" ||
                ext == L".html" || ext == L".htm" || ext == L".svg" ||
                ext == L".sln" || ext == L".vcxproj" || ext == L".filters" ||
                ext == L".props" || ext == L".targets" || ext == L".manifest" ||
                ext == L".rc" || ext == L".def" || ext == L".cmake" || ext == L".gradle" ||
                ext == L".gitignore" || ext == L".gitattributes" || ext == L".editorconfig" ||
                ext == L".env" || ext == L".sql" || ext == L".plist" || ext == L".pbxproj")
            {
                return true;
            }

            std::wstring lower = fileName;
            std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
            return lower == L"license" || lower == L"readme" || lower == L"makefile" ||
                   lower == L"dockerfile" || lower == L"gemfile" || lower == L"podfile" ||
                   lower == L"cmakelists.txt" || lower == L"package.swift" ||
                   lower == L".gitignore" || lower == L".gitattributes" || lower == L".env";
        }

        bool IsShellPreviewExt(std::wstring const& ext)
        {
            return ext == L".pdf" || ext == L".docx" || ext == L".xlsx" || ext == L".pptx";
        }

        std::wstring ReadTextFilePreview(std::wstring const& path, size_t maxBytes = 192 * 1024)
        {
            std::ifstream f(path, std::ios::binary);
            if (!f.is_open()) return L"";
            std::string raw(maxBytes, '\0');
            f.read(raw.data(), static_cast<std::streamsize>(maxBytes));
            std::streamsize got = f.gcount();
            raw.resize(static_cast<size_t>(std::max<std::streamsize>(0, got)));
            if (raw.empty()) return I18n::Tr(L"(空文件)", L"(Empty file)");

            // UTF-16 LE BOM
            if (raw.size() >= 2 && static_cast<uint8_t>(raw[0]) == 0xFF && static_cast<uint8_t>(raw[1]) == 0xFE)
            {
                size_t wchars = (raw.size() - 2) / 2;
                std::wstring out(wchars, L'\0');
                memcpy(out.data(), raw.data() + 2, wchars * 2);
                return out;
            }

            // Strip UTF-8 BOM
            if (raw.size() >= 3 && static_cast<uint8_t>(raw[0]) == 0xEF &&
                static_cast<uint8_t>(raw[1]) == 0xBB && static_cast<uint8_t>(raw[2]) == 0xBF)
            {
                raw.erase(0, 3);
            }

            int needed = MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
            if (needed <= 0)
            {
                needed = MultiByteToWideChar(CP_ACP, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
                if (needed <= 0) return L"";
                std::wstring out(needed, L'\0');
                MultiByteToWideChar(CP_ACP, 0, raw.data(), static_cast<int>(raw.size()), out.data(), needed);
                return out;
            }
            std::wstring out(needed, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), out.data(), needed);
            return out;
        }

        bool PointInRect(D2D1_RECT_F const& r, float x, float y)
        {
            return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
        }

        D2D1_COLOR_F Argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
        {
            return D2D1::ColorF(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
        }

        RECT LerpRect(RECT const& a, RECT const& b, double t)
        {
            auto lerp = [t](LONG v0, LONG v1) -> LONG {
                return static_cast<LONG>(std::lround(v0 + (v1 - v0) * t));
            };
            RECT r{
                lerp(a.left, b.left),
                lerp(a.top, b.top),
                lerp(a.right, b.right),
                lerp(a.bottom, b.bottom)
            };
            if (r.right - r.left < 48) r.right = r.left + 48;
            if (r.bottom - r.top < 48) r.bottom = r.top + 48;
            return r;
        }
    }

    QuickLookWin32::QuickLookWin32()
    {
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_d2dFactory.put());
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(m_dwriteFactory.put()));
    }

    QuickLookWin32::~QuickLookWin32()
    {
        DestroyImmediate();
    }

    bool QuickLookWin32::ReadSystemDarkMode() const
    {
        DWORD val = 1;
        DWORD sz = sizeof(val);
        if (RegGetValueW(
                HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                L"AppsUseLightTheme",
                RRF_RT_REG_DWORD,
                nullptr,
                &val,
                &sz) == ERROR_SUCCESS)
        {
            return val == 0;
        }
        return false;
    }

    void QuickLookWin32::ApplyDwmFluentChrome()
    {
        if (!m_hwnd) return;
        m_isDark = ReadSystemDarkMode();

        BOOL dark = m_isDark ? TRUE : FALSE;
        DwmSetWindowAttribute(m_hwnd, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));

        DWORD corner = kDwmwcpRound;
        DwmSetWindowAttribute(m_hwnd, kDwmwaWindowCornerPreference, &corner, sizeof(corner));

        DWORD backdrop = kDwmsbtMainWindow;
        DwmSetWindowAttribute(m_hwnd, kDwmwaSystemBackdropType, &backdrop, sizeof(backdrop));

        MARGINS margins{ -1, -1, -1, -1 };
        DwmExtendFrameIntoClientArea(m_hwnd, &margins);
    }

    void QuickLookWin32::SetLayeredMode(bool enabled, BYTE alpha)
    {
        if (!m_hwnd) return;
        LONG_PTR ex = GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE);
        if (enabled)
        {
            if (!(ex & WS_EX_LAYERED))
                SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
            SetLayeredWindowAttributes(m_hwnd, 0, alpha, LWA_ALPHA);
            m_isLayered = true;
        }
        else
        {
            if (ex & WS_EX_LAYERED)
            {
                SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
                SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }
            m_isLayered = false;
        }
    }

    RECT QuickLookWin32::ComputeCenteredTargetRect(int targetWDip, int targetHDip, POINT anchorPt) const
    {
        HMONITOR hMon = MonitorFromPoint(anchorPt, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(hMon, &mi);
        int dpi = static_cast<int>(m_dpi > 0 ? m_dpi : 96);
        int wPx = MulDiv(targetWDip, dpi, 96);
        int hPx = MulDiv(targetHDip, dpi, 96);
        int maxW = std::max(320, static_cast<int>(mi.rcWork.right - mi.rcWork.left) - 48);
        int maxH = std::max(240, static_cast<int>(mi.rcWork.bottom - mi.rcWork.top) - 48);
        wPx = std::min(wPx, maxW);
        hPx = std::min(hPx, maxH);
        int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - wPx) / 2;
        int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - hPx) / 2;
        return RECT{ x, y, x + wPx, y + hPx };
    }

    bool QuickLookWin32::EnsureWindowCreated(int x, int y, int widthPx, int heightPx)
    {
        if (m_hwnd && IsWindow(m_hwnd)) return true;

        HINSTANCE hInst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = &QuickLookWin32::WndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(101));
        wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(101));
        wc.lpszClassName = kQuickLookClassName;
        RegisterClassExW(&wc);

        m_hwnd = CreateWindowExW(
            WS_EX_APPWINDOW,
            kQuickLookClassName,
            L"Quick Look",
            WS_POPUP | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            x, y, widthPx, heightPx,
            nullptr, nullptr, hInst, this);

        if (!m_hwnd) return false;

        m_dpi = GetDpiForWindow(m_hwnd);
        ApplyDwmFluentChrome();

        // Child HWND for native COM IPreviewHandler (PDF/Office)
        m_previewHostHwnd = CreateWindowExW(
            0, L"Static", L"",
            WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            0, 0, 100, 100,
            m_hwnd, nullptr, hInst, nullptr);

        return true;
    }

    void QuickLookWin32::CancelFolderStats()
    {
        if (m_statsCancel)
        {
            m_statsCancel->store(true);
            m_statsCancel.reset();
        }
    }

    void QuickLookWin32::LoadContent(std::wstring const& filePath, bool computeTargetRect)
    {
        CancelFolderStats();
        m_previewHost.Detach();
        if (m_previewHostHwnd) ShowWindow(m_previewHostHwnd, SW_HIDE);

        m_filePath = filePath;
        m_textContent.clear();
        m_textScrollY = 0.0f;
        m_textMaxScrollY = 0.0f;
        m_decodedVisual.reset();
        m_contentBitmap = nullptr;

        std::filesystem::path p(filePath);
        m_displayName = p.filename().wstring();
        if (m_displayName.empty()) m_displayName = filePath;

        std::error_code ec;
        m_isDirectory = std::filesystem::is_directory(p, ec);

        auto info = FileSystemService::GetDetailedInfo(filePath);
        m_metaKind = info.kind;
        m_metaSize = info.sizeText;
        m_metaModified = info.modifiedText;
        m_metaCreated = info.createdText;

        if (m_isDirectory)
        {
            m_openWithLabel.clear(); // Folders have NO "通过 ... 打开" or Share button
            m_mode = ContentMode::Folder;
            m_decodedVisual = ThumbnailCache::DecodeShellThumbnail(filePath, 256, true, 0);
            {
                std::lock_guard<std::mutex> lock(m_statsMutex);
                m_folderStatsLine = I18n::Tr(L"正在计算大小...", L"Calculating size...");
            }

            auto cancel = std::make_shared<std::atomic<bool>>(false);
            m_statsCancel = cancel;
            HWND targetHwnd = m_hwnd;
            std::wstring pathCopy = filePath;
            std::thread([this, cancel, targetHwnd, pathCopy]()
            {
                uint64_t bytes = 0, count = 0;
                FileSystemService::ComputeFolderStats(pathCopy, *cancel, bytes, count);
                if (cancel->load()) return;
                std::wstring summary = I18n::FormatItemsCount(static_cast<int>(count)) + L"  |  " + FileSystemService::FormatSize(bytes);
                {
                    std::lock_guard<std::mutex> lock(m_statsMutex);
                    m_folderStatsLine = std::move(summary);
                }
                if (targetHwnd && IsWindow(targetHwnd))
                    PostMessageW(targetHwnd, WM_QL_STATS_READY, 0, 0);
            }).detach();
        }
        else
        {
            m_openWithLabel = info.defaultAppName.empty()
                ? L"打开"
                : (L"通过 " + info.defaultAppName + L" 打开");

            std::wstring ext = p.extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);

            if (IsImageExt(ext))
            {
                m_mode = ContentMode::Image;
                m_decodedVisual = ThumbnailCache::DecodeShellThumbnail(filePath, 1280, false, 0);
            }
            else if (IsVideoExt(ext))
            {
                m_mode = ContentMode::Video;
                m_decodedVisual = ThumbnailCache::DecodeShellThumbnail(filePath, 1024, false, 0);
            }
            else if (IsTextFile(ext, m_displayName))
            {
                m_mode = ContentMode::Text;
                m_textContent = ReadTextFilePreview(filePath);
            }
            else if (IsShellPreviewExt(ext) && m_previewHostHwnd)
            {
                RECT rc{};
                GetClientRect(m_hwnd, &rc);
                int tbPx = MulDiv(static_cast<int>(kTitleBarHeightDip), static_cast<int>(m_dpi), 96);
                RECT prc{ 0, 0, std::max<LONG>(100, rc.right), std::max<LONG>(100, rc.bottom - tbPx) };
                if (m_previewHost.TryAttachShellPreviewHandler(m_previewHostHwnd, prc, filePath))
                {
                    m_mode = ContentMode::ShellPreview;
                    LayoutPreviewChild();
                    if (!m_animating) ShowWindow(m_previewHostHwnd, SW_SHOW);
                }
                else
                {
                    m_mode = ContentMode::GenericFile;
                    m_decodedVisual = ThumbnailCache::DecodeShellThumbnail(filePath, 256, false, 0);
                }
            }
            else
            {
                m_mode = ContentMode::GenericFile;
                m_decodedVisual = ThumbnailCache::DecodeShellThumbnail(filePath, 256, false, 0);
            }
        }

        if (computeTargetRect && m_hwnd && !m_isMaximized)
        {
            int targetWDip = 740;
            int targetHDip = 540;
            if (m_mode == ContentMode::Folder)
            {
                targetWDip = 520;
                targetHDip = 300;
            }
            else if (m_mode == ContentMode::GenericFile)
            {
                targetWDip = 520;
                targetHDip = 310;
            }
            else if ((m_mode == ContentMode::Image || m_mode == ContentMode::Video) &&
                     m_decodedVisual && m_decodedVisual->width > 0 && m_decodedVisual->height > 0)
            {
                double aspect = static_cast<double>(m_decodedVisual->width) / static_cast<double>(m_decodedVisual->height);
                int maxW = 920, maxH = 640;
                int contentW = std::clamp(m_decodedVisual->width, 460, maxW);
                int contentH = static_cast<int>(std::round(contentW / aspect));
                if (contentH > maxH)
                {
                    contentH = maxH;
                    contentW = static_cast<int>(std::round(contentH * aspect));
                }
                int extraH = (m_mode == ContentMode::Video) ? 56 : 32;
                targetWDip = std::clamp(contentW + 32, 480, maxW + 32);
                targetHDip = std::clamp(contentH + static_cast<int>(kTitleBarHeightDip) + extraH, 340, maxH + static_cast<int>(kTitleBarHeightDip) + extraH);
            }
            else if (m_mode == ContentMode::Text || m_mode == ContentMode::ShellPreview)
            {
                targetWDip = 780;
                targetHDip = 580;
            }

            POINT anchor{};
            if (m_hasOriginRect)
            {
                anchor.x = (m_originRect.left + m_originRect.right) / 2;
                anchor.y = (m_originRect.top + m_originRect.bottom) / 2;
            }
            else
            {
                GetCursorPos(&anchor);
            }
            m_targetRect = ComputeCenteredTargetRect(targetWDip, targetHDip, anchor);
        }

        if (m_hwnd)
        {
            SetWindowTextW(m_hwnd, m_displayName.c_str());
            RebuildContentBitmap();
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    }

    void QuickLookWin32::ShowForPath(
        std::wstring const& filePath,
        std::function<void(int)> onStepCallback,
        std::function<void()> onClosedCallback,
        std::optional<RECT> originRect)
    {
        m_onStep = std::move(onStepCallback);
        m_onClosed = std::move(onClosedCallback);

        if (originRect.has_value() &&
            (originRect->right - originRect->left) >= 16 &&
            (originRect->bottom - originRect->top) >= 16)
        {
            m_hasOriginRect = true;
            m_originRect = *originRect;
        }
        else
        {
            m_hasOriginRect = false;
            m_originRect = RECT{};
        }

        bool wasOpen = IsOpen();
        if (!EnsureWindowCreated(0, 0, 520, 320)) return;

        // Pre-decode content & compute target rect BEFORE showing window!
        LoadContent(filePath, !wasOpen);

        if (!wasOpen)
        {
            if (!m_hasOriginRect)
            {
                int cx = (m_targetRect.left + m_targetRect.right) / 2;
                int cy = (m_targetRect.top + m_targetRect.bottom) / 2;
                m_originRect = RECT{ cx - 48, cy - 48, cx + 48, cy + 48 };
            }

            if (FluentMotion::AreAnimationsEnabled())
            {
                m_animStartRect = m_originRect;
                m_animEndRect = m_targetRect;
                m_animating = true;
                m_animOpening = true;
                m_animDurationMs = 180.0;
                m_animStartTick = GetTickCount64();

                SetLayeredMode(true, 52);
                SetWindowPos(m_hwnd, nullptr,
                    m_animStartRect.left, m_animStartRect.top,
                    std::max<LONG>(48, m_animStartRect.right - m_animStartRect.left),
                    std::max<LONG>(48, m_animStartRect.bottom - m_animStartRect.top),
                    SWP_NOZORDER | SWP_NOACTIVATE);
                ShowWindow(m_hwnd, SW_SHOW);
                UpdateWindow(m_hwnd);
                SetForegroundWindow(m_hwnd);
                SetTimer(m_hwnd, kAnimTimerId, 10, nullptr);
            }
            else
            {
                SetLayeredMode(false);
                SetWindowPos(m_hwnd, nullptr,
                    m_targetRect.left, m_targetRect.top,
                    m_targetRect.right - m_targetRect.left,
                    m_targetRect.bottom - m_targetRect.top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
                LayoutPreviewChild();
                if (m_mode == ContentMode::ShellPreview && m_previewHostHwnd)
                    ShowWindow(m_previewHostHwnd, SW_SHOW);
                ShowWindow(m_hwnd, SW_SHOW);
                UpdateWindow(m_hwnd);
                SetForegroundWindow(m_hwnd);
            }
        }
        else
        {
            SetForegroundWindow(m_hwnd);
        }
    }

    void QuickLookWin32::UpdatePath(std::wstring const& filePath)
    {
        if (!IsOpen()) return;
        LoadContent(filePath, false);
    }

    void QuickLookWin32::StartAnimation(bool opening)
    {
        if (!m_hwnd) return;
        m_animating = true;
        m_animOpening = opening;
        m_animDurationMs = opening ? 180.0 : 140.0;
        m_animStartTick = GetTickCount64();
        if (!opening)
        {
            if (m_previewHostHwnd) ShowWindow(m_previewHostHwnd, SW_HIDE);
            GetWindowRect(m_hwnd, &m_animStartRect);
            if (!m_hasOriginRect)
            {
                int cx = (m_animStartRect.left + m_animStartRect.right) / 2;
                int cy = (m_animStartRect.top + m_animStartRect.bottom) / 2;
                m_originRect = RECT{ cx - 48, cy - 48, cx + 48, cy + 48 };
            }
            m_animEndRect = m_originRect;
            SetLayeredMode(true, 255);
        }
        SetTimer(m_hwnd, kAnimTimerId, 10, nullptr);
    }

    void QuickLookWin32::StepAnimation()
    {
        if (!m_animating || !m_hwnd) return;
        double elapsed = static_cast<double>(GetTickCount64() - m_animStartTick);
        double t = std::clamp(elapsed / m_animDurationMs, 0.0, 1.0);

        if (m_animOpening)
        {
            // Smooth cubic ease-out: 1 - (1 - t)^3
            double eased = 1.0 - std::pow(1.0 - t, 3.0);
            RECT cur = LerpRect(m_animStartRect, m_animEndRect, eased);
            BYTE alpha = static_cast<BYTE>(std::clamp(std::lround(52.0 + eased * 203.0), 52L, 255L));
            SetLayeredWindowAttributes(m_hwnd, 0, alpha, LWA_ALPHA);
            SetWindowPos(m_hwnd, nullptr,
                cur.left, cur.top, cur.right - cur.left, cur.bottom - cur.top,
                SWP_NOZORDER | SWP_NOACTIVATE);

            if (t >= 1.0)
            {
                m_animating = false;
                KillTimer(m_hwnd, kAnimTimerId);
                // Strip WS_EX_LAYERED so native Windows 11 DWM Mica renders at full fidelity!
                SetLayeredMode(false);
                SetWindowPos(m_hwnd, nullptr,
                    m_targetRect.left, m_targetRect.top,
                    m_targetRect.right - m_targetRect.left,
                    m_targetRect.bottom - m_targetRect.top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
                LayoutPreviewChild();
                if (m_mode == ContentMode::ShellPreview && m_previewHostHwnd)
                    ShowWindow(m_previewHostHwnd, SW_SHOW);
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
        }
        else
        {
            // Smooth quadratic/cubic ease-in back to icon rect
            double eased = t * t * (2.0 - t);
            RECT cur = LerpRect(m_animStartRect, m_animEndRect, eased);
            BYTE alpha = static_cast<BYTE>(std::clamp(std::lround((1.0 - eased) * 255.0), 0L, 255L));
            SetLayeredWindowAttributes(m_hwnd, 0, alpha, LWA_ALPHA);
            SetWindowPos(m_hwnd, nullptr,
                cur.left, cur.top, cur.right - cur.left, cur.bottom - cur.top,
                SWP_NOZORDER | SWP_NOACTIVATE);

            if (t >= 1.0)
            {
                m_animating = false;
                KillTimer(m_hwnd, kAnimTimerId);
                DestroyImmediate();
            }
        }
    }

    void QuickLookWin32::CloseWithAnimation()
    {
        if (!IsOpen()) return;
        if (m_animating && !m_animOpening) return;
        if (FluentMotion::AreAnimationsEnabled())
            StartAnimation(false);
        else
            DestroyImmediate();
    }

    void QuickLookWin32::DestroyImmediate()
    {
        CancelFolderStats();
        m_previewHost.Detach();
        auto closedCb = std::move(m_onClosed);
        if (m_hwnd && IsWindow(m_hwnd))
        {
            KillTimer(m_hwnd, kAnimTimerId);
            DiscardD2DResources();
            HWND h = m_hwnd;
            m_hwnd = nullptr;
            m_previewHostHwnd = nullptr;
            DestroyWindow(h);
        }
        if (closedCb) closedCb();
    }

    void QuickLookWin32::EnsureD2DResources()
    {
        if (!m_hwnd || !m_d2dFactory || !m_dwriteFactory) return;
        if (!m_dcRt)
        {
            D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                static_cast<float>(m_dpi),
                static_cast<float>(m_dpi),
                D2D1_RENDER_TARGET_USAGE_NONE,
                D2D1_FEATURE_LEVEL_DEFAULT);

            m_d2dFactory->CreateDCRenderTarget(&props, m_dcRt.put());
            if (m_dcRt)
            {
                m_dcRt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                RebuildContentBitmap();
            }
        }

        if (!m_tfTitle)
        {
            auto makeTf = [&](wchar_t const* family, DWRITE_FONT_WEIGHT weight, float sizeDip, winrt::com_ptr<IDWriteTextFormat>& out)
            {
                m_dwriteFactory->CreateTextFormat(
                    family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                    sizeDip, L"zh-CN", out.put());
            };

            makeTf(L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.5f, m_tfTitle);
            if (m_tfTitle)
            {
                m_tfTitle->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                m_tfTitle->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                winrt::com_ptr<IDWriteInlineObject> ellipsis;
                if (SUCCEEDED(m_dwriteFactory->CreateEllipsisTrimmingSign(m_tfTitle.get(), ellipsis.put())) && ellipsis)
                {
                    DWRITE_TRIMMING trimming{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                    m_tfTitle->SetTrimming(&trimming, ellipsis.get());
                }
            }

            makeTf(L"Segoe UI Variable Text", DWRITE_FONT_WEIGHT_NORMAL, 12.0f, m_tfButton);
            if (m_tfButton)
            {
                m_tfButton->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                m_tfButton->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                m_tfButton->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            }

            makeTf(L"Segoe Fluent Icons", DWRITE_FONT_WEIGHT_NORMAL, 13.5f, m_tfGlyph);
            if (m_tfGlyph)
            {
                m_tfGlyph->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                m_tfGlyph->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }

            makeTf(L"Segoe Fluent Icons", DWRITE_FONT_WEIGHT_NORMAL, 10.0f, m_tfCaptionGlyph);
            if (m_tfCaptionGlyph)
            {
                m_tfCaptionGlyph->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                m_tfCaptionGlyph->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }

            makeTf(L"Segoe UI Variable Display", DWRITE_FONT_WEIGHT_SEMI_BOLD, 20.0f, m_tfHeading);
            if (m_tfHeading)
            {
                m_tfHeading->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            }

            makeTf(L"Segoe UI Variable Text", DWRITE_FONT_WEIGHT_NORMAL, 13.0f, m_tfMeta);
            if (m_tfMeta)
            {
                m_tfMeta->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            }

            makeTf(L"Cascadia Mono", DWRITE_FONT_WEIGHT_NORMAL, 12.5f, m_tfMono);
            if (m_tfMono)
            {
                m_tfMono->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            }
        }
    }

    void QuickLookWin32::EnsureBackBuffer(int widthPx, int heightPx)
    {
        if (widthPx <= 0 || heightPx <= 0) return;
        if (m_memDc && m_dibBmp && m_dibW == widthPx && m_dibH == heightPx) return;

        if (m_memDc)
        {
            if (m_oldBmp) SelectObject(m_memDc, m_oldBmp);
            if (m_dibBmp) DeleteObject(m_dibBmp);
            DeleteDC(m_memDc);
            m_memDc = nullptr;
            m_dibBmp = nullptr;
            m_oldBmp = nullptr;
        }

        HDC screenDc = GetDC(nullptr);
        m_memDc = CreateCompatibleDC(screenDc);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = widthPx;
        bmi.bmiHeader.biHeight = -heightPx;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        m_dibBmp = CreateDIBSection(m_memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (m_dibBmp)
        {
            m_oldBmp = SelectObject(m_memDc, m_dibBmp);
            m_dibW = widthPx;
            m_dibH = heightPx;
        }
        ReleaseDC(nullptr, screenDc);
    }

    void QuickLookWin32::DiscardD2DResources()
    {
        m_contentBitmap = nullptr;
        m_dcRt = nullptr;
        if (m_memDc)
        {
            if (m_oldBmp) SelectObject(m_memDc, m_oldBmp);
            if (m_dibBmp) DeleteObject(m_dibBmp);
            DeleteDC(m_memDc);
            m_memDc = nullptr;
            m_dibBmp = nullptr;
            m_oldBmp = nullptr;
            m_dibW = 0;
            m_dibH = 0;
        }
    }

    void QuickLookWin32::RebuildContentBitmap()
    {
        m_contentBitmap = nullptr;
        if (!m_dcRt || !m_decodedVisual || m_decodedVisual->width <= 0 || m_decodedVisual->height <= 0 || m_decodedVisual->bgraPixels.empty())
            return;

        D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        m_dcRt->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(m_decodedVisual->width), static_cast<UINT32>(m_decodedVisual->height)),
            m_decodedVisual->bgraPixels.data(),
            static_cast<UINT32>(m_decodedVisual->width * 4),
            &bp,
            m_contentBitmap.put());
    }

    void QuickLookWin32::UpdateButtonRects(float widthDip, float)
    {
        // Standard Windows 11 46x32 DIP caption buttons flush to top-right (Maximize/Restore + Close, NO Minimize)
        m_rcClose = D2D1::RectF(widthDip - kCaptionBtnW, 0.0f, widthDip, kCaptionBtnH);
        m_rcMaxRestore = D2D1::RectF(widthDip - kCaptionBtnW * 2.0f, 0.0f, widthDip - kCaptionBtnW, kCaptionBtnH);

        if (m_mode == ContentMode::Folder)
        {
            m_rcShare = D2D1::RectF(0, 0, 0, 0);
            m_rcOpenWith = D2D1::RectF(0, 0, 0, 0);
            return;
        }

        float y0 = 7.0f;
        float y1 = 35.0f;
        float right = m_rcMaxRestore.left - 8.0f;

        // Share button to the right of "通过 <App> 打开"
        m_rcShare = D2D1::RectF(right - 32.0f, y0, right, y1);
        right = m_rcShare.left - 6.0f;

        if (!m_openWithLabel.empty() && m_dwriteFactory && m_tfButton)
        {
            winrt::com_ptr<IDWriteTextLayout> tl;
            float pillW = 92.0f;
            if (SUCCEEDED(m_dwriteFactory->CreateTextLayout(
                    m_openWithLabel.c_str(), static_cast<UINT32>(m_openWithLabel.size()),
                    m_tfButton.get(), 240.0f, 28.0f, tl.put())) && tl)
            {
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(tl->GetMetrics(&tm)))
                    pillW = std::clamp(tm.widthIncludingTrailingWhitespace + 22.0f, 64.0f, 220.0f);
            }
            m_rcOpenWith = D2D1::RectF(right - pillW, y0, right, y1);
        }
        else
        {
            m_rcOpenWith = D2D1::RectF(0, 0, 0, 0);
        }
    }

    QuickLookWin32::HitButton QuickLookWin32::HitTestButton(float xDip, float yDip) const
    {
        if (PointInRect(m_rcClose, xDip, yDip)) return HitButton::Close;
        if (PointInRect(m_rcMaxRestore, xDip, yDip)) return HitButton::MaxRestore;
        if (m_rcShare.right > m_rcShare.left && PointInRect(m_rcShare, xDip, yDip)) return HitButton::Share;
        if (m_rcOpenWith.right > m_rcOpenWith.left && PointInRect(m_rcOpenWith, xDip, yDip)) return HitButton::OpenWith;
        return HitButton::None;
    }

    void QuickLookWin32::LayoutPreviewChild()
    {
        if (!m_hwnd || !m_previewHostHwnd) return;
        RECT rc{};
        GetClientRect(m_hwnd, &rc);
        int tbPx = MulDiv(static_cast<int>(kTitleBarHeightDip), static_cast<int>(m_dpi), 96);
        int w = std::max<int>(1, rc.right - rc.left);
        int h = std::max<int>(1, rc.bottom - rc.top - tbPx);
        MoveWindow(m_previewHostHwnd, 0, tbPx, w, h, TRUE);
        if (m_previewHost.IsAttached())
        {
            RECT localRc{ 0, 0, w, h };
            m_previewHost.Resize(localRc);
        }
    }

    void QuickLookWin32::Paint(HDC paintDc)
    {
        RECT clientRc{};
        GetClientRect(m_hwnd, &clientRc);
        int clientW = std::max<int>(1, clientRc.right - clientRc.left);
        int clientH = std::max<int>(1, clientRc.bottom - clientRc.top);

        EnsureD2DResources();
        EnsureBackBuffer(clientW, clientH);
        if (!m_dcRt || !m_memDc || !m_dibBmp) return;

        if (FAILED(m_dcRt->BindDC(m_memDc, &clientRc))) return;
        m_dcRt->SetDpi(static_cast<float>(m_dpi), static_cast<float>(m_dpi));

        float scale = static_cast<float>(m_dpi) / 96.0f;
        float w = static_cast<float>(clientW) / scale;
        float h = static_cast<float>(clientH) / scale;
        UpdateButtonRects(w, h);

        // WinUI 3 Fluent light / dark foregrounds over TRUE transparent DWM Mica
        D2D1_COLOR_F fgPrimary = m_isDark ? Argb(255, 255, 255, 255) : Argb(255, 26, 26, 26);
        D2D1_COLOR_F fgSecond  = m_isDark ? Argb(255, 178, 178, 178) : Argb(255, 96, 96, 96);
        D2D1_COLOR_F hoverBg   = m_isDark ? Argb(22, 255, 255, 255) : Argb(14, 0, 0, 0);
        D2D1_COLOR_F pressBg   = m_isDark ? Argb(36, 255, 255, 255) : Argb(24, 0, 0, 0);
        D2D1_COLOR_F pillBg    = m_isDark ? Argb(180, 56, 56, 56) : Argb(210, 255, 255, 255);
        D2D1_COLOR_F pillBorder = m_isDark ? Argb(34, 255, 255, 255) : Argb(24, 0, 0, 0);

        winrt::com_ptr<ID2D1SolidColorBrush> brPrimary, brSecond, brHover, brPress, brPill, brPillBorder, brRed, brRedPress, brWhite, brBadgeBg;
        m_dcRt->CreateSolidColorBrush(fgPrimary, brPrimary.put());
        m_dcRt->CreateSolidColorBrush(fgSecond, brSecond.put());
        m_dcRt->CreateSolidColorBrush(hoverBg, brHover.put());
        m_dcRt->CreateSolidColorBrush(pressBg, brPress.put());
        m_dcRt->CreateSolidColorBrush(pillBg, brPill.put());
        m_dcRt->CreateSolidColorBrush(pillBorder, brPillBorder.put());
        m_dcRt->CreateSolidColorBrush(Argb(255, 196, 43, 28), brRed.put());
        m_dcRt->CreateSolidColorBrush(Argb(255, 176, 37, 23), brRedPress.put());
        m_dcRt->CreateSolidColorBrush(Argb(255, 255, 255, 255), brWhite.put());
        m_dcRt->CreateSolidColorBrush(Argb(165, 20, 20, 20), brBadgeBg.put());

        m_dcRt->BeginDraw();
        // Clear to 100% transparent so Windows 11 DWM Mica shows through!
        m_dcRt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

        // 1. Clean borderless top bar (ZERO horizontal divider line!)
        // Only show filename in top bar for previewable modes (Image / Video / Text / ShellPreview)
        bool showTopTitle = (m_mode == ContentMode::Image || m_mode == ContentMode::Video ||
                             m_mode == ContentMode::Text || m_mode == ContentMode::ShellPreview);
        if (showTopTitle && m_tfTitle && w > 180.0f)
        {
            float leftAnchor = (m_rcOpenWith.right > m_rcOpenWith.left)
                ? m_rcOpenWith.left
                : (m_rcShare.right > m_rcShare.left ? m_rcShare.left : m_rcMaxRestore.left);
            float titleRight = leftAnchor - 12.0f;
            if (titleRight > 24.0f)
            {
                m_dcRt->DrawTextW(m_displayName.c_str(), static_cast<UINT32>(m_displayName.size()),
                    m_tfTitle.get(), D2D1::RectF(16.0f, 0.0f, titleRight, kTitleBarHeightDip), brPrimary.get());
            }
        }

        // Open With pill ("通过 <App> 打开", no quotes, no dropdown arrow)
        if (m_rcOpenWith.right > m_rcOpenWith.left && m_tfButton && m_rcOpenWith.left > 8.0f)
        {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(m_rcOpenWith, 5.0f, 5.0f);
            m_dcRt->FillRoundedRectangle(rr, brPill.get());
            if (m_pressedBtn == HitButton::OpenWith) m_dcRt->FillRoundedRectangle(rr, brPress.get());
            else if (m_hoverBtn == HitButton::OpenWith) m_dcRt->FillRoundedRectangle(rr, brHover.get());
            m_dcRt->DrawRoundedRectangle(rr, brPillBorder.get(), 1.0f);
            m_dcRt->DrawTextW(m_openWithLabel.c_str(), static_cast<UINT32>(m_openWithLabel.size()),
                m_tfButton.get(), m_rcOpenWith, brPrimary.get());
        }

        // Share button (Fluent glyph)
        if (m_rcShare.right > m_rcShare.left && m_tfGlyph && m_rcShare.left > 8.0f)
        {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(m_rcShare, 5.0f, 5.0f);
            if (m_pressedBtn == HitButton::Share) m_dcRt->FillRoundedRectangle(rr, brPress.get());
            else if (m_hoverBtn == HitButton::Share) m_dcRt->FillRoundedRectangle(rr, brHover.get());
            m_dcRt->DrawTextW(L"\uE72D", 1, m_tfGlyph.get(), m_rcShare, brPrimary.get());
        }

        // Native-style Windows 11 Fluent Caption Buttons (46x32 DIPs flush top-right)
        if (m_tfCaptionGlyph && w >= kCaptionBtnW * 2.0f)
        {
            // Maximize / Restore
            if (m_pressedBtn == HitButton::MaxRestore) m_dcRt->FillRectangle(m_rcMaxRestore, brPress.get());
            else if (m_hoverBtn == HitButton::MaxRestore) m_dcRt->FillRectangle(m_rcMaxRestore, brHover.get());
            wchar_t const* maxGlyph = m_isMaximized ? L"\uE923" : L"\uE922";
            m_dcRt->DrawTextW(maxGlyph, 1, m_tfCaptionGlyph.get(), m_rcMaxRestore, brPrimary.get());

            // Close (Win11 red hover #C42B1C with white glyph)
            bool closeHov = (m_hoverBtn == HitButton::Close);
            bool closePrs = (m_pressedBtn == HitButton::Close);
            if (closePrs) m_dcRt->FillRectangle(m_rcClose, brRedPress.get());
            else if (closeHov) m_dcRt->FillRectangle(m_rcClose, brRed.get());
            m_dcRt->DrawTextW(L"\uE8BB", 1, m_tfCaptionGlyph.get(), m_rcClose,
                (closeHov || closePrs) ? brWhite.get() : brPrimary.get());
        }

        // 2. Content area
        D2D1_RECT_F contentRc = D2D1::RectF(0.0f, kTitleBarHeightDip, w, h);
        float cw = std::max(1.0f, contentRc.right - contentRc.left);
        float ch = std::max(1.0f, contentRc.bottom - contentRc.top);

        if ((m_mode == ContentMode::Image || m_mode == ContentMode::Video) && m_contentBitmap)
        {
            float padX = 16.0f;
            float padTop = 8.0f;
            float padBottom = (m_mode == ContentMode::Video) ? 34.0f : 16.0f;
            float availW = std::max(10.0f, cw - padX * 2.0f);
            float availH = std::max(10.0f, ch - padTop - padBottom);
            D2D1_SIZE_F bsz = m_contentBitmap->GetSize();
            float fitScale = std::min(availW / std::max(1.0f, bsz.width), availH / std::max(1.0f, bsz.height));
            if (m_mode == ContentMode::Image && !m_animating)
                fitScale = std::min(fitScale, 1.0f); // Keep small images crisp without blurry upscaling
            float dw = bsz.width * fitScale;
            float dh = bsz.height * fitScale;
            float dx = contentRc.left + (cw - dw) * 0.5f;
            float dy = contentRc.top + padTop + (availH - dh) * 0.5f;

            D2D1_RECT_F dstRc = D2D1::RectF(dx, dy, dx + dw, dy + dh);
            m_dcRt->DrawBitmap(m_contentBitmap.get(), dstRc, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

            if (m_mode == ContentMode::Video && !m_animating)
            {
                // Subtle centered play indicator badge
                float badgeR = 24.0f;
                D2D1_ELLIPSE el = D2D1::Ellipse(D2D1::Point2F(dx + dw * 0.5f, dy + dh * 0.5f), badgeR, badgeR);
                m_dcRt->FillEllipse(el, brBadgeBg.get());
                if (m_tfGlyph)
                {
                    D2D1_RECT_F glyphRc = D2D1::RectF(dx + dw * 0.5f - 14.0f, dy + dh * 0.5f - 14.0f,
                                                      dx + dw * 0.5f + 16.0f, dy + dh * 0.5f + 14.0f);
                    m_dcRt->DrawTextW(L"\uE768", 1, m_tfGlyph.get(), glyphRc, brWhite.get());
                }

                // Clean metadata line below video preview
                if (m_tfMeta)
                {
                    std::wstring cap = m_metaKind + L"  |  " + m_metaSize + I18n::Tr(L"  |  按 Enter 使用默认播放器播放", L"  |  Press Enter to play in default app");
                    m_tfMeta->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    m_dcRt->DrawTextW(cap.c_str(), static_cast<UINT32>(cap.size()),
                        m_tfMeta.get(), D2D1::RectF(16.0f, h - 28.0f, w - 16.0f, h - 6.0f), brSecond.get());
                    m_tfMeta->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                }
            }
        }
        else if (m_mode == ContentMode::Folder || m_mode == ContentMode::GenericFile)
        {
            float boxSize = std::clamp(std::min(cw * 0.34f, ch * 0.62f), 64.0f, 176.0f);
            float leftPad = std::max(28.0f, (cw - (boxSize + 24.0f + 260.0f)) * 0.5f);
            float boxY = contentRc.top + (ch - boxSize) * 0.5f;

            if (m_contentBitmap)
            {
                // STRICT aspect-fit invariant — NEVER stretch rectangular thumbnails into a square!
                D2D1_SIZE_F bsz = m_contentBitmap->GetSize();
                float fit = std::min(boxSize / std::max(1.0f, bsz.width), boxSize / std::max(1.0f, bsz.height));
                float dw = bsz.width * fit;
                float dh = bsz.height * fit;
                float dx = leftPad + (boxSize - dw) * 0.5f;
                float dy = boxY + (boxSize - dh) * 0.5f;
                m_dcRt->DrawBitmap(m_contentBitmap.get(),
                    D2D1::RectF(dx, dy, dx + dw, dy + dh),
                    1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            }

            float textX = leftPad + boxSize + 24.0f;
            float textRight = std::max(textX + 80.0f, w - 24.0f);
            float textTop = contentRc.top + std::max(20.0f, (ch - 124.0f) * 0.5f);

            if (m_tfHeading && textRight > textX + 20.0f)
            {
                m_dcRt->DrawTextW(m_displayName.c_str(), static_cast<UINT32>(m_displayName.size()),
                    m_tfHeading.get(), D2D1::RectF(textX, textTop, textRight, textTop + 54.0f), brPrimary.get());
            }

            std::wstring statsLine;
            if (m_mode == ContentMode::Folder)
            {
                std::lock_guard<std::mutex> lock(m_statsMutex);
                statsLine = m_folderStatsLine + I18n::Tr(L"\n修改日期：", L"\nModified: ") + m_metaModified;
            }
            else
            {
                statsLine = m_metaKind + L"  |  " + m_metaSize + I18n::Tr(L"\n修改日期：", L"\nModified: ") + m_metaModified;
                if (!m_metaCreated.empty())
                    statsLine += I18n::Tr(L"\n创建日期：", L"\nCreated: ") + m_metaCreated;
            }

            if (m_tfMeta && textRight > textX + 20.0f)
            {
                m_dcRt->DrawTextW(statsLine.c_str(), static_cast<UINT32>(statsLine.size()),
                    m_tfMeta.get(), D2D1::RectF(textX, textTop + 56.0f, textRight, contentRc.bottom - 16.0f), brSecond.get());
            }
        }
        else if (m_mode == ContentMode::Text && m_dwriteFactory && m_tfMono)
        {
            m_dcRt->PushAxisAlignedClip(contentRc, D2D1_ANTIALIAS_MODE_ALIASED);
            float padX = 20.0f, padY = 10.0f;
            float availW = std::max(80.0f, cw - padX * 2.0f);
            winrt::com_ptr<IDWriteTextLayout> tl;
            if (SUCCEEDED(m_dwriteFactory->CreateTextLayout(
                    m_textContent.c_str(), static_cast<UINT32>(m_textContent.size()),
                    m_tfMono.get(), availW, 1000000.0f, tl.put())) && tl)
            {
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(tl->GetMetrics(&tm)))
                {
                    m_textMaxScrollY = std::max(0.0f, tm.height + padY * 2.0f - ch);
                    m_textScrollY = std::clamp(m_textScrollY, 0.0f, m_textMaxScrollY);
                }
                m_dcRt->DrawTextLayout(D2D1::Point2F(padX, contentRc.top + padY - m_textScrollY), tl.get(), brPrimary.get());

                // Subtle Fluent scrollbar thumb when scrollable
                if (m_textMaxScrollY > 1.0f)
                {
                    float trackH = ch - 12.0f;
                    float thumbH = std::max(28.0f, trackH * (ch / (ch + m_textMaxScrollY)));
                    float thumbY = contentRc.top + 6.0f + (trackH - thumbH) * (m_textScrollY / m_textMaxScrollY);
                    m_dcRt->FillRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(w - 9.0f, thumbY, w - 4.0f, thumbY + thumbH), 2.5f, 2.5f),
                        brSecond.get());
                }
            }
            m_dcRt->PopAxisAlignedClip();
        }

        HRESULT hr = m_dcRt->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET)
        {
            DiscardD2DResources();
            return;
        }

        // Blit 32-bit premultiplied DIB directly to window HDC -> preserves per-pixel alpha for DWM Mica!
        BitBlt(paintDc, 0, 0, clientW, clientH, m_memDc, 0, 0, SRCCOPY);
    }

    LRESULT CALLBACK QuickLookWin32::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        QuickLookWin32* self = nullptr;
        if (msg == WM_NCCREATE)
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            self = reinterpret_cast<QuickLookWin32*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        }
        else
        {
            self = reinterpret_cast<QuickLookWin32*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }

        if (self) return self->HandleMessage(msg, wParam, lParam);
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    LRESULT QuickLookWin32::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
    {
        switch (msg)
        {
        case WM_NCCALCSIZE:
            if (wParam == TRUE)
            {
                if (IsZoomed(m_hwnd))
                {
                    auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                    HMONITOR hMon = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{ sizeof(mi) };
                    if (GetMonitorInfoW(hMon, &mi))
                        p->rgrc[0] = mi.rcWork;
                }
                return 0;
            }
            break;

        case WM_GETMINMAXINFO:
        {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            if (m_animating)
            {
                mmi->ptMinTrackSize.x = 48;
                mmi->ptMinTrackSize.y = 48;
            }
            else
            {
                mmi->ptMinTrackSize.x = MulDiv(420, static_cast<int>(m_dpi), 96);
                mmi->ptMinTrackSize.y = MulDiv(260, static_cast<int>(m_dpi), 96);
            }
            return 0;
        }

        case WM_NCHITTEST:
        {
            POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(m_hwnd, &pt);
            RECT rc{};
            GetClientRect(m_hwnd, &rc);

            int border = MulDiv(6, static_cast<int>(m_dpi), 96);
            if (!IsZoomed(m_hwnd))
            {
                bool left = pt.x < border;
                bool right = pt.x >= rc.right - border;
                bool top = pt.y < border;
                bool bottom = pt.y >= rc.bottom - border;
                if (top && left) return HTTOPLEFT;
                if (top && right) return HTTOPRIGHT;
                if (bottom && left) return HTBOTTOMLEFT;
                if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
                if (top) return HTTOP;
                if (bottom) return HTBOTTOM;
            }

            float scale = static_cast<float>(m_dpi) / 96.0f;
            float xDip = pt.x / scale;
            float yDip = pt.y / scale;
            if (yDip < kTitleBarHeightDip)
            {
                if (HitTestButton(xDip, yDip) != HitButton::None)
                    return HTCLIENT;
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_MOUSEMOVE:
        {
            if (!m_trackingMouse)
            {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, m_hwnd, 0 };
                TrackMouseEvent(&tme);
                m_trackingMouse = true;
            }
            float scale = static_cast<float>(m_dpi) / 96.0f;
            HitButton next = HitTestButton(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale);
            if (next != m_hoverBtn)
            {
                m_hoverBtn = next;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            m_trackingMouse = false;
            if (m_hoverBtn != HitButton::None || m_pressedBtn != HitButton::None)
            {
                m_hoverBtn = HitButton::None;
                m_pressedBtn = HitButton::None;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN:
        {
            float scale = static_cast<float>(m_dpi) / 96.0f;
            HitButton hit = HitTestButton(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale);
            if (hit != HitButton::None)
            {
                m_pressedBtn = hit;
                SetCapture(m_hwnd);
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP:
        {
            if (m_pressedBtn != HitButton::None)
            {
                ReleaseCapture();
                float scale = static_cast<float>(m_dpi) / 96.0f;
                HitButton hit = HitTestButton(GET_X_LPARAM(lParam) / scale, GET_Y_LPARAM(lParam) / scale);
                HitButton clicked = (hit == m_pressedBtn) ? m_pressedBtn : HitButton::None;
                m_pressedBtn = HitButton::None;
                InvalidateRect(m_hwnd, nullptr, FALSE);

                if (clicked == HitButton::Close)
                {
                    CloseWithAnimation();
                }
                else if (clicked == HitButton::MaxRestore)
                {
                    ShowWindow(m_hwnd, IsZoomed(m_hwnd) ? SW_RESTORE : SW_MAXIMIZE);
                }
                else if (clicked == HitButton::OpenWith)
                {
                    std::wstring p = m_filePath;
                    CloseWithAnimation();
                    FileSystemService::OpenItem(p);
                }
                else if (clicked == HitButton::Share)
                {
                    FileSystemService::CopyPathsToClipboard({ m_filePath }, false);
                }
            }
            return 0;
        }

        case WM_MOUSEWHEEL:
            if (m_mode == ContentMode::Text && m_textMaxScrollY > 0.0f)
            {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                m_textScrollY = std::clamp(m_textScrollY - (delta / 120.0f) * 48.0f, 0.0f, m_textMaxScrollY);
                InvalidateRect(m_hwnd, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_KEYDOWN:
            if (wParam == VK_SPACE || wParam == VK_ESCAPE)
            {
                CloseWithAnimation();
                return 0;
            }
            if (wParam == VK_RETURN && !m_isDirectory)
            {
                std::wstring p = m_filePath;
                CloseWithAnimation();
                FileSystemService::OpenItem(p);
                return 0;
            }
            if (wParam == VK_LEFT || (wParam == VK_UP && m_mode != ContentMode::Text))
            {
                if (m_onStep) m_onStep(-1);
                return 0;
            }
            if (wParam == VK_RIGHT || (wParam == VK_DOWN && m_mode != ContentMode::Text))
            {
                if (m_onStep) m_onStep(1);
                return 0;
            }
            if (m_mode == ContentMode::Text && m_textMaxScrollY > 0.0f)
            {
                if (wParam == VK_UP) { m_textScrollY = std::max(0.0f, m_textScrollY - 36.0f); InvalidateRect(m_hwnd, nullptr, FALSE); return 0; }
                if (wParam == VK_DOWN) { m_textScrollY = std::min(m_textMaxScrollY, m_textScrollY + 36.0f); InvalidateRect(m_hwnd, nullptr, FALSE); return 0; }
                if (wParam == VK_PRIOR) { m_textScrollY = std::max(0.0f, m_textScrollY - 300.0f); InvalidateRect(m_hwnd, nullptr, FALSE); return 0; }
                if (wParam == VK_NEXT) { m_textScrollY = std::min(m_textMaxScrollY, m_textScrollY + 300.0f); InvalidateRect(m_hwnd, nullptr, FALSE); return 0; }
            }
            break;

        case WM_SIZE:
            m_isMaximized = (wParam == SIZE_MAXIMIZED);
            if (!m_animating)
                LayoutPreviewChild();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;

        case WM_DPICHANGED:
            m_dpi = HIWORD(wParam);
            if (auto* prc = reinterpret_cast<RECT const*>(lParam))
            {
                SetWindowPos(m_hwnd, nullptr, prc->left, prc->top, prc->right - prc->left, prc->bottom - prc->top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            LayoutPreviewChild();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;

        case WM_SETTINGCHANGE:
            ApplyDwmFluentChrome();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;

        case WM_QL_STATS_READY:
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;

        case WM_TIMER:
            if (wParam == kAnimTimerId)
            {
                StepAnimation();
                return 0;
            }
            break;

        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(m_hwnd, &ps);
            Paint(hdc);
            EndPaint(m_hwnd, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_CLOSE:
            CloseWithAnimation();
            return 0;
        }

        return DefWindowProcW(m_hwnd, msg, wParam, lParam);
    }
}
