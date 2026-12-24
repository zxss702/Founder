#include "pch.h"
#include "Win11ContextMenuService.h"

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;

namespace FounderCore
{
    namespace
    {
        // Plain C SEH wrapper so a faulty third-party COM extension can never crash Founder
        bool SafeCallWithSeh(void(*fn)(void*), void* ctx)
        {
            __try
            {
                fn(ctx);
                return true;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                return false;
            }
        }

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

        struct QueryCtx
        {
            CLSID clsid{};
            IShellItemArray* selection{ nullptr };
            std::vector<ModernMenuCommand>* outList{ nullptr };
        };

        void ExtractCommandTree(IExplorerCommand* cmd, IShellItemArray* sel, std::vector<ModernMenuCommand>& out, int depth)
        {
            if (!cmd || depth > 3) return;

            EXPCMDSTATE state = ECS_ENABLED;
            HRESULT hrState = cmd->GetState(sel, TRUE, &state);
            if (FAILED(hrState) || (state & ECS_HIDDEN)) return;

            EXPCMDFLAGS flags = ECF_DEFAULT;
            cmd->GetFlags(&flags);
            if (flags & ECF_ISSEPARATOR)
            {
                ModernMenuCommand sep;
                sep.isSeparator = true;
                out.push_back(std::move(sep));
                return;
            }

            LPWSTR rawTitle = nullptr;
            if (FAILED(cmd->GetTitle(sel, &rawTitle)) || !rawTitle || rawTitle[0] == L'\0')
            {
                if (rawTitle) CoTaskMemFree(rawTitle);
                return;
            }
            std::wstring title(rawTitle);
            CoTaskMemFree(rawTitle);

            // Clean mnemonic ampersands (&Open -> Open)
            title.erase(std::remove(title.begin(), title.end(), L'&'), title.end());

            ModernMenuCommand entry;
            entry.title = std::move(title);
            entry.isDisabled = (state & ECS_DISABLED) != 0;
            entry.command.copy_from(cmd);

            LPWSTR rawIcon = nullptr;
            if (SUCCEEDED(cmd->GetIcon(sel, &rawIcon)) && rawIcon)
            {
                entry.iconSpec = rawIcon;
                CoTaskMemFree(rawIcon);
            }

            if (flags & ECF_HASSUBCOMMANDS)
            {
                com_ptr<IEnumExplorerCommand> enumCmd;
                if (SUCCEEDED(cmd->EnumSubCommands(enumCmd.put())) && enumCmd)
                {
                    IExplorerCommand* sub = nullptr;
                    ULONG fetched = 0;
                    while (enumCmd->Next(1, &sub, &fetched) == S_OK && fetched == 1 && sub)
                    {
                        ExtractCommandTree(sub, sel, entry.subCommands, depth + 1);
                        sub->Release();
                    }
                }
            }

            out.push_back(std::move(entry));
        }

        void QuerySingleClsidProc(void* raw)
        {
            auto* ctx = static_cast<QueryCtx*>(raw);
            com_ptr<IExplorerCommand> cmd;
            HRESULT hr = CoCreateInstance(ctx->clsid, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(cmd.put()));
            if (FAILED(hr) || !cmd) return;
            ExtractCommandTree(cmd.get(), ctx->selection, *ctx->outList, 0);
        }

        struct InvokeCtx
        {
            IExplorerCommand* cmd{ nullptr };
            IShellItemArray* sel{ nullptr };
        };

        void InvokeCmdProc(void* raw)
        {
            auto* ctx = static_cast<InvokeCtx*>(raw);
            if (ctx->cmd) ctx->cmd->Invoke(ctx->sel, nullptr);
        }
    }

    void Win11ContextMenuService::WarmUpAsync()
    {
        std::thread([this]() { EnsureCatalogLoaded(); }).detach();
    }

    Win11ContextMenuService& Win11ContextMenuService::Instance()
    {
        static Win11ContextMenuService inst;
        return inst;
    }

    std::vector<RegisteredModernVerb> const& Win11ContextMenuService::GetRegisteredVerbs()
    {
        EnsureCatalogLoaded();
        return m_verbs;
    }

