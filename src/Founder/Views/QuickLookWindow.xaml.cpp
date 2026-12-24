#include "pch.h"
#include "QuickLookWindow.xaml.h"
#include "I18n.h"
#include "QuickLookWindow.g.cpp"
#include "FileSystemService.h"
#include "ThumbnailCache.h"
#include "WindowManager.h"
#include "OfficePreviewParser.h"
#include "ZipService.h"
#include <winrt/Windows.Media.Playback.h>
#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Storage.FileProperties.h>
#include <winrt/Microsoft.UI.Xaml.Documents.h>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Documents;
using namespace Microsoft::UI::Xaml::Input;
using namespace Microsoft::UI::Xaml::Media;
using namespace Microsoft::UI::Xaml::Media::Imaging;
using namespace Microsoft::UI::Windowing;
using namespace Windows::Foundation;
using namespace Windows::System;

namespace winrt::Founder::implementation
{
    namespace
    {
        std::wstring ToLowerExt(std::wstring const& path)
        {
            std::wstring ext = std::filesystem::path(path).extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            return ext;
        }

        bool IsImageExt(std::wstring const& ext)
        {
            return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".webp" ||
                   ext == L".bmp" || ext == L".gif" || ext == L".ico" || ext == L".tif" || ext == L".tiff";
        }

        bool IsVideoExt(std::wstring const& ext)
        {
            return ext == L".mp4" || ext == L".mov" || ext == L".mkv" || ext == L".avi" ||
                   ext == L".webm" || ext == L".wmv" || ext == L".m4v";
        }

        bool IsMediaExt(std::wstring const& ext)
        {
            return IsVideoExt(ext) ||
                   ext == L".mp3" || ext == L".wav" || ext == L".m4a" || ext == L".flac" ||
                   ext == L".aac" || ext == L".ogg";
        }

        bool IsMarkdownExt(std::wstring const& ext) { return ext == L".md" || ext == L".markdown"; }
        bool IsPdfExt(std::wstring const& ext) { return ext == L".pdf"; }
        bool IsDocxExt(std::wstring const& ext) { return ext == L".docx"; }
        bool IsSpreadsheetExt(std::wstring const& ext) { return ext == L".xlsx" || ext == L".csv" || ext == L".tsv"; }
        bool IsPptxExt(std::wstring const& ext) { return ext == L".pptx"; }

        bool IsTextFile(std::wstring const& ext, std::wstring const& fileName)
        {
            static const std::unordered_set<std::wstring> exts = {
                L".txt", L".swift", L".cpp", L".cc", L".cxx", L".c",
                L".h", L".hpp", L".hxx", L".idl", L".xaml", L".xml", L".json", L".jsonc",
                L".ps1", L".psm1", L".bat", L".cmd", L".sh", L".bash", L".zsh",
                L".py", L".js", L".mjs", L".cjs", L".ts", L".tsx", L".jsx",
                L".css", L".scss", L".less", L".html", L".htm", L".svg",
                L".yml", L".yaml", L".toml", L".ini", L".cfg", L".conf", L".log",
                L".sql", L".rs", L".go", L".java", L".kt", L".rb", L".php",
                L".cmake", L".gitignore", L".gitattributes", L".editorconfig", L".env", L".props", L".targets", L".vcxproj", L".sln"
            };
            if (exts.count(ext) > 0) return true;

            std::wstring lowerName = fileName;
            std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::towlower);
            return lowerName == L"license" || lowerName == L"readme" || lowerName == L"makefile" ||
                   lowerName == L"dockerfile" || lowerName == L"cmakelists.txt" || lowerName == L"changelog";
        }

