#include "pch.h"
#include "PreviewHost.h"

namespace FounderCore
{
    namespace
    {
        std::wstring ToLower(std::wstring s)
        {
            std::transform(s.begin(), s.end(), s.begin(), ::towlower);
            return s;
        }

        std::wstring Utf8ToWide(std::string const& s)
        {
            if (s.empty()) return {};
            int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
            std::wstring w(len, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), len);
            return w;
        }

        std::wstring ReadTextFileLimited(std::wstring const& path, size_t maxBytes = 512 * 1024)
        {
            std::ifstream f(std::filesystem::path(path), std::ios::binary);
            if (!f.is_open()) return L"(无法读取文件内容)";
            std::string buf(maxBytes, '\0');
            f.read(buf.data(), static_cast<std::streamsize>(maxBytes));
            buf.resize(static_cast<size_t>(f.gcount()));
            // Strip UTF-8 BOM
            if (buf.size() >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF)
                buf.erase(0, 3);
            return Utf8ToWide(buf);
        }

        std::wstring HtmlEscape(std::wstring const& s)
        {
            std::wstring out;
            out.reserve(s.size() + 32);
            for (wchar_t c : s)
            {
                switch (c)
                {
                case L'&': out += L"&amp;"; break;
                case L'<': out += L"&lt;"; break;
                case L'>': out += L"&gt;"; break;
                case L'"': out += L"&quot;"; break;
                default: out.push_back(c); break;
                }
            }
            return out;
        }