    void Win11ContextMenuService::EnsureCatalogLoaded()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_catalogLoaded) return;
        m_catalogLoaded = true;
        ScanAppxManifests();
        ScanRegistryExplorerCommandHandlers();
    }

    void Win11ContextMenuService::ScanAppxManifests()
    {
        try
        {
            winrt::Windows::Management::Deployment::PackageManager pm;
            auto packages = pm.FindPackagesForUser(L"");

            auto extractAttr = [](std::string const& chunk, std::string const& attrName) -> std::string
            {
                auto pos = chunk.find(attrName);
                if (pos == std::string::npos) return {};
                auto q1 = chunk.find('"', pos + attrName.size());
                if (q1 == std::string::npos) return {};
                auto q2 = chunk.find('"', q1 + 1);
                if (q2 == std::string::npos) return {};
                return chunk.substr(q1 + 1, q2 - q1 - 1);
            };

            for (auto const& pkg : packages)
            {
                std::wstring installPath;
                try { installPath = pkg.InstalledLocation().Path().c_str(); }
                catch (...) { continue; }
                if (installPath.empty()) continue;

                std::filesystem::path mf = std::filesystem::path(installPath) / L"AppxManifest.xml";
                std::ifstream in{ mf, std::ios::binary };
                if (!in.is_open()) continue;

                std::string xml((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (xml.find("fileExplorerContextMenus") == std::string::npos &&
                    xml.find("FileExplorerContextMenus") == std::string::npos)
                    continue;

                std::wstring pkgName = pkg.Id().Name().c_str();
                size_t searchPos = 0;
                while (true)
                {
                    auto openPos = xml.find("ItemType", searchPos);
                    if (openPos == std::string::npos) break;
                    auto tagEnd = xml.find('>', openPos);
                    if (tagEnd == std::string::npos) break;
                    auto closePos = xml.find("ItemType>", tagEnd);
                    if (closePos == std::string::npos) break;

                    std::string header = xml.substr(openPos, tagEnd - openPos);
                    std::wstring itemType = Utf8ToWide(extractAttr(header, "Type="));
                    std::string inner = xml.substr(tagEnd + 1, closePos - tagEnd - 1);

                    size_t verbPos = 0;
                    while (true)
                    {
                        auto cPos = inner.find("Clsid=", verbPos);
                        if (cPos == std::string::npos) break;
                        auto q1 = inner.find('"', cPos + 6);
                        if (q1 == std::string::npos) break;
                        auto q2 = inner.find('"', q1 + 1);
                        if (q2 == std::string::npos) break;
                        std::wstring clsid = Utf8ToWide(inner.substr(q1 + 1, q2 - q1 - 1));
                        if (!clsid.empty() && clsid.front() != L'{') clsid = L"{" + clsid + L"}";
                        if (!itemType.empty() && !clsid.empty())
                            m_verbs.push_back(RegisteredModernVerb{ itemType, clsid, pkgName });
                        verbPos = q2 + 1;
                    }

                    searchPos = closePos + 9;
                }
            }
        }
        catch (...) {}
    }

    void Win11ContextMenuService::ScanRegistryExplorerCommandHandlers()
    {
        struct RootSpec { const wchar_t* regPath; const wchar_t* itemType; };
        static const RootSpec roots[] = {
            { L"*\\shell", L"*" },
            { L"Directory\\shell", L"Directory" },
            { L"Directory\\Background\\shell", L"Directory\\Background" }
        };

        for (auto const& r : roots)
        {
            HKEY hShell = nullptr;
            if (RegOpenKeyExW(HKEY_CLASSES_ROOT, r.regPath, 0, KEY_READ, &hShell) != ERROR_SUCCESS)
                continue;

            wchar_t subName[256]{};
            for (DWORD idx = 0; ; ++idx)
            {
                DWORD subLen = 256;
                if (RegEnumKeyExW(hShell, idx, subName, &subLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                    break;

                HKEY hVerb = nullptr;
                if (RegOpenKeyExW(hShell, subName, 0, KEY_READ, &hVerb) == ERROR_SUCCESS)
                {
                    wchar_t clsidBuf[128]{};
                    DWORD sz = sizeof(clsidBuf);
                    if (RegQueryValueExW(hVerb, L"ExplorerCommandHandler", nullptr, nullptr, reinterpret_cast<LPBYTE>(clsidBuf), &sz) == ERROR_SUCCESS && clsidBuf[0] != L'\0')
                    {
                        m_verbs.push_back(RegisteredModernVerb{ r.itemType, clsidBuf, subName });
                    }
                    RegCloseKey(hVerb);
                }
            }
            RegCloseKey(hShell);
        }
    }

    com_ptr<IShellItemArray> Win11ContextMenuService::CreateShellItemArrayFromPaths(std::vector<std::wstring> const& paths)
    {
        if (paths.empty()) return nullptr;
        std::vector<PIDLIST_ABSOLUTE> pidls;
        pidls.reserve(paths.size());
        for (auto const& p : paths)
        {
            PIDLIST_ABSOLUTE pidl = nullptr;
            if (SUCCEEDED(SHParseDisplayName(p.c_str(), nullptr, &pidl, 0, nullptr)) && pidl)
                pidls.push_back(pidl);
        }
        if (pidls.empty()) return nullptr;

        com_ptr<IShellItemArray> arr;
        SHCreateShellItemArrayFromIDLists(static_cast<UINT>(pidls.size()), const_cast<LPCITEMIDLIST*>(pidls.data()), arr.put());
        for (auto pidl : pidls) CoTaskMemFree(pidl);
        return arr;
    }

    bool Win11ContextMenuService::VerbMatchesSelection(std::wstring const& verbItemType, std::vector<std::wstring> const& paths, bool isBackground, bool allDirs)
    {
        auto vt = ToLower(verbItemType);
        if (isBackground)
            return vt == L"directory\\background" || vt == L"directory\background";

        if (vt == L"*") return !paths.empty();
        if (vt == L"directory" || vt == L"folder") return allDirs && !paths.empty();

        if (!vt.empty() && vt.front() == L'.' && paths.size() == 1 && !allDirs)
        {
            auto ext = ToLower(std::filesystem::path(paths[0]).extension().wstring());
            return ext == vt;
        }
        return false;
    }

    IconElement Win11ContextMenuService::TryLoadIconElement(std::wstring const& iconSpec)
    {
        if (iconSpec.empty()) return nullptr;
        std::wstring path = iconSpec;
        int iconIndex = 0;
        auto comma = path.rfind(L',');
        if (comma != std::wstring::npos)
        {
            iconIndex = _wtoi(path.substr(comma + 1).c_str());
            path = path.substr(0, comma);
        }
        if (path.size() >= 2 && path.front() == L'"' && path.back() == L'"')
            path = path.substr(1, path.size() - 2);

        auto ext = ToLower(std::filesystem::path(path).extension().wstring());
        if ((ext == L".png" || ext == L".jpg" || ext == L".ico") && std::filesystem::exists(path))
        {
            try
            {
                ImageIcon imgIcon;
                BitmapImage bmp;
                bmp.UriSource(Windows::Foundation::Uri(path));
                imgIcon.Source(bmp);
                return imgIcon;
            }
            catch (...) {}
        }

        // Extract small icon from DLL/EXE resource
        HICON hIcon = nullptr;
        if (ExtractIconExW(path.c_str(), iconIndex, nullptr, &hIcon, 1) > 0 && hIcon)
        {
            ICONINFO ii{};
            if (GetIconInfo(hIcon, &ii))
            {
                BITMAP bm{};
                GetObjectW(ii.hbmColor ? ii.hbmColor : ii.hbmMask, sizeof(bm), &bm);
                int w = bm.bmWidth > 0 ? bm.bmWidth : 16;
                int h = bm.bmHeight > 0 ? bm.bmHeight : 16;

                BITMAPINFO bmi{};
                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth = w;
                bmi.bmiHeader.biHeight = -h;
                bmi.bmiHeader.biPlanes = 1;
                bmi.bmiHeader.biBitCount = 32;
                bmi.bmiHeader.biCompression = BI_RGB;

                WriteableBitmap wb(w, h);
                HDC hdc = GetDC(nullptr);
                if (ii.hbmColor)
                    GetDIBits(hdc, ii.hbmColor, 0, h, wb.PixelBuffer().data(), &bmi, DIB_RGB_COLORS);
                ReleaseDC(nullptr, hdc);
                if (ii.hbmColor) DeleteObject(ii.hbmColor);
                if (ii.hbmMask) DeleteObject(ii.hbmMask);
                DestroyIcon(hIcon);
                wb.Invalidate();

                ImageIcon imgIcon;
                imgIcon.Source(wb);
                return imgIcon;
            }
            DestroyIcon(hIcon);
        }
        return nullptr;
    }

    std::vector<ModernMenuCommand> Win11ContextMenuService::QueryCommandsForSelection(
        std::vector<std::wstring> const& selectedPaths,
        bool isBackgroundClick,
        std::wstring const& currentFolderPath,
        com_ptr<IShellItemArray>& outShellItemArray)
    {
        EnsureCatalogLoaded();
        std::vector<ModernMenuCommand> results;

        std::vector<std::wstring> effectivePaths = isBackgroundClick
            ? std::vector<std::wstring>{ currentFolderPath }
            : selectedPaths;

        bool allDirs = !effectivePaths.empty();
        for (auto const& p : effectivePaths)
        {
            DWORD attr = GetFileAttributesW(p.c_str());
            if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY))
            {
                allDirs = false;
                break;
            }
        }

        outShellItemArray = CreateShellItemArrayFromPaths(effectivePaths);
        if (!outShellItemArray) return results;

        auto startTime = std::chrono::steady_clock::now();
        constexpr int kQueryBudgetMs = 220;
        std::unordered_map<std::wstring, bool> seenClsids;
        for (auto const& v : m_verbs)
        {
            if (!VerbMatchesSelection(v.itemType, effectivePaths, isBackgroundClick, allDirs))
                continue;
            auto normClsid = ToLower(v.clsidStr);
            if (seenClsids[normClsid]) continue;
            seenClsids[normClsid] = true;

            CLSID clsid{};
            if (FAILED(CLSIDFromString(v.clsidStr.c_str(), &clsid))) continue;

            QueryCtx ctx{ clsid, outShellItemArray.get(), &results };
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startTime).count();
            if (elapsed > kQueryBudgetMs) break;
            SafeCallWithSeh(&QuerySingleClsidProc, &ctx);
        }
        return results;
    }

    void Win11ContextMenuService::AppendModernCommandsToFlyout(
        MenuFlyout const& flyout,
        std::vector<std::wstring> const& selectedPaths,
        bool isBackgroundClick,
        std::wstring const& currentFolderPath)
    {
        com_ptr<IShellItemArray> shellArray;
        auto commands = QueryCommandsForSelection(selectedPaths, isBackgroundClick, currentFolderPath, shellArray);
        if (commands.empty()) return;

        flyout.Items().Append(MenuFlyoutSeparator());

        std::function<void(Windows::Foundation::Collections::IVector<MenuFlyoutItemBase> const&, std::vector<ModernMenuCommand> const&)> addItems;
        addItems = [&](Windows::Foundation::Collections::IVector<MenuFlyoutItemBase> const& target, std::vector<ModernMenuCommand> const& list)
        {
            for (auto const& cmd : list)
            {
                if (cmd.isSeparator)
                {
                    target.Append(MenuFlyoutSeparator());
                    continue;
                }
                if (!cmd.subCommands.empty())
                {
                    MenuFlyoutSubItem sub;
                    sub.Text(cmd.title);
                    sub.IsEnabled(!cmd.isDisabled);
                    if (auto ic = TryLoadIconElement(cmd.iconSpec)) sub.Icon(ic);
                    addItems(sub.Items(), cmd.subCommands);
                    target.Append(sub);
                }
                else
                {
                    MenuFlyoutItem mi;
                    mi.Text(cmd.title);
                    mi.IsEnabled(!cmd.isDisabled);
                    if (auto ic = TryLoadIconElement(cmd.iconSpec)) mi.Icon(ic);
                    com_ptr<IExplorerCommand> capturedCmd = cmd.command;
                    com_ptr<IShellItemArray> capturedSel = shellArray;
                    mi.Click([capturedCmd, capturedSel](auto&&, auto&&)
                    {
                        InvokeCtx ctx{ capturedCmd.get(), capturedSel.get() };
                        SafeCallWithSeh(&InvokeCmdProc, &ctx);
                    });
                    target.Append(mi);
                }
            }
        };

        addItems(flyout.Items(), commands);
    }
}