        bool TryGetImagePixelSize(std::wstring const& path, UINT& outW, UINT& outH)
        {
            outW = 0; outH = 0;
            com_ptr<IWICImagingFactory> wic;
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) || !wic)
                return false;
            com_ptr<IWICBitmapDecoder> decoder;
            if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.put())) || !decoder)
                return false;
            com_ptr<IWICBitmapFrameDecode> frame;
            if (FAILED(decoder->GetFrame(0, frame.put())) || !frame)
                return false;
            return SUCCEEDED(frame->GetSize(&outW, &outH)) && outW > 0 && outH > 0;
        }

        std::wstring ReadTextPreview(std::wstring const& path, size_t maxBytes = 256 * 1024)
        {
            std::ifstream ifs(std::filesystem::path(path), std::ios::binary);
            if (!ifs) return L"";
            std::string raw(maxBytes, '\0');
            ifs.read(raw.data(), static_cast<std::streamsize>(maxBytes));
            std::streamsize got = ifs.gcount();
            raw.resize(static_cast<size_t>(std::max<std::streamsize>(0, got)));
            bool truncated = !ifs.eof();

            if (raw.empty()) return ::FounderCore::I18n::Tr(L"(空文件)", L"(Empty file)");

            // UTF-16 LE BOM
            if (raw.size() >= 2 && static_cast<unsigned char>(raw[0]) == 0xFF && static_cast<unsigned char>(raw[1]) == 0xFE)
            {
                size_t chars = (raw.size() - 2) / 2;
                std::wstring out(chars, L'\0');
                memcpy(out.data(), raw.data() + 2, chars * 2);
                if (truncated) out += ::FounderCore::I18n::Tr(L"\n\n... (文件较大，已截断显示前 256 KB)", L"\n\n... (File truncated to first 256 KB)");
                return out;
            }

            size_t start = 0;
            if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
                static_cast<unsigned char>(raw[1]) == 0xBB && static_cast<unsigned char>(raw[2]) == 0xBF)
                start = 3;

            int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data() + start, static_cast<int>(raw.size() - start), nullptr, 0);
            UINT cp = CP_UTF8;
            if (needed <= 0)
            {
                cp = CP_ACP;
                needed = MultiByteToWideChar(cp, 0, raw.data() + start, static_cast<int>(raw.size() - start), nullptr, 0);
            }
            std::wstring out;
            if (needed > 0)
            {
                out.resize(needed);
                MultiByteToWideChar(cp, 0, raw.data() + start, static_cast<int>(raw.size() - start), out.data(), needed);
            }
            if (truncated) out += ::FounderCore::I18n::Tr(L"\n\n... (文件较大，已截断显示前 256 KB)", L"\n\n... (File truncated to first 256 KB)");
            return out;
        }

        std::wstring FilePathToUri(std::wstring const& path)
        {
            DWORD len = 0;
            UrlCreateFromPathW(path.c_str(), nullptr, &len, 0);
            std::wstring uri(len + 16, L'\0');
            DWORD outLen = static_cast<DWORD>(uri.size());
            if (SUCCEEDED(UrlCreateFromPathW(path.c_str(), uri.data(), &outLen, 0)))
            {
                uri.resize(outLen);
                return uri;
            }
            std::wstring fallback = L"file:///";
            for (wchar_t ch : path) fallback.push_back(ch == L'\\' ? L'/' : ch);
            return fallback;
        }

        SolidColorBrush MakeSolidBrush(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
        {
            return SolidColorBrush(Windows::UI::ColorHelper::FromArgb(a, r, g, b));
        }

        SolidColorBrush MakeBrush(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
        {
            return MakeSolidBrush(a, r, g, b);
        }

        std::wstring ExcelColHeader(size_t colIndex)
        {
            std::wstring res;
            size_t n = colIndex + 1;
            while (n > 0)
            {
                --n;
                res.insert(res.begin(), static_cast<wchar_t>(L'A' + (n % 26)));
                n /= 26;
            }
            return res;
        }

        // Helper: populate inline Markdown formatting (**bold**, *italic*, `code`, [text](url)) into a Paragraph
        void AppendInlineMarkdown(Paragraph const& para, std::wstring const& text)
        {
            auto inlines = para.Inlines();
            std::wstring buf;
            auto flushBuf = [&]()
            {
                if (!buf.empty())
                {
                    Run r;
                    r.Text(buf);
                    inlines.Append(r);
                    buf.clear();
                }
            };

            size_t i = 0;
            const size_t n = text.size();
            while (i < n)
            {
                // Inline code: `code`
                if (text[i] == L'`')
                {
                    auto end = text.find(L'`', i + 1);
                    if (end != std::wstring::npos && end > i + 1)
                    {
                        flushBuf();
                        Run r;
                        r.Text(text.substr(i + 1, end - i - 1));
                        r.FontFamily(FontFamily(L"Cascadia Mono, Consolas"));
                        r.Foreground(MakeSolidBrush(255, 196, 65, 51));
                        inlines.Append(r);
                        i = end + 1;
                        continue;
                    }
                }
                // Bold: **text**
                if (i + 1 < n && text[i] == L'*' && text[i + 1] == L'*')
                {
                    auto end = text.find(L"**", i + 2);
                    if (end != std::wstring::npos && end > i + 2)
                    {
                        flushBuf();
                        Bold b;
                        Run r;
                        r.Text(text.substr(i + 2, end - i - 2));
                        b.Inlines().Append(r);
                        inlines.Append(b);
                        i = end + 2;
                        continue;
                    }
                }
                // Italic: *text*
                if (text[i] == L'*' && (i + 1 < n && text[i + 1] != L' '))
                {
                    auto end = text.find(L'*', i + 1);
                    if (end != std::wstring::npos && end > i + 1)
                    {
                        flushBuf();
                        Italic it;
                        Run r;
                        r.Text(text.substr(i + 1, end - i - 1));
                        it.Inlines().Append(r);
                        inlines.Append(it);
                        i = end + 1;
                        continue;
                    }
                }
                // Link: [label](url)
                if (text[i] == L'[')
                {
                    auto closeB = text.find(L']', i + 1);
                    if (closeB != std::wstring::npos && closeB + 1 < n && text[closeB + 1] == L'(')
                    {
                        auto closeP = text.find(L')', closeB + 2);
                        if (closeP != std::wstring::npos)
                        {
                            flushBuf();
                            std::wstring label = text.substr(i + 1, closeB - i - 1);
                            std::wstring url = text.substr(closeB + 2, closeP - closeB - 2);
                            Hyperlink link;
                            Run r;
                            r.Text(label.empty() ? url : label);
                            link.Inlines().Append(r);
                            link.Click([url](auto&&, auto&&)
                            {
                                if (url.rfind(L"http://", 0) == 0 || url.rfind(L"https://", 0) == 0)
                                    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                            });
                            inlines.Append(link);
                            i = closeP + 1;
                            continue;
                        }
                    }
                }
                buf.push_back(text[i++]);
            }
            flushBuf();
        }

        std::vector<std::wstring> SplitPipeTableRow(std::wstring const& line)
        {
            std::wstring s = line;
            if (!s.empty() && s.front() == L'|') s.erase(s.begin());
            if (!s.empty() && s.back() == L'|') s.pop_back();
            std::vector<std::wstring> cells;
            size_t start = 0;
            while (start <= s.size())
            {
                auto pos = s.find(L'|', start);
                std::wstring cell = (pos == std::wstring::npos) ? s.substr(start) : s.substr(start, pos - start);
                size_t a = cell.find_first_not_of(L" \t");
                size_t b = cell.find_last_not_of(L" \t");
                cells.push_back((a == std::wstring::npos) ? L"" : cell.substr(a, b - a + 1));
                if (pos == std::wstring::npos) break;
                start = pos + 1;
            }
            return cells;
        }

        bool IsTableSeparatorLine(std::wstring const& line)
        {
            if (line.find(L'|') == std::wstring::npos) return false;
            bool hasDash = false;
            for (wchar_t ch : line)
            {
                if (ch == L'-') hasDash = true;
                else if (ch != L'|' && ch != L':' && ch != L' ' && ch != L'\t') return false;
            }
            return hasDash;
        }
    }

    QuickLookWindow::QuickLookWindow()
    {
        InitializeComponent();
        ApplyLocalization();

        if (Microsoft::UI::Composition::SystemBackdrops::MicaController::IsSupported())
            SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop());

        RootGrid().RequestedTheme(ElementTheme::Default);

        HWND hwnd = GetHwnd();
        auto appWin = AppWindow();
        ::FounderCore::WindowManager::ApplyAppIcon(hwnd, appWin);

        ConfigureCaptionPresenter();

        appWin.Changed([this](auto&&, AppWindowChangedEventArgs const& args)
        {
            if (args.DidPresenterChange() || args.DidSizeChange())
                UpdateMaximizeGlyph();
        });

        appWin.Closing([this](auto&&, AppWindowClosingEventArgs const& args)
        {
            if (!m_forceClose)
            {
                args.Cancel(true);
                HideQuickLook();
            }
        });
    }

    QuickLookWindow::~QuickLookWindow()
    {
        CancelFolderStats();
        StopMedia();
    }

    void QuickLookWindow::ConfigureCaptionPresenter()
    {
        auto appWin = AppWindow();
        if (auto presenter = appWin.Presenter().try_as<OverlappedPresenter>())
        {
            // Keep Windows 11 native rounded border, drop shadow, resize grips, and native DWM Maximize/Restore animation,
            // while removing the 3-button system caption strip so ONLY our Maximize/Restore + Close buttons appear (ZERO Minimize button!)
            presenter.SetBorderAndTitleBar(true, false);
            presenter.IsMinimizable(false);
            presenter.IsMaximizable(true);
            presenter.IsResizable(true);
        }
        UpdateMaximizeGlyph();
    }

    void QuickLookWindow::UpdateMaximizeGlyph()
    {
        if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>())
        {
            bool maximized = (presenter.State() == OverlappedPresenterState::Maximized);
            MaximizeCaptionGlyph().Glyph(maximized ? L"\uE923" : L"\uE922");
            ToolTipService::SetToolTip(MaximizeCaptionBtn(), box_value(maximized ? ::FounderCore::I18n::HTr(L"向下还原", L"Restore Down") : ::FounderCore::I18n::HTr(L"最大化", L"Maximize")));
        }
    }

    HWND QuickLookWindow::GetHwnd() const
    {
        HWND hwnd = nullptr;
        if (auto native = this->try_as<::IWindowNative>())
            native->get_WindowHandle(&hwnd);
        return hwnd;
    }

    void QuickLookWindow::CancelFolderStats()
    {
        if (m_statsCancel)
        {
            m_statsCancel->store(true);
            m_statsCancel.reset();
        }
    }

    void QuickLookWindow::StopMedia()
    {
        try
        {
            if (auto player = PreviewMediaPlayer().MediaPlayer())
            {
                if (m_mediaOpenedToken)
                {
                    player.MediaOpened(m_mediaOpenedToken);
                    m_mediaOpenedToken = {};
                }
                player.Pause();
            }
            PreviewMediaPlayer().Source(nullptr);
        }
        catch (...) {}
        m_isVideoMedia = false;
        m_videoNaturalW = 0.0;
        m_videoNaturalH = 0.0;
    }

    void QuickLookWindow::ShowForPath(
        std::wstring const& filePath,
        HWND ownerHwnd,
        std::function<void(int)> onStepCallback,
        std::function<void()> onHiddenCallback,
        std::optional<RECT> /*originRect*/)
    {
        if (filePath.empty()) return;

        m_ownerHwnd = ownerHwnd;
        m_onStep = std::move(onStepCallback);
        m_onHidden = std::move(onHiddenCallback);

        bool wasOpen = m_isOpen;
        m_isOpen = true;

        auto appWin = AppWindow();
        if (!wasOpen)
        {
            if (auto presenter = appWin.Presenter().try_as<OverlappedPresenter>())
            {
                if (presenter.State() == OverlappedPresenterState::Maximized)
                    presenter.Restore();
            }
            ConfigureCaptionPresenter();
        }

        LoadPathContent(filePath, true);

        if (!wasOpen)
        {
            appWin.Show();
        }
        Activate();
    }

    void QuickLookWindow::UpdatePath(std::wstring const& filePath)
    {
        if (!m_isOpen || filePath.empty()) return;
        bool maximized = false;
        if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>())
            maximized = (presenter.State() == OverlappedPresenterState::Maximized);
        LoadPathContent(filePath, !maximized);
    }

    void QuickLookWindow::HideQuickLook()
    {
        if (!m_isOpen) return;
        m_isOpen = false;
        ++m_loadGeneration;
        CancelFolderStats();
        StopMedia();

        try { AppWindow().Hide(); } catch (...) {}

        if (m_ownerHwnd && IsWindow(m_ownerHwnd))
        {
            SetForegroundWindow(m_ownerHwnd);
        }

        if (m_onHidden)
        {
            auto cb = m_onHidden;
            cb();
        }
    }

    void QuickLookWindow::ForceClose()
    {
        m_forceClose = true;
        m_isOpen = false;
        CancelFolderStats();
        StopMedia();
        try { Close(); } catch (...) {}
    }

    void QuickLookWindow::PositionAndSizeWindow(float desiredWDip, float desiredHDip, float minWDip, float minHDip)
    {
        HWND hwnd = GetHwnd();
        HMONITOR hMon = nullptr;
        if (m_ownerHwnd && IsWindow(m_ownerHwnd))
        {
            hMon = MonitorFromWindow(m_ownerHwnd, MONITOR_DEFAULTTONEAREST);
        }
        else
        {
            POINT pt{};
            if (GetCursorPos(&pt))
                hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
            else
                hMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
        }
        MONITORINFO mi{ sizeof(MONITORINFO) };
        GetMonitorInfoW(hMon, &mi);
        RECT work = mi.rcWork;

        UINT dpi = hwnd ? GetDpiForWindow(hwnd) : 96;
        float scale = static_cast<float>(dpi) / 96.0f;

        float maxWDip = static_cast<float>(work.right - work.left) * 0.78f / scale;
        float maxHDip = static_cast<float>(work.bottom - work.top) * 0.78f / scale;

        float finalWDip = std::clamp(desiredWDip, minWDip, std::max(minWDip, maxWDip));
        float finalHDip = std::clamp(desiredHDip, minHDip, std::max(minHDip, maxHDip));

        int wPx = static_cast<int>(std::round(finalWDip * scale));
        int hPx = static_cast<int>(std::round(finalHDip * scale));

        int centerX = (work.left + work.right) / 2;
        int centerY = (work.top + work.bottom) / 2;
        if (m_ownerHwnd && IsWindow(m_ownerHwnd))
        {
            RECT ownerRc{};
            if (GetWindowRect(m_ownerHwnd, &ownerRc))
            {
                centerX = (ownerRc.left + ownerRc.right) / 2;
                centerY = (ownerRc.top + ownerRc.bottom) / 2;
            }
        }

        int x = std::clamp(centerX - wPx / 2, static_cast<int>(work.left + 16), std::max(static_cast<int>(work.left + 16), static_cast<int>(work.right - wPx - 16)));
        int y = std::clamp(centerY - hPx / 2, static_cast<int>(work.top + 16), std::max(static_cast<int>(work.top + 16), static_cast<int>(work.bottom - hPx - 16)));

        AppWindow().MoveAndResize({ x, y, wPx, hPx });
    }

    void QuickLookWindow::UpdateImageFitBounds()
    {
        double vw = ImageScrollViewer().ActualWidth();
        double vh = ImageScrollViewer().ActualHeight();
        if (vw > 40.0 && vh > 40.0)
        {
            PreviewImage().MaxWidth(std::max(100.0, vw - 24.0));
            PreviewImage().MaxHeight(std::max(100.0, vh - 16.0));
        }
    }

    void QuickLookWindow::OnMediaHostSizeChanged(IInspectable const&, SizeChangedEventArgs const&)
    {
        UpdateVideoFitBounds();
    }

    void QuickLookWindow::UpdateVideoFitBounds()
    {
        if (m_mode != ContentMode::Media) return;
        if (!m_isVideoMedia || m_videoNaturalW <= 0.0 || m_videoNaturalH <= 0.0)
        {
            MediaClipBorder().HorizontalAlignment(HorizontalAlignment::Stretch);
            MediaClipBorder().VerticalAlignment(VerticalAlignment::Stretch);
            MediaClipBorder().Width(std::numeric_limits<double>::quiet_NaN());
            MediaClipBorder().Height(std::numeric_limits<double>::quiet_NaN());
            PreviewMediaPlayer().Stretch(Stretch::Uniform);
            return;
        }

        double availW = MediaHostGrid().ActualWidth() - 24.0;
        double availH = MediaHostGrid().ActualHeight() - 16.0;
        if (availW <= 32.0 || availH <= 32.0) return;

        double fitScale = std::min(availW / m_videoNaturalW, availH / m_videoNaturalH);
        double fitW = std::max(64.0, std::floor(m_videoNaturalW * fitScale));
        double fitH = std::max(64.0, std::floor(m_videoNaturalH * fitScale));

        MediaClipBorder().HorizontalAlignment(HorizontalAlignment::Center);
        MediaClipBorder().VerticalAlignment(VerticalAlignment::Center);
        MediaClipBorder().Width(fitW);
        MediaClipBorder().Height(fitH);
        PreviewMediaPlayer().Stretch(Stretch::UniformToFill);
    }

    void QuickLookWindow::ApplyVideoDimensions(uint32_t vw, uint32_t vh, bool resizeWindow)
    {
        if (vw == 0 || vh == 0 || m_mode != ContentMode::Media || !m_isVideoMedia) return;
        m_videoNaturalW = static_cast<double>(vw);
        m_videoNaturalH = static_cast<double>(vh);

        if (resizeWindow)
        {
            bool isMax = false;
            if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>())
                isMax = (presenter.State() == OverlappedPresenterState::Maximized);
            if (!isMax)
            {
                HWND hwnd = GetHwnd();
                HMONITOR hMon = MonitorFromWindow((m_ownerHwnd && IsWindow(m_ownerHwnd)) ? m_ownerHwnd : hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{ sizeof(MONITORINFO) };
                GetMonitorInfoW(hMon, &mi);
                float scale = static_cast<float>(hwnd ? GetDpiForWindow(hwnd) : 96) / 96.0f;
                float maxContentW = static_cast<float>(mi.rcWork.right - mi.rcWork.left) * 0.78f / scale - 24.0f;
                float maxContentH = static_cast<float>(mi.rcWork.bottom - mi.rcWork.top) * 0.78f / scale - 60.0f;

                float vidW = static_cast<float>(vw) / scale;
                float vidH = static_cast<float>(vh) / scale;
                float fitScale = std::min(1.0f, std::min(maxContentW / vidW, maxContentH / vidH));
                float dispW = vidW * fitScale;
                float dispH = vidH * fitScale;
                if (dispW < 480.0f && dispH < 320.0f)
                {
                    float up = std::min(480.0f / dispW, 320.0f / dispH);
                    dispW *= up;
                    dispH *= up;
                }
                PositionAndSizeWindow(dispW + 24.0f, dispH + 60.0f, 480.0f, 320.0f);
            }
        }
        UpdateVideoFitBounds();
    }

    winrt::fire_and_forget QuickLookWindow::LoadVideoDimensionsAsync(std::wstring filePath, uint64_t gen)
    {
        auto dq = DispatcherQueue();
        try
        {
            auto file = co_await Windows::Storage::StorageFile::GetFileFromPathAsync(filePath);
            auto props = co_await file.Properties().GetVideoPropertiesAsync();
            uint32_t vw = props.Width();
            uint32_t vh = props.Height();
            if (vw > 0 && vh > 0)
            {
                dq.TryEnqueue([this, vw, vh, gen]()
                {
                    if (!m_isOpen || m_loadGeneration != gen || m_mode != ContentMode::Media) return;
                    ApplyVideoDimensions(vw, vh, true);
                });
            }
        }
        catch (...) {}
    }

    void QuickLookWindow::LoadMarkdownContent(std::wstring const& filePath)
    {
        auto stack = DocumentContentStack();
        stack.Children().Clear();

        std::wstring text = ReadTextPreview(filePath, 256 * 1024);

        Border card;
        card.CornerRadius(CornerRadiusHelper::FromUniformRadius(8));
        card.Background(MakeSolidBrush(255, 255, 255, 255));
        card.BorderBrush(MakeSolidBrush(32, 0, 0, 0));
        card.BorderThickness(ThicknessHelper::FromUniformLength(1));
        card.Padding(ThicknessHelper::FromLengths(28, 22, 28, 26));
        card.HorizontalAlignment(HorizontalAlignment::Stretch);

        StackPanel doc;
        doc.Spacing(8);
        doc.HorizontalAlignment(HorizontalAlignment::Stretch);

        std::wistringstream wss(text);
        std::vector<std::wstring> rawLines;
        std::wstring ln;
        while (std::getline(wss, ln))
        {
            if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
            rawLines.push_back(std::move(ln));
        }

        size_t idx = 0;
        while (idx < rawLines.size())
        {
            std::wstring const& line = rawLines[idx];
            size_t firstNs = line.find_first_not_of(L" \t");
            if (firstNs == std::wstring::npos) { ++idx; continue; }
            std::wstring trimmed = line.substr(firstNs);

            // Fenced code block ```
            if (trimmed.rfind(L"```", 0) == 0)
            {
                std::wstring code;
                ++idx;
                while (idx < rawLines.size())
                {
                    size_t ns = rawLines[idx].find_first_not_of(L" \t");
                    if (ns != std::wstring::npos && rawLines[idx].substr(ns).rfind(L"```", 0) == 0)
                    {
                        ++idx;
                        break;
                    }
                    if (!code.empty()) code += L"\n";
                    code += rawLines[idx++];
                }
                Border codeBox;
                codeBox.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
                codeBox.Background(MakeSolidBrush(255, 245, 246, 248));
                codeBox.BorderBrush(MakeSolidBrush(28, 0, 0, 0));
                codeBox.BorderThickness(ThicknessHelper::FromUniformLength(1));
                codeBox.Padding(ThicknessHelper::FromLengths(14, 10, 14, 10));
                TextBlock cb;
                cb.Text(code);
                cb.FontFamily(FontFamily(L"Cascadia Mono, Consolas"));
                cb.FontSize(12.5);
                cb.Foreground(MakeSolidBrush(255, 31, 35, 40));
                cb.IsTextSelectionEnabled(true);
                cb.TextWrapping(TextWrapping::Wrap);
                codeBox.Child(cb);
                doc.Children().Append(codeBox);
                continue;
            }

            // Horizontal rule
            if (trimmed == L"---" || trimmed == L"***" || trimmed == L"___")
            {
                Border hr;
                hr.Height(1);
                hr.Margin(ThicknessHelper::FromLengths(0, 6, 0, 6));
                hr.Background(MakeSolidBrush(38, 0, 0, 0));
                doc.Children().Append(hr);
                ++idx;
                continue;
            }

            // Heading (# to ######)
            if (trimmed[0] == L'#')
            {
                size_t hashes = 0;
                while (hashes < trimmed.size() && hashes < 6 && trimmed[hashes] == L'#') ++hashes;
                if (hashes < trimmed.size() && (trimmed[hashes] == L' ' || trimmed[hashes] == L'\t'))
                {
                    std::wstring hText = trimmed.substr(hashes);
                    size_t ns = hText.find_first_not_of(L" \t");
                    if (ns != std::wstring::npos) hText = hText.substr(ns);

                    static const double kHeadingSizes[6] = { 24.0, 19.5, 16.5, 14.5, 13.5, 13.0 };
                    RichTextBlock rtb;
                    rtb.FontSize(kHeadingSizes[hashes - 1]);
                    rtb.FontWeight(Microsoft::UI::Text::FontWeights::Bold());
                    rtb.Foreground(MakeSolidBrush(255, 24, 24, 27));
                    rtb.TextWrapping(TextWrapping::Wrap);
                    rtb.IsTextSelectionEnabled(true);
                    rtb.Margin(ThicknessHelper::FromLengths(0, hashes == 1 ? 2 : 8, 0, 2));
                    Paragraph p;
                    AppendInlineMarkdown(p, hText);
                    rtb.Blocks().Append(p);
                    doc.Children().Append(rtb);

                    if (hashes <= 2)
                    {
                        Border ul;
                        ul.Height(1);
                        ul.Margin(ThicknessHelper::FromLengths(0, 0, 0, 4));
                        ul.Background(MakeSolidBrush(28, 0, 0, 0));
                        doc.Children().Append(ul);
                    }
                    ++idx;
                    continue;
                }
            }

            // Pipe table (header + separator + body rows)
            if (trimmed.find(L'|') != std::wstring::npos && idx + 1 < rawLines.size() && IsTableSeparatorLine(rawLines[idx + 1]))
            {
                auto headers = SplitPipeTableRow(trimmed);
                idx += 2;
                std::vector<std::vector<std::wstring>> rows;
                while (idx < rawLines.size() && rawLines[idx].find(L'|') != std::wstring::npos)
                {
                    rows.push_back(SplitPipeTableRow(rawLines[idx]));
                    ++idx;
                }
                size_t cols = headers.size();
                for (auto const& r : rows) cols = std::max(cols, r.size());
                if (cols > 0)
                {
                    Border tblWrap;
                    tblWrap.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
                    tblWrap.BorderBrush(MakeSolidBrush(36, 0, 0, 0));
                    tblWrap.BorderThickness(ThicknessHelper::FromUniformLength(1));
                    Grid g;
                    for (size_t c = 0; c < cols; ++c)
                    {
                        ColumnDefinition cd;
                        cd.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
                        g.ColumnDefinitions().Append(cd);
                    }
                    auto addRow = [&](std::vector<std::wstring> const& cells, int rowIdx, bool isHeader)
                    {
                        RowDefinition rd;
                        rd.Height(GridLengthHelper::Auto());
                        g.RowDefinitions().Append(rd);
                        for (size_t c = 0; c < cols; ++c)
                        {
                            Border cell;
                            cell.Padding(ThicknessHelper::FromLengths(10, 6, 10, 6));
                            cell.BorderBrush(MakeSolidBrush(24, 0, 0, 0));
                            cell.BorderThickness(ThicknessHelper::FromLengths(c > 0 ? 1.0 : 0.0, rowIdx > 0 ? 1.0 : 0.0, 0, 0));
                            if (isHeader) cell.Background(MakeSolidBrush(255, 245, 246, 248));
                            TextBlock tb;
                            tb.Text(c < cells.size() ? cells[c] : L"");
                            tb.FontSize(12.5);
                            tb.Foreground(MakeSolidBrush(255, 31, 35, 40));
                            tb.TextWrapping(TextWrapping::Wrap);
                            tb.IsTextSelectionEnabled(true);
                            if (isHeader) tb.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
                            cell.Child(tb);
                            Grid::SetRow(cell, rowIdx);
                            Grid::SetColumn(cell, static_cast<int>(c));
                            g.Children().Append(cell);
                        }
                    };
                    addRow(headers, 0, true);
                    for (size_t r = 0; r < rows.size(); ++r) addRow(rows[r], static_cast<int>(r + 1), false);
                    tblWrap.Child(g);
                    doc.Children().Append(tblWrap);
                }
                continue;
            }

            // Blockquote (>)
            if (trimmed[0] == L'>')
            {
                std::wstring qText = trimmed.substr(1);
                size_t ns = qText.find_first_not_of(L" \t");
                if (ns != std::wstring::npos) qText = qText.substr(ns);
                Border qBox;
                qBox.BorderBrush(MakeSolidBrush(255, 10, 132, 255));
                qBox.BorderThickness(ThicknessHelper::FromLengths(3, 0, 0, 0));
                qBox.Padding(ThicknessHelper::FromLengths(12, 4, 8, 4));
                qBox.Background(MakeSolidBrush(14, 10, 132, 255));
                qBox.CornerRadius(CornerRadiusHelper::FromRadii(0, 4, 4, 0));
                RichTextBlock rtb;
                rtb.FontSize(13.5);
                rtb.Foreground(MakeSolidBrush(255, 85, 92, 104));
                rtb.TextWrapping(TextWrapping::Wrap);
                rtb.IsTextSelectionEnabled(true);
                Paragraph p;
                AppendInlineMarkdown(p, qText);
                rtb.Blocks().Append(p);
                qBox.Child(rtb);
                doc.Children().Append(qBox);
                ++idx;
                continue;
            }

            // Bullet list (- / *) or Numbered list (1. )
            bool isBullet = (trimmed.size() >= 2 && (trimmed[0] == L'-' || trimmed[0] == L'*') && trimmed[1] == L' ');
            size_t numDot = 0;
            bool isNumbered = false;
            if (!isBullet && iswdigit(trimmed[0]))
            {
                while (numDot < trimmed.size() && iswdigit(trimmed[numDot])) ++numDot;
                if (numDot > 0 && numDot + 1 < trimmed.size() && trimmed[numDot] == L'.' && trimmed[numDot + 1] == L' ')
                    isNumbered = true;
            }

            if (isBullet || isNumbered)
            {
                Grid row;
                ColumnDefinition c0; c0.Width(GridLengthHelper::Auto());
                ColumnDefinition c1; c1.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
                row.ColumnDefinitions().Append(c0);
                row.ColumnDefinitions().Append(c1);
                row.Margin(ThicknessHelper::FromLengths(10 + static_cast<double>(firstNs) * 4.0, 0, 0, 0));

                TextBlock marker;
                marker.Text(isBullet ? L"\u2022" : trimmed.substr(0, numDot + 1));
                marker.FontSize(13.5);
                marker.Foreground(MakeSolidBrush(255, 90, 96, 108));
                marker.Margin(ThicknessHelper::FromLengths(0, 0, 8, 0));
                Grid::SetColumn(marker, 0);
                row.Children().Append(marker);

                RichTextBlock rtb;
                rtb.FontSize(13.5);
                rtb.LineHeight(21);
                rtb.Foreground(MakeSolidBrush(255, 36, 41, 47));
                rtb.TextWrapping(TextWrapping::Wrap);
                rtb.IsTextSelectionEnabled(true);
                Paragraph p;
                AppendInlineMarkdown(p, isBullet ? trimmed.substr(2) : trimmed.substr(numDot + 2));
                rtb.Blocks().Append(p);
                Grid::SetColumn(rtb, 1);
                row.Children().Append(rtb);

                doc.Children().Append(row);
                ++idx;
                continue;
            }

            // Regular paragraph
            RichTextBlock rtb;
            rtb.FontSize(13.5);
            rtb.LineHeight(21);
            rtb.Foreground(MakeSolidBrush(255, 36, 41, 47));
            rtb.TextWrapping(TextWrapping::Wrap);
            rtb.IsTextSelectionEnabled(true);
            Paragraph p;
            AppendInlineMarkdown(p, trimmed);
            rtb.Blocks().Append(p);
            doc.Children().Append(rtb);
            ++idx;
        }

        card.Child(doc);
        stack.Children().Append(card);
    }

    winrt::fire_and_forget QuickLookWindow::LoadPdfAsync(std::wstring filePath, uint64_t gen)
    {
        auto weak = get_weak();
        DocumentContentStack().Children().Clear();
        {
            TextBlock loading;
            loading.Text(::FounderCore::I18n::HTr(L"正在渲染 PDF 页面...", L"Rendering PDF pages..."));
            loading.HorizontalAlignment(HorizontalAlignment::Center);
            loading.Margin({ 0, 48, 0, 0 });
            loading.Opacity(0.65);
            DocumentContentStack().Children().Append(loading);
        }

        try
        {
            auto file = co_await Windows::Storage::StorageFile::GetFileFromPathAsync(filePath);
            auto pdf = co_await Windows::Data::Pdf::PdfDocument::LoadFromFileAsync(file);
            auto strong = weak.get();
            if (!strong || !strong->m_isOpen || strong->m_loadGeneration != gen) co_return;

            strong->DocumentContentStack().Children().Clear();
            uint32_t totalPages = pdf.PageCount();
            uint32_t renderCount = std::min<uint32_t>(totalPages, 20u);

            for (uint32_t i = 0; i < renderCount; ++i)
            {
                if (!strong->m_isOpen || strong->m_loadGeneration != gen) co_return;
                auto page = pdf.GetPage(i);
                auto pageSize = page.Size();
                Windows::Data::Pdf::PdfPageRenderOptions opts;
                double scale = (pageSize.Width > 1.0) ? std::clamp(1120.0 / pageSize.Width, 1.0, 2.2) : 1.5;
                opts.DestinationWidth(static_cast<uint32_t>(pageSize.Width * scale));
                opts.DestinationHeight(static_cast<uint32_t>(pageSize.Height * scale));
                opts.BackgroundColor(Windows::UI::Colors::White());

                Windows::Storage::Streams::InMemoryRandomAccessStream stream;
                co_await page.RenderToStreamAsync(stream, opts);
                if (!strong->m_isOpen || strong->m_loadGeneration != gen) co_return;

                stream.Seek(0);
                BitmapImage bmp;
                co_await bmp.SetSourceAsync(stream);
                if (!strong->m_isOpen || strong->m_loadGeneration != gen) co_return;

                Border card;
                card.Background(MakeBrush(255, 255, 255, 255));
                card.BorderBrush(MakeBrush(28, 0, 0, 0));
                card.BorderThickness({ 1, 1, 1, 1 });
                card.CornerRadius({ 6, 6, 6, 6 });
                card.HorizontalAlignment(HorizontalAlignment::Center);
                card.MaxWidth(820);

                Image img;
                img.Source(bmp);
                img.Stretch(Stretch::Uniform);
                card.Child(img);

                strong->DocumentContentStack().Children().Append(card);
            }

            if (totalPages > renderCount)
            {
                TextBlock more;
                more.Text(::FounderCore::I18n::IsChinese() ? (L"已显示前 " + std::to_wstring(renderCount) + L" 页（共 " + std::to_wstring(totalPages) + L" 页）") : (L"Showing first " + std::to_wstring(renderCount) + L" of " + std::to_wstring(totalPages) + L" pages"));
                more.HorizontalAlignment(HorizontalAlignment::Center);
                more.FontSize(12);
                more.Opacity(0.6);
                strong->DocumentContentStack().Children().Append(more);
            }
        }
        catch (...)
        {
            if (auto strong = weak.get())
            {
                if (strong->m_isOpen && strong->m_loadGeneration == gen)
                {
                    strong->DocumentContentStack().Children().Clear();
                    TextBlock err;
                    err.Text(::FounderCore::I18n::HTr(L"无法预览此 PDF 文档", L"This PDF document cannot be previewed"));
                    err.HorizontalAlignment(HorizontalAlignment::Center);
                    err.Margin({ 0, 48, 0, 0 });
                    err.Opacity(0.7);
                    strong->DocumentContentStack().Children().Append(err);
                }
            }
        }
    }

    void QuickLookWindow::LoadDocxAsync(std::wstring filePath, uint64_t gen)
    {
        DocumentContentStack().Children().Clear();
        {
            TextBlock loading;
            loading.Text(::FounderCore::I18n::HTr(L"正在加载 Word 文档...", L"Loading Word document..."));
            loading.HorizontalAlignment(HorizontalAlignment::Center);
            loading.Margin({ 0, 48, 0, 0 });
            loading.Opacity(0.65);
            DocumentContentStack().Children().Append(loading);
        }

        auto dq = DispatcherQueue();
        auto weak = get_weak();
        std::thread([weak, dq, filePath, gen]()
        {
            auto doc = ::FounderCore::OfficePreviewParser::ParseDocx(filePath);
            dq.TryEnqueue([weak, doc = std::move(doc), gen]()
            {
                auto strong = weak.get();
                if (!strong || !strong->m_isOpen || strong->m_loadGeneration != gen) return;

                strong->DocumentContentStack().Children().Clear();

                Border pageCard;
                pageCard.Background(MakeBrush(255, 255, 255, 255));
                pageCard.BorderBrush(MakeBrush(28, 0, 0, 0));
                pageCard.BorderThickness({ 1, 1, 1, 1 });
                pageCard.CornerRadius({ 8, 8, 8, 8 });
                pageCard.Padding({ 36, 32, 36, 36 });
                pageCard.MaxWidth(780);
                pageCard.HorizontalAlignment(HorizontalAlignment::Stretch);

                StackPanel pageBody;
                pageBody.Spacing(10);

                auto darkText = MakeBrush(255, 28, 28, 30);
                auto subtleBorder = MakeBrush(45, 0, 0, 0);
                auto headerBg = MakeBrush(255, 244, 245, 247);

                if (!doc.ok || doc.blocks.empty())
                {
                    TextBlock empty;
                    empty.Text(doc.ok ? ::FounderCore::I18n::HTr(L"(空白 Word 文档)", L"(Empty Word document)") : ::FounderCore::I18n::HTr(L"无法解析此 Word 文档", L"This Word document cannot be parsed"));
                    empty.Foreground(darkText);
                    empty.Opacity(0.65);
                    pageBody.Children().Append(empty);
                }
                else
                {
                    for (auto const& blk : doc.blocks)
                    {
                        if (blk.kind == ::FounderCore::DocxBlock::Kind::Table)
                        {
                            size_t cols = 0;
                            for (auto const& r : blk.tableRows) cols = std::max(cols, r.size());
                            if (cols == 0) continue;

                            Border tblWrap;
                            tblWrap.BorderBrush(subtleBorder);
                            tblWrap.BorderThickness({ 1, 1, 0, 0 });
                            tblWrap.CornerRadius({ 4, 4, 4, 4 });
                            tblWrap.Margin({ 0, 6, 0, 6 });

                            Grid grid;
                            for (size_t c = 0; c < cols; ++c)
                            {
                                ColumnDefinition cd;
                                cd.Width(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
                                grid.ColumnDefinitions().Append(cd);
                            }
                            for (size_t r = 0; r < blk.tableRows.size(); ++r)
                            {
                                RowDefinition rd;
                                rd.Height(GridLengthHelper::Auto());
                                grid.RowDefinitions().Append(rd);

                                for (size_t c = 0; c < cols; ++c)
                                {
                                    Border cell;
                                    cell.BorderBrush(subtleBorder);
                                    cell.BorderThickness({ 0, 0, 1, 1 });
                                    cell.Padding({ 8, 5, 8, 5 });
                                    if (r == 0) cell.Background(headerBg);

                                    TextBlock tb;
                                    tb.Text(c < blk.tableRows[r].size() ? blk.tableRows[r][c] : L"");
                                    tb.Foreground(darkText);
                                    tb.FontSize(12.5);
                                    tb.TextWrapping(TextWrapping::Wrap);
                                    if (r == 0) tb.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
                                    cell.Child(tb);

                                    Grid::SetRow(cell, static_cast<int32_t>(r));
                                    Grid::SetColumn(cell, static_cast<int32_t>(c));
                                    grid.Children().Append(cell);
                                }
                            }
                            tblWrap.Child(grid);
                            pageBody.Children().Append(tblWrap);
                        }
                        else
                        {
                            TextBlock tb;
                            tb.Text(blk.text);
                            tb.Foreground(darkText);
                            tb.TextWrapping(TextWrapping::Wrap);
                            tb.IsTextSelectionEnabled(true);
                            if (blk.kind == ::FounderCore::DocxBlock::Kind::Heading1)
                            {
                                tb.FontSize(22);
                                tb.FontWeight(Microsoft::UI::Text::FontWeights::Bold());
                                tb.Margin({ 0, 8, 0, 4 });
                            }
                            else if (blk.kind == ::FounderCore::DocxBlock::Kind::Heading2)
                            {
                                tb.FontSize(17);
                                tb.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
                                tb.Margin({ 0, 6, 0, 2 });
                            }
                            else if (blk.kind == ::FounderCore::DocxBlock::Kind::Heading3)
                            {
                                tb.FontSize(14.5);
                                tb.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
                                tb.Margin({ 0, 4, 0, 0 });
                            }
                            else
                            {
                                tb.FontSize(13.5);
                                tb.LineHeight(22);
                            }
                            pageBody.Children().Append(tb);
                        }
                    }
                }

                pageCard.Child(pageBody);
                strong->DocumentContentStack().Children().Append(pageCard);
            });
        }).detach();
    }

    void QuickLookWindow::LoadSpreadsheetAsync(std::wstring filePath, std::wstring ext, uint64_t gen)
    {
        SpreadsheetHostStack().Children().Clear();
        {
            TextBlock loading;
            loading.Text(::FounderCore::I18n::HTr(L"正在加载电子表格...", L"Loading spreadsheet..."));
            loading.Margin({ 12, 24, 0, 0 });
            loading.Opacity(0.65);
            SpreadsheetHostStack().Children().Append(loading);
        }

        auto dq = DispatcherQueue();
        auto weak = get_weak();
        std::thread([weak, dq, filePath, ext, gen]()
        {
            ::FounderCore::SpreadsheetData sheet;
            if (ext == L".xlsx")
                sheet = ::FounderCore::OfficePreviewParser::ParseXlsx(filePath, 200, 30);
            else
                sheet = ::FounderCore::OfficePreviewParser::ParseCsv(filePath, ext == L".tsv" ? L'\t' : L',', 200, 30);

            dq.TryEnqueue([weak, sheet = std::move(sheet), gen]()
            {
                auto strong = weak.get();
                if (!strong || !strong->m_isOpen || strong->m_loadGeneration != gen) return;

                strong->SpreadsheetHostStack().Children().Clear();

                if (!sheet.ok || sheet.rows.empty() || sheet.maxCols == 0)
                {
                    TextBlock empty;
                    empty.Text(sheet.ok ? ::FounderCore::I18n::HTr(L"(空白工作表)", L"(Empty worksheet)") : ::FounderCore::I18n::HTr(L"无法解析此电子表格", L"This spreadsheet cannot be parsed"));
                    empty.Margin({ 12, 24, 0, 0 });
                    empty.Opacity(0.7);
                    strong->SpreadsheetHostStack().Children().Append(empty);
                    return;
                }

                // Sheet name header pill
                if (!sheet.sheetName.empty())
                {
                    TextBlock hdr;
                    hdr.Text(sheet.sheetName + (::FounderCore::I18n::IsChinese() ? (L"  (" + std::to_wstring(sheet.rows.size()) + L" 行 × " + std::to_wstring(sheet.maxCols) + L" 列" + (sheet.truncated ? L"，已截断预览)" : L")")) : (L"  (" + std::to_wstring(sheet.rows.size()) + L" rows x " + std::to_wstring(sheet.maxCols) + L" columns" + (sheet.truncated ? L", preview truncated)" : L")"))));
                    hdr.FontSize(12.5);
                    hdr.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
                    hdr.Opacity(0.75);
                    strong->SpreadsheetHostStack().Children().Append(hdr);
                }

                auto borderBrush = MakeBrush(38, 0, 0, 0);
                auto colHeaderBg = MakeBrush(255, 240, 242, 245);
                auto evenRowBg = MakeBrush(255, 255, 255, 255);
                auto oddRowBg = MakeBrush(255, 249, 250, 252);
                auto darkText = MakeBrush(255, 28, 28, 30);
                auto mutedText = MakeBrush(255, 110, 110, 115);

                Border tableCard;
                tableCard.BorderBrush(borderBrush);
                tableCard.BorderThickness({ 1, 1, 0, 0 });
                tableCard.CornerRadius({ 6, 6, 6, 6 });
                tableCard.Background(evenRowBg);

                Grid grid;
                // Row-number column + data columns
                {
                    ColumnDefinition rowNumCol;
                    rowNumCol.Width(GridLengthHelper::FromPixels(42));
                    grid.ColumnDefinitions().Append(rowNumCol);
                    for (size_t c = 0; c < sheet.maxCols; ++c)
                    {
                        ColumnDefinition cd;
                        cd.Width(GridLengthHelper::Auto());
                        cd.MinWidth(88);
                        cd.MaxWidth(260);
                        grid.ColumnDefinitions().Append(cd);
                    }
                }

                // Header row (A, B, C...)
                {
                    RowDefinition rd;
                    rd.Height(GridLengthHelper::Auto());
                    grid.RowDefinitions().Append(rd);

                    Border corner;
                    corner.Background(colHeaderBg);
                    corner.BorderBrush(borderBrush);
                    corner.BorderThickness({ 0, 0, 1, 1 });
                    Grid::SetRow(corner, 0);
                    Grid::SetColumn(corner, 0);
                    grid.Children().Append(corner);

                    for (size_t c = 0; c < sheet.maxCols; ++c)
                    {
                        Border hdrCell;
                        hdrCell.Background(colHeaderBg);
                        hdrCell.BorderBrush(borderBrush);
                        hdrCell.BorderThickness({ 0, 0, 1, 1 });
                        hdrCell.Padding({ 8, 4, 8, 4 });
                        TextBlock tb;
                        tb.Text(ExcelColHeader(c));
                        tb.FontSize(11.5);
                        tb.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
                        tb.Foreground(mutedText);
                        tb.HorizontalAlignment(HorizontalAlignment::Center);
                        hdrCell.Child(tb);
                        Grid::SetRow(hdrCell, 0);
                        Grid::SetColumn(hdrCell, static_cast<int32_t>(c + 1));
                        grid.Children().Append(hdrCell);
                    }
                }

                // Data rows
                for (size_t r = 0; r < sheet.rows.size(); ++r)
                {
                    RowDefinition rd;
                    rd.Height(GridLengthHelper::Auto());
                    grid.RowDefinitions().Append(rd);

                    Border numCell;
                    numCell.Background(colHeaderBg);
                    numCell.BorderBrush(borderBrush);
                    numCell.BorderThickness({ 0, 0, 1, 1 });
                    numCell.Padding({ 4, 4, 6, 4 });
                    TextBlock numTb;
                    numTb.Text(std::to_wstring(r + 1));
                    numTb.FontSize(11.5);
                    numTb.Foreground(mutedText);
                    numTb.HorizontalAlignment(HorizontalAlignment::Right);
                    numCell.Child(numTb);
                    Grid::SetRow(numCell, static_cast<int32_t>(r + 1));
                    Grid::SetColumn(numCell, 0);
                    grid.Children().Append(numCell);

                    auto rowBg = (r % 2 == 0) ? evenRowBg : oddRowBg;
                    for (size_t c = 0; c < sheet.maxCols; ++c)
                    {
                        Border cell;
                        cell.Background(rowBg);
                        cell.BorderBrush(borderBrush);
                        cell.BorderThickness({ 0, 0, 1, 1 });
                        cell.Padding({ 8, 4, 8, 4 });
                        TextBlock tb;
                        tb.Text(c < sheet.rows[r].size() ? sheet.rows[r][c] : L"");
                        tb.FontSize(12.5);
                        tb.Foreground(darkText);
                        tb.TextTrimming(TextTrimming::CharacterEllipsis);
                        tb.MaxLines(2);
                        tb.TextWrapping(TextWrapping::Wrap);
                        if (r == 0) tb.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
                        cell.Child(tb);
                        Grid::SetRow(cell, static_cast<int32_t>(r + 1));
                        Grid::SetColumn(cell, static_cast<int32_t>(c + 1));
                        grid.Children().Append(cell);
                    }
                }

                tableCard.Child(grid);
                strong->SpreadsheetHostStack().Children().Append(tableCard);
            });
        }).detach();
    }

    void QuickLookWindow::LoadPptxAsync(std::wstring filePath, uint64_t gen)
    {
        DocumentContentStack().Children().Clear();
        {
            TextBlock loading;
            loading.Text(::FounderCore::I18n::HTr(L"正在加载 PowerPoint 演示文稿...", L"Loading PowerPoint presentation..."));
            loading.HorizontalAlignment(HorizontalAlignment::Center);
            loading.Margin({ 0, 48, 0, 0 });
            loading.Opacity(0.65);
            DocumentContentStack().Children().Append(loading);
        }

        auto dq = DispatcherQueue();
        auto weak = get_weak();
        std::thread([weak, dq, filePath, gen]()
        {
            auto pres = ::FounderCore::OfficePreviewParser::ParsePptx(filePath, 40);
            dq.TryEnqueue([weak, pres = std::move(pres), gen]()
            {
                auto strong = weak.get();
                if (!strong || !strong->m_isOpen || strong->m_loadGeneration != gen) return;

                strong->DocumentContentStack().Children().Clear();

                auto darkText = MakeBrush(255, 28, 28, 30);
                auto mutedText = MakeBrush(255, 110, 110, 118);

                if (!pres.ok || pres.slides.empty())
                {
                    TextBlock empty;
                    empty.Text(pres.ok ? ::FounderCore::I18n::HTr(L"(空白演示文稿)", L"(Empty presentation)") : ::FounderCore::I18n::HTr(L"无法解析此 PowerPoint 文件", L"This PowerPoint file cannot be parsed"));
                    empty.HorizontalAlignment(HorizontalAlignment::Center);
                    empty.Margin({ 0, 48, 0, 0 });
                    empty.Opacity(0.7);
                    strong->DocumentContentStack().Children().Append(empty);
                    return;
                }

                for (auto const& slide : pres.slides)
                {
                    Border card;
                    card.Background(MakeBrush(255, 255, 255, 255));
                    card.BorderBrush(MakeBrush(30, 0, 0, 0));
                    card.BorderThickness({ 1, 1, 1, 1 });
                    card.CornerRadius({ 8, 8, 8, 8 });
                    card.Padding({ 32, 24, 32, 28 });
                    card.MaxWidth(780);
                    card.MinHeight(380);
                    card.HorizontalAlignment(HorizontalAlignment::Stretch);

                    Grid slideGrid;
                    RowDefinition r0, r1;
                    r0.Height(GridLengthHelper::Auto());
                    r1.Height(GridLengthHelper::FromValueAndType(1.0, GridUnitType::Star));
                    slideGrid.RowDefinitions().Append(r0);
                    slideGrid.RowDefinitions().Append(r1);

                    TextBlock badge;
                    badge.Text((::FounderCore::I18n::IsChinese() ? L"幻灯片 " : L"Slide ") + std::to_wstring(slide.index));
                    badge.FontSize(11.5);
                    badge.Foreground(mutedText);
                    badge.Margin({ 0, 0, 0, 12 });
                    Grid::SetRow(badge, 0);
                    slideGrid.Children().Append(badge);

                    StackPanel body;
                    body.Spacing(10);
                    body.VerticalAlignment(VerticalAlignment::Center);

                    if (!slide.title.empty())
                    {
                        TextBlock titleTb;
                        titleTb.Text(slide.title);
                        titleTb.FontSize(22);
                        titleTb.FontWeight(Microsoft::UI::Text::FontWeights::Bold());
                        titleTb.Foreground(darkText);
                        titleTb.TextWrapping(TextWrapping::Wrap);
                        titleTb.IsTextSelectionEnabled(true);
                        body.Children().Append(titleTb);
                    }

                    for (auto const& b : slide.bullets)
                    {
                        TextBlock bulletTb;
                        bulletTb.Text(L"• " + b);
                        bulletTb.FontSize(14);
                        bulletTb.LineHeight(22);
                        bulletTb.Foreground(darkText);
                        bulletTb.TextWrapping(TextWrapping::Wrap);
                        bulletTb.IsTextSelectionEnabled(true);
                        body.Children().Append(bulletTb);
                    }

                    if (slide.title.empty() && slide.bullets.empty())
                    {
                        TextBlock noText;
                        noText.Text(::FounderCore::I18n::HTr(L"(此幻灯片仅包含图形或媒体)", L"(This slide contains only graphics or media)"));
                        noText.FontSize(13);
                        noText.Foreground(mutedText);
                        noText.HorizontalAlignment(HorizontalAlignment::Center);
                        body.Children().Append(noText);
                    }

                    Grid::SetRow(body, 1);
                    slideGrid.Children().Append(body);

                    card.Child(slideGrid);
                    strong->DocumentContentStack().Children().Append(card);
                }
            });
        }).detach();
    }

    void QuickLookWindow::LoadPathContent(std::wstring const& filePath, bool resizeWindow)
    {
        CancelFolderStats();
        StopMedia();

        m_filePath = filePath;
        uint64_t gen = ++m_loadGeneration;

        auto info = ::FounderCore::FileSystemService::GetDetailedInfo(filePath);
        m_isDirectory = info.isDirectory;

        // If this is a file inside a .zip archive, extract on-demand to deterministic temp cache and preview it
        if (!m_isDirectory && ::FounderCore::ZipService::IsZipVirtualPath(filePath))
        {
            std::wstring displayName = info.name.empty() ? ::FounderCore::ZipService::GetDisplayName(filePath) : info.name;
            m_mode = ContentMode::Fallback;
            LeftActionsPanel().Visibility(Visibility::Collapsed);
            CenterTitleText().Text(displayName);
            CenterTitleText().Visibility(Visibility::Collapsed);
            Title(displayName);

            ImageScrollViewer().Visibility(Visibility::Collapsed);
            MediaHostGrid().Visibility(Visibility::Collapsed);
            TextScrollViewer().Visibility(Visibility::Collapsed);
            DocumentScrollViewer().Visibility(Visibility::Collapsed);
            SpreadsheetScrollViewer().Visibility(Visibility::Collapsed);
            FallbackCardPanel().Visibility(Visibility::Visible);

            if (resizeWindow) PositionAndSizeWindow(520.0f, 270.0f, 460.0f, 240.0f);
            FallbackTitleText().Text(displayName);
            FallbackLine1Text().Text(::FounderCore::I18n::HTr(L"正在提取预览...", L"Extracting preview..."));
            FallbackLine2Text().Visibility(Visibility::Collapsed);
            if (auto thumb = ::FounderCore::ThumbnailCache::DecodeShellThumbnail(filePath, 256, false, 0))
                FallbackIconImage().Source(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*thumb));
            else
                FallbackIconImage().Source(nullptr);

            auto dq = DispatcherQueue();
            std::wstring zipVirtualPath = filePath;
            std::thread([this, zipVirtualPath, dq, gen, resizeWindow]()
            {
                std::wstring extractedPath;
                std::wstring err;
                bool ok = ::FounderCore::ZipService::ExtractEntryToTempCache(zipVirtualPath, extractedPath, &err);
                dq.TryEnqueue([this, ok, extractedPath, err, gen, resizeWindow]()
                {
                    if (!m_isOpen || m_loadGeneration != gen) return;
                    if (ok && !extractedPath.empty())
                    {
                        LoadPathContent(extractedPath, resizeWindow);
                    }
                    else
                    {
                        FallbackLine1Text().Text(err.empty()
                            ? ::FounderCore::I18n::HTr(L"无法预览此压缩文件项目。", L"Unable to preview this archive entry.")
                            : winrt::hstring(err));
                    }
                });
            }).detach();
            return;
        }
        std::wstring ext = ToLowerExt(filePath);
        std::wstring fileName = info.name.empty() ? std::filesystem::path(filePath).filename().wstring() : info.name;
        if (fileName.empty()) fileName = filePath;

        // Classify content mode
        if (m_isDirectory)
            m_mode = ContentMode::Folder;
        else if (IsImageExt(ext))
            m_mode = ContentMode::Image;
        else if (IsMediaExt(ext))
            m_mode = ContentMode::Media;
        else if (IsMarkdownExt(ext))
            m_mode = ContentMode::Markdown;
        else if (IsPdfExt(ext))
            m_mode = ContentMode::Pdf;
        else if (IsDocxExt(ext))
            m_mode = ContentMode::Docx;
        else if (IsSpreadsheetExt(ext))
            m_mode = ContentMode::Spreadsheet;
        else if (IsPptxExt(ext))
            m_mode = ContentMode::Pptx;
        else if (IsTextFile(ext, fileName))
            m_mode = ContentMode::Text;
        else
            m_mode = ContentMode::Fallback;

        bool isCompactCard = (m_mode == ContentMode::Folder || m_mode == ContentMode::Fallback);
        bool showTopTitle = !isCompactCard;

        // Top Bar Left Actions: files get "通过 <App> 打开" + Share; folders hide both
        if (m_isDirectory)
        {
            LeftActionsPanel().Visibility(Visibility::Collapsed);
        }
        else
        {
            std::wstring openLabel = info.defaultAppName.empty()
                ? ::FounderCore::I18n::Tr(L"打开", L"Open")
                : (::FounderCore::I18n::IsChinese() ? (L"通过 " + info.defaultAppName + L" 打开") : (L"Open with " + info.defaultAppName));
            OpenWithButtonText().Text(openLabel);
            LeftActionsPanel().Visibility(Visibility::Visible);
        }

        // Top Bar Center Title: visible for previewable files, Collapsed for folders & fallback cards
        CenterTitleText().Text(fileName);
        CenterTitleText().Visibility(showTopTitle ? Visibility::Visible : Visibility::Collapsed);
        Title(fileName);

        // Hide all content panels first
        ImageScrollViewer().Visibility(Visibility::Collapsed);
        MediaHostGrid().Visibility(Visibility::Collapsed);
        TextScrollViewer().Visibility(Visibility::Collapsed);
        DocumentScrollViewer().Visibility(Visibility::Collapsed);
        SpreadsheetScrollViewer().Visibility(Visibility::Collapsed);
        FallbackCardPanel().Visibility(Visibility::Collapsed);

        if (m_mode == ContentMode::Image)
        {
            if (resizeWindow)
            {
                HWND hwnd = GetHwnd();
                float dpiScale = static_cast<float>(hwnd ? GetDpiForWindow(hwnd) : 96) / 96.0f;
                UINT imgW = 0, imgH = 0;
                if (TryGetImagePixelSize(filePath, imgW, imgH))
                {
                    HMONITOR hMon = MonitorFromWindow((m_ownerHwnd && IsWindow(m_ownerHwnd)) ? m_ownerHwnd : hwnd, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{ sizeof(MONITORINFO) };
                    GetMonitorInfoW(hMon, &mi);
                    float maxContentW = static_cast<float>(mi.rcWork.right - mi.rcWork.left) * 0.76f / dpiScale - 24.0f;
                    float maxContentH = static_cast<float>(mi.rcWork.bottom - mi.rcWork.top) * 0.76f / dpiScale - 60.0f;

                    // 1:1 pt rendering: scale down uniformly preserving aspect ratio if larger than screen budget
                    float dipW = static_cast<float>(imgW) / dpiScale;
                    float dipH = static_cast<float>(imgH) / dpiScale;
                    float fit = std::min(1.0f, std::min(maxContentW / dipW, maxContentH / dipH));
                    PositionAndSizeWindow(dipW * fit + 24.0f, dipH * fit + 60.0f, 460.0f, 340.0f);
                }
                else
                {
                    PositionAndSizeWindow(680.0f, 520.0f, 460.0f, 340.0f);
                }
            }

            ImageScrollViewer().Visibility(Visibility::Visible);
            ImageScrollViewer().ChangeView(nullptr, nullptr, 1.0f, true);
            UpdateImageFitBounds();
            try
            {
                BitmapImage bmp;
                bmp.UriSource(Uri(FilePathToUri(filePath)));
                PreviewImage().Source(bmp);
            }
            catch (...)
            {
                if (auto thumb = ::FounderCore::ThumbnailCache::DecodeShellThumbnail(filePath, 512, false, 0))
                    PreviewImage().Source(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*thumb));
            }
        }
        else if (m_mode == ContentMode::Media)
        {
            m_isVideoMedia = IsVideoExt(ext);
            m_videoNaturalW = 0.0;
            m_videoNaturalH = 0.0;
            if (resizeWindow)
            {
                if (m_isVideoMedia)
                    PositionAndSizeWindow(700.0f, 454.0f, 480.0f, 320.0f);
                else
                    PositionAndSizeWindow(520.0f, 220.0f, 460.0f, 200.0f);
            }
            MediaHostGrid().Visibility(Visibility::Visible);
            UpdateVideoFitBounds();
            try
            {
                auto mediaSource = Windows::Media::Core::MediaSource::CreateFromUri(Uri(FilePathToUri(filePath)));
                PreviewMediaPlayer().Source(mediaSource);
                if (m_isVideoMedia)
                {
                    if (auto player = PreviewMediaPlayer().MediaPlayer())
                    {
                        auto dq = DispatcherQueue();
                        m_mediaOpenedToken = player.MediaOpened([this, dq, gen, resizeWindow](Windows::Media::Playback::MediaPlayer const& mp, IInspectable const&)
                        {
                            uint32_t nw = 0, nh = 0;
                            try
                            {
                                if (auto ps = mp.PlaybackSession())
                                {
                                    nw = ps.NaturalVideoWidth();
                                    nh = ps.NaturalVideoHeight();
                                }
                            }
                            catch (...) {}
                            if (nw > 0 && nh > 0)
                            {
                                dq.TryEnqueue([this, nw, nh, gen, resizeWindow]()
                                {
                                    if (!m_isOpen || m_loadGeneration != gen || m_mode != ContentMode::Media) return;
                                    ApplyVideoDimensions(nw, nh, resizeWindow);
                                });
                            }
                        });
                    }
                }
            }
            catch (...) {}
            if (m_isVideoMedia)
                LoadVideoDimensionsAsync(filePath, gen);
        }
        else if (m_mode == ContentMode::Markdown)
        {
            if (resizeWindow) PositionAndSizeWindow(700.0f, 560.0f, 480.0f, 360.0f);
            DocumentScrollViewer().Visibility(Visibility::Visible);
            DocumentScrollViewer().ChangeView(0.0, 0.0, 1.0f, true);
            LoadMarkdownContent(filePath);
        }
        else if (m_mode == ContentMode::Text)
        {
            if (resizeWindow) PositionAndSizeWindow(700.0f, 540.0f, 480.0f, 360.0f);
            TextScrollViewer().Visibility(Visibility::Visible);
            PreviewTextBlock().Text(ReadTextPreview(filePath));
            TextScrollViewer().ChangeView(0.0, 0.0, 1.0f, true);
        }
        else if (m_mode == ContentMode::Pdf)
        {
            if (resizeWindow) PositionAndSizeWindow(700.0f, 600.0f, 480.0f, 380.0f);
            DocumentScrollViewer().Visibility(Visibility::Visible);
            DocumentScrollViewer().ChangeView(0.0, 0.0, 1.0f, true);
            LoadPdfAsync(filePath, gen);
        }
        else if (m_mode == ContentMode::Docx)
        {
            if (resizeWindow) PositionAndSizeWindow(700.0f, 580.0f, 480.0f, 380.0f);
            DocumentScrollViewer().Visibility(Visibility::Visible);
            DocumentScrollViewer().ChangeView(0.0, 0.0, 1.0f, true);
            LoadDocxAsync(filePath, gen);
        }
        else if (m_mode == ContentMode::Spreadsheet)
        {
            if (resizeWindow) PositionAndSizeWindow(740.0f, 520.0f, 480.0f, 360.0f);
            SpreadsheetScrollViewer().Visibility(Visibility::Visible);
            SpreadsheetScrollViewer().ChangeView(0.0, 0.0, 1.0f, true);
            LoadSpreadsheetAsync(filePath, ext, gen);
        }
        else if (m_mode == ContentMode::Pptx)
        {
            if (resizeWindow) PositionAndSizeWindow(720.0f, 540.0f, 480.0f, 360.0f);
            DocumentScrollViewer().Visibility(Visibility::Visible);
            DocumentScrollViewer().ChangeView(0.0, 0.0, 1.0f, true);
            LoadPptxAsync(filePath, gen);
        }
        else
        {
            // Folder or Non-Previewable Fallback Card (compact, transparent Mica behind icon)
            if (resizeWindow) PositionAndSizeWindow(520.0f, 270.0f, 460.0f, 240.0f);
            FallbackCardPanel().Visibility(Visibility::Visible);
            FallbackTitleText().Text(fileName);

            std::wstring modLine = info.modifiedText.empty()
                ? L""
                : (::FounderCore::I18n::Tr(L"上次修改时间：", L"Modified: ") + info.modifiedText);
            FallbackLine2Text().Text(modLine);
            FallbackLine2Text().Visibility(modLine.empty() ? Visibility::Collapsed : Visibility::Visible);

            // Use ThumbnailCache::DecodeShellThumbnail for true transparent alpha (NO white square!)
            if (auto thumb = ::FounderCore::ThumbnailCache::DecodeShellThumbnail(filePath, 256, m_isDirectory, 0))
                FallbackIconImage().Source(::FounderCore::ThumbnailCache::CreateImageSourceOnUIThread(*thumb));
            else
                FallbackIconImage().Source(nullptr);

            if (m_mode == ContentMode::Folder)
            {
                FallbackLine1Text().Text(::FounderCore::I18n::HTr(L"正在计算大小...", L"Calculating size..."));
                auto cancel = std::make_shared<std::atomic<bool>>(false);
                m_statsCancel = cancel;
                auto dq = DispatcherQueue();
                std::wstring pathCopy = filePath;
                std::thread([this, pathCopy, cancel, dq, gen]()
                {
                    uint64_t bytes = 0;
                    uint64_t count = 0;
                    ::FounderCore::FileSystemService::ComputeFolderStats(pathCopy, *cancel, bytes, count);
                    if (cancel->load()) return;
                    std::wstring summary = ::FounderCore::FileSystemService::FormatSize(bytes) + (::FounderCore::I18n::IsChinese() ? L"，" : L", ") + ::FounderCore::I18n::FormatItemsCount(static_cast<int>(count));
                    dq.TryEnqueue([this, summary, gen]()
                    {
                        if (m_isOpen && m_loadGeneration == gen)
                            FallbackLine1Text().Text(summary);
                    });
                }).detach();
            }
            else
            {
                std::wstring kind = info.kind.empty() ? ::FounderCore::I18n::Tr(L"文件", L"File") : info.kind;
                std::wstring sizeStr = info.sizeText.empty() ? ::FounderCore::FileSystemService::FormatSize(info.sizeBytes) : info.sizeText;
                FallbackLine1Text().Text(kind + (::FounderCore::I18n::IsChinese() ? L"，" : L", ") + sizeStr);
            }
        }
    }

    void QuickLookWindow::OnOpenWithClick(IInspectable const&, RoutedEventArgs const&)
    {
        std::wstring p = m_filePath;
        HideQuickLook();
        if (!p.empty())
            ::FounderCore::FileSystemService::OpenItem(p);
    }

    void QuickLookWindow::OnShareClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (!m_filePath.empty())
            ::FounderCore::FileSystemService::CopyPathsToClipboard({ m_filePath }, false);
    }

    void QuickLookWindow::OnMaximizeCaptionClick(IInspectable const&, RoutedEventArgs const&)
    {
        if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>())
        {
            if (presenter.State() == OverlappedPresenterState::Maximized)
                presenter.Restore();
            else
                presenter.Maximize();
            UpdateMaximizeGlyph();
        }
    }

    void QuickLookWindow::OnCloseCaptionClick(IInspectable const&, RoutedEventArgs const&)
    {
        HideQuickLook();
    }

    void QuickLookWindow::OnTitleBarPointerPressed(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        auto pt = e.GetCurrentPoint(TitleBarDragArea());
        if (pt.Properties().IsLeftButtonPressed())
        {
            if (HWND hwnd = GetHwnd())
            {
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                e.Handled(true);
            }
        }
    }

    void QuickLookWindow::OnTitleBarDoubleTapped(IInspectable const&, DoubleTappedRoutedEventArgs const&)
    {
        OnMaximizeCaptionClick(nullptr, nullptr);
    }

    void QuickLookWindow::OnImageViewerSizeChanged(IInspectable const&, SizeChangedEventArgs const&)
    {
        UpdateImageFitBounds();
    }

    void QuickLookWindow::OnImageDoubleTapped(IInspectable const&, DoubleTappedRoutedEventArgs const&)
    {
        ImageScrollViewer().ChangeView(nullptr, nullptr, 1.0f);
    }

    void QuickLookWindow::OnImagePointerWheelChanged(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (!ctrl) return;

        auto pt = e.GetCurrentPoint(ImageScrollViewer());
        int delta = pt.Properties().MouseWheelDelta();
        float cur = ImageScrollViewer().ZoomFactor();
        float next = std::clamp(delta > 0 ? cur * 1.15f : cur / 1.15f, 0.5f, 8.0f);
        ImageScrollViewer().ChangeView(nullptr, nullptr, next);
        e.Handled(true);
    }

    void QuickLookWindow::OnRootPreviewKeyDown(IInspectable const&, KeyRoutedEventArgs const& e)
    {
        auto key = e.Key();
        if (key == VirtualKey::Space || key == VirtualKey::Escape)
        {
            e.Handled(true);
            HideQuickLook();
            return;
        }
        if (key == VirtualKey::Enter && !m_isDirectory)
        {
            e.Handled(true);
            std::wstring p = m_filePath;
            HideQuickLook();
            ::FounderCore::FileSystemService::OpenItem(p);
            return;
        }
        bool isScrollableDoc = (m_mode == ContentMode::Text || m_mode == ContentMode::Markdown ||
                                m_mode == ContentMode::Pdf || m_mode == ContentMode::Docx ||
                                m_mode == ContentMode::Spreadsheet || m_mode == ContentMode::Pptx);
        if (key == VirtualKey::Left || (key == VirtualKey::Up && !isScrollableDoc))
        {
            if (m_onStep)
            {
                e.Handled(true);
                m_onStep(-1);
            }
            return;
        }
        if (key == VirtualKey::Right || (key == VirtualKey::Down && !isScrollableDoc))
        {
            if (m_onStep)
            {
                e.Handled(true);
                m_onStep(1);
            }
            return;
        }
    }

    void QuickLookWindow::ApplyLocalization()
    {
        Title(::FounderCore::I18n::HTr(L"快速查看", L"Quick Look"));
        if (auto btn = ShareButton()) ToolTipService::SetToolTip(btn, box_value(::FounderCore::I18n::HTr(L"共享", L"Share")));
        if (auto btn = CloseCaptionBtn()) ToolTipService::SetToolTip(btn, box_value(::FounderCore::I18n::HTr(L"关闭", L"Close")));
        if (auto tb = OpenWithButtonText()) tb.Text(::FounderCore::I18n::HTr(L"打开", L"Open"));
        if (auto btn = MaximizeCaptionBtn()) ToolTipService::SetToolTip(btn, box_value(::FounderCore::I18n::HTr(L"最大化", L"Maximize")));
        if (!m_filePath.empty() && m_isOpen) LoadPathContent(m_filePath, false);
    }
}