        std::wstring CommonHtmlHeader(std::wstring const& title)
        {
            return L"<!DOCTYPE html><html><head><meta charset='utf-8'><title>" + HtmlEscape(title) + L"</title>"
                   L"<style>"
                   L"body{font-family:'Segoe UI Variable','Microsoft YaHei UI',sans-serif;margin:28px 34px;color:#1d1d1f;background:#ffffff;line-height:1.68;font-size:15px;}"
                   L"h1{font-size:26px;font-weight:700;border-bottom:1px solid #e5e5ea;padding-bottom:10px;margin-top:0;}"
                   L"h2{font-size:20px;font-weight:600;border-bottom:1px solid #efeff4;padding-bottom:6px;margin-top:24px;}"
                   L"h3{font-size:17px;font-weight:600;margin-top:18px;}"
                   L"table{border-collapse:collapse;margin:14px 0;width:100%;font-size:14px;}"
                   L"th,td{border:1px solid #d1d1d6;padding:8px 12px;text-align:left;}"
                   L"th{background:#f5f5f7;font-weight:600;}"
                   L"tr:nth-child(even){background:#fafafa;}"
                   L"pre{background:#f5f5f7;padding:14px 16px;border-radius:8px;overflow:auto;font-family:'Cascadia Code','Consolas',monospace;font-size:13px;line-height:1.5;}"
                   L"code{background:#f2f2f7;padding:2px 5px;border-radius:4px;font-family:'Cascadia Code','Consolas',monospace;font-size:13px;}"
                   L"blockquote{border-left:3px solid #0a84ff;margin:10px 0;padding:4px 14px;color:#555;background:#f8f9fc;}"
                   L".badge{display:inline-block;background:#eef4ff;color:#0a66c2;padding:3px 10px;border-radius:999px;font-size:12px;margin-bottom:12px;}"
                   L"</style></head><body>";
        }
    }

    PreviewHost::~PreviewHost()
    {
        Detach();
    }

    PreviewKind PreviewHost::ClassifyFile(std::wstring const& path, bool isDirectory)
    {
        if (isDirectory) return PreviewKind::GenericFallback;
        auto ext = ToLower(std::filesystem::path(path).extension().wstring());
        if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".gif" || ext == L".bmp" || ext == L".webp" || ext == L".ico" || ext == L".tif" || ext == L".tiff")
            return PreviewKind::Image;
        if (ext == L".mp4" || ext == L".mkv" || ext == L".mov" || ext == L".avi" || ext == L".wmv" || ext == L".webm" || ext == L".mp3" || ext == L".wav" || ext == L".flac" || ext == L".m4a" || ext == L".ogg")
            return PreviewKind::VideoAudio;
        if (ext == L".pdf")
            return PreviewKind::Pdf;
        if (ext == L".md" || ext == L".markdown")
            return PreviewKind::Markdown;
        if (ext == L".csv" || ext == L".tsv")
            return PreviewKind::CsvTable;
        if (ext == L".doc" || ext == L".docx" || ext == L".ppt" || ext == L".pptx" || ext == L".xls" || ext == L".xlsx")
            return PreviewKind::OfficeNativeOrFallback;
        if (ext == L".txt" || ext == L".log" || ext == L".json" || ext == L".xml" || ext == L".xaml" || ext == L".yaml" || ext == L".yml" || ext == L".ini" || ext == L".toml" ||
            ext == L".c" || ext == L".h" || ext == L".cpp" || ext == L".hpp" || ext == L".cc" || ext == L".idl" || ext == L".swift" || ext == L".py" || ext == L".js" || ext == L".ts" ||
            ext == L".tsx" || ext == L".jsx" || ext == L".css" || ext == L".html" || ext == L".htm" || ext == L".ps1" || ext == L".sh" || ext == L".bat" || ext == L".m" || ext == L".sql" || ext == L".rs" || ext == L".go")
            return PreviewKind::CodeOrText;
        return PreviewKind::GenericFallback;
    }

    bool PreviewHost::TryAttachShellPreviewHandler(HWND parentHwnd, RECT const& bounds, std::wstring const& filePath)
    {
        Detach();
        auto ext = std::filesystem::path(filePath).extension().wstring();
        if (ext.empty()) return false;

        // Look up Shell Preview Handler CLSID ({8895b1c6-b41f-4c1c-a562-0d564250836f})
        wchar_t clsidBuf[128]{};
        DWORD len = 128;
        HRESULT hr = AssocQueryStringW(
            ASSOCF_INIT_DEFAULTTOSTAR,
            ASSOCSTR_SHELLEXTENSION,
            ext.c_str(),
            L"{8895b1c6-b41f-4c1c-a562-0d564250836f}",
            clsidBuf,
            &len);
        if (FAILED(hr) || clsidBuf[0] == L'\0') return false;

        CLSID clsid{};
        if (FAILED(CLSIDFromString(clsidBuf, &clsid))) return false;

        winrt::com_ptr<IPreviewHandler> handler;
        hr = CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER, IID_PPV_ARGS(handler.put()));
        if (FAILED(hr) || !handler) return false;

        bool initialized = false;
        if (auto initFile = handler.try_as<IInitializeWithFile>())
        {
            initialized = SUCCEEDED(initFile->Initialize(filePath.c_str(), STGM_READ));
        }
        if (!initialized)
        {
            if (auto initStream = handler.try_as<IInitializeWithStream>())
            {
                winrt::com_ptr<IStream> stm;
                if (SUCCEEDED(SHCreateStreamOnFileEx(filePath.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, stm.put())))
                {
                    if (SUCCEEDED(initStream->Initialize(stm.get(), STGM_READ)))
                    {
                        m_stream = stm;
                        initialized = true;
                    }
                }
            }
        }
        if (!initialized)
        {
            if (auto initItem = handler.try_as<IInitializeWithItem>())
            {
                winrt::com_ptr<IShellItem> item;
                if (SUCCEEDED(SHCreateItemFromParsingName(filePath.c_str(), nullptr, IID_PPV_ARGS(item.put()))))
                {
                    initialized = SUCCEEDED(initItem->Initialize(item.get(), STGM_READ));
                }
            }
        }
        if (!initialized) return false;

        m_hostHwnd = CreateWindowExW(
            0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
            bounds.left, bounds.top,
            std::max<LONG>(1, bounds.right - bounds.left),
            std::max<LONG>(1, bounds.bottom - bounds.top),
            parentHwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!m_hostHwnd) return false;

        RECT rc{ 0, 0, std::max<LONG>(1, bounds.right - bounds.left), std::max<LONG>(1, bounds.bottom - bounds.top) };
        if (FAILED(handler->SetWindow(m_hostHwnd, &rc)) || FAILED(handler->DoPreview()))
        {
            DestroyWindow(m_hostHwnd);
            m_hostHwnd = nullptr;
            return false;
        }

        m_handler = std::move(handler);
        return true;
    }

    void PreviewHost::Resize(RECT const& bounds)
    {
        if (!m_hostHwnd || !m_handler) return;
        int w = std::max<int>(1, bounds.right - bounds.left);
        int h = std::max<int>(1, bounds.bottom - bounds.top);
        SetWindowPos(m_hostHwnd, nullptr, bounds.left, bounds.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        RECT rc{ 0, 0, w, h };
        m_handler->SetRect(&rc);
    }

    void PreviewHost::Detach()
    {
        if (m_handler)
        {
            m_handler->Unload();
            m_handler = nullptr;
        }
        m_stream = nullptr;
        if (m_hostHwnd)
        {
            DestroyWindow(m_hostHwnd);
            m_hostHwnd = nullptr;
        }
    }

    std::wstring PreviewHost::BuildMarkdownHtml(std::wstring const& filePath)
    {
        auto raw = ReadTextFileLimited(filePath);
        std::wstringstream ss(raw);
        std::wstring line;
        std::wstring body;
        bool inCode = false;
        bool inTable = false;

        while (std::getline(ss, line))
        {
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            if (line.rfind(L"```", 0) == 0)
            {
                if (!inCode) { body += L"<pre><code>"; inCode = true; }
                else { body += L"</code></pre>"; inCode = false; }
                continue;
            }
            if (inCode)
            {
                body += HtmlEscape(line) + L"\n";
                continue;
            }

            // Markdown table detection
            if (!line.empty() && line.front() == L'|' && line.back() == L'|')
            {
                // Skip separator row |---|---|
                bool isSep = true;
                for (wchar_t c : line)
                    if (c != L'|' && c != L'-' && c != L':' && c != L' ') { isSep = false; break; }
                if (isSep) continue;

                bool isHeader = !inTable;
                if (!inTable) { body += L"<table>"; inTable = true; }
                body += L"<tr>";
                size_t start = 1;
                while (start < line.size())
                {
                    auto bar = line.find(L'|', start);
                    if (bar == std::wstring::npos) break;
                    auto cell = line.substr(start, bar - start);
                    body += isHeader ? (L"<th>" + HtmlEscape(cell) + L"</th>") : (L"<td>" + HtmlEscape(cell) + L"</td>");
                    start = bar + 1;
                }
                body += L"</tr>";
                continue;
            }
            else if (inTable)
            {
                body += L"</table>";
                inTable = false;
            }

            if (line.rfind(L"### ", 0) == 0) body += L"<h3>" + HtmlEscape(line.substr(4)) + L"</h3>";
            else if (line.rfind(L"## ", 0) == 0) body += L"<h2>" + HtmlEscape(line.substr(3)) + L"</h2>";
            else if (line.rfind(L"# ", 0) == 0) body += L"<h1>" + HtmlEscape(line.substr(2)) + L"</h1>";
            else if (line.rfind(L"> ", 0) == 0) body += L"<blockquote>" + HtmlEscape(line.substr(2)) + L"</blockquote>";
            else if (line.rfind(L"- ", 0) == 0 || line.rfind(L"* ", 0) == 0) body += L"<p>• " + HtmlEscape(line.substr(2)) + L"</p>";
            else if (line == L"---" || line == L"***") body += L"<hr/>";
            else if (!line.empty()) body += L"<p>" + HtmlEscape(line) + L"</p>";
        }
        if (inCode) body += L"</code></pre>";
        if (inTable) body += L"</table>";

        return CommonHtmlHeader(std::filesystem::path(filePath).filename().wstring()) + body + L"</body></html>";
    }

    std::wstring PreviewHost::BuildCodeOrTextHtml(std::wstring const& filePath)
    {
        auto raw = ReadTextFileLimited(filePath);
        return CommonHtmlHeader(std::filesystem::path(filePath).filename().wstring()) +
               L"<pre><code>" + HtmlEscape(raw) + L"</code></pre></body></html>";
    }

    std::wstring PreviewHost::BuildCsvHtml(std::wstring const& filePath)
    {
        auto raw = ReadTextFileLimited(filePath);
        auto ext = ToLower(std::filesystem::path(filePath).extension().wstring());
        wchar_t delim = (ext == L".tsv") ? L'\t' : L',';

        std::wstringstream ss(raw);
        std::wstring line;
        std::wstring body = L"<table>";
        int rowIdx = 0;
        while (std::getline(ss, line) && rowIdx < 300)
        {
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            body += L"<tr>";
            std::wstring cell;
            bool inQuotes = false;
            auto flushCell = [&]() {
                body += (rowIdx == 0) ? (L"<th>" + HtmlEscape(cell) + L"</th>") : (L"<td>" + HtmlEscape(cell) + L"</td>");
                cell.clear();
            };
            for (wchar_t c : line)
            {
                if (c == L'"') inQuotes = !inQuotes;
                else if (c == delim && !inQuotes) flushCell();
                else cell.push_back(c);
            }
            flushCell();
            body += L"</tr>";
            ++rowIdx;
        }
        body += L"</table>";
        return CommonHtmlHeader(std::filesystem::path(filePath).filename().wstring()) + body + L"</body></html>";
    }

    std::wstring PreviewHost::BuildOfficeFallbackHtml(std::wstring const& filePath)
    {
        auto name = std::filesystem::path(filePath).filename().wstring();
        auto ext = ToLower(std::filesystem::path(filePath).extension().wstring());

        // For OOXML (.docx/.pptx/.xlsx), extract XML text using Windows built-in tar.exe into a temp folder
        std::wstring extractedText;
        if (ext == L".docx" || ext == L".pptx" || ext == L".xlsx")
        {
            wchar_t tmpDir[MAX_PATH]{};
            GetTempPathW(MAX_PATH, tmpDir);
            std::filesystem::path work = std::filesystem::path(tmpDir) / (L"founder_ql_" + std::to_wstring(GetTickCount64()));
            std::error_code ec;
            std::filesystem::create_directories(work, ec);

            std::wstring args = L"-x -f \"" + filePath + L"\" -C \"" + work.wstring() + L"\"";
            SHELLEXECUTEINFOW sei{};
            sei.cbSize = sizeof(sei);
            sei.fMask = SEE_MASK_NOCLOSEPROCESS;
            sei.lpFile = L"tar.exe";
            sei.lpParameters = args.c_str();
            sei.nShow = SW_HIDE;
            if (ShellExecuteExW(&sei) && sei.hProcess)
            {
                WaitForSingleObject(sei.hProcess, 8000);
                CloseHandle(sei.hProcess);

                auto stripXml = [](std::wstring const& xml) -> std::wstring {
                    std::wstring out;
                    bool inTag = false;
                    for (size_t i = 0; i < xml.size(); ++i)
                    {
                        if (xml[i] == L'<')
                        {
                            if (i + 3 < xml.size() && (xml.compare(i, 4, L"</w:") == 0 || xml.compare(i, 4, L"</a:") == 0 || xml.compare(i, 4, L"</t>") == 0 || xml.compare(i, 5, L"</si>") == 0))
                                out += L"\n";
                            inTag = true;
                        }
                        else if (xml[i] == L'>') inTag = false;
                        else if (!inTag) out.push_back(xml[i]);
                    }
                    return out;
                };

                if (ext == L".docx" && std::filesystem::exists(work / L"word" / L"document.xml"))
                {
                    extractedText = stripXml(ReadTextFileLimited((work / L"word" / L"document.xml").wstring()));
                }
                else if (ext == L".xlsx" && std::filesystem::exists(work / L"xl" / L"sharedStrings.xml"))
                {
                    extractedText = stripXml(ReadTextFileLimited((work / L"xl" / L"sharedStrings.xml").wstring()));
                }
                else if (ext == L".pptx" && std::filesystem::exists(work / L"ppt" / L"slides"))
                {
                    int slideIdx = 1;
                    for (auto const& entry : std::filesystem::directory_iterator(work / L"ppt" / L"slides", ec))
                    {
                        if (entry.path().extension() == L".xml")
                        {
                            extractedText += L"\n--- 幻灯片 " + std::to_wstring(slideIdx++) + L" ---\n";
                            extractedText += stripXml(ReadTextFileLimited(entry.path().wstring(), 128 * 1024));
                        }
                    }
                }
            }
            std::filesystem::remove_all(work, ec);
        }

        std::wstring body = L"<div class='badge'>Founder 内置 Office 预览（未检测到系统 Shell Preview Handler 时的快速渲染）</div>";
        body += L"<h1>" + HtmlEscape(name) + L"</h1>";
        if (!extractedText.empty())
        {
            body += L"<pre style='white-space:pre-wrap;font-family:Segoe UI Variable,Microsoft YaHei UI,sans-serif;font-size:14px;'>" + HtmlEscape(extractedText) + L"</pre>";
        }
        else
        {
            body += L"<p>当前系统未注册此 Office 格式的原生 Shell Preview Handler。请点击右上角 \"打开\" 使用默认应用查看，或安装 Microsoft Office / PowerToys 预览组件以启用完整版式预览。</p>";
        }
        return CommonHtmlHeader(name) + body + L"</body></html>";
    }
}
