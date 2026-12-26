#include "pch.h"
#include "SettingsStore.h"

namespace FounderCore
{
    namespace
    {
        std::string WideToUtf8(std::wstring const& w)
        {
            if (w.empty()) return {};
            int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
            std::string s(len, '\0');
            WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), len, nullptr, nullptr);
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
    }

    SettingsStore::SettingsStore()
    {
        m_tagDefs = {
            { L"红色", L"#FF453A", true, true },
            { L"橙色", L"#FF9F0A", true, true },
            { L"黄色", L"#FFD60A", true, true },
            { L"绿色", L"#30D158", true, true },
            { L"蓝色", L"#0A84FF", true, true },
            { L"紫色", L"#BF5AF2", true, true },
            { L"灰色", L"#8E8E93", true, true }
        };
    }

    SettingsStore& SettingsStore::Instance()
    {
        static SettingsStore inst;
        return inst;
    }

    std::wstring SettingsStore::GetConfigDir() const
    {
        wchar_t buf[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf)))
        {
            std::filesystem::path dir = std::filesystem::path(buf) / L"Founder";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            return dir.wstring();
        }
        return L".";
    }

    std::wstring SettingsStore::NormalizeKey(std::wstring path)
    {
        std::transform(path.begin(), path.end(), path.begin(), ::towlower);
        while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/'))
            path.pop_back();
        return path;
    }

    void SettingsStore::Load()
    {
        auto dir = std::filesystem::path(GetConfigDir());

        // 1. General settings.ini
        {
            std::ifstream in(dir / L"settings.ini");
            std::string line;
            while (std::getline(in, line))
            {
                auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string k = line.substr(0, eq);
                std::string v = line.substr(eq + 1);
                while (!v.empty() && (v.back() == '\r' || v.back() == '\n')) v.pop_back();
                auto asBool = [&]() { return v == "1" || v == "true"; };
                auto asInt = [&]() { try { return std::stoi(v); } catch (...) { return 0; } };

                if (k == "newWindowFolder") m_settings.newWindowFolder = Utf8ToWide(v);
                else if (k == "showFileExtensions") m_settings.showFileExtensions = asBool();
                else if (k == "showHiddenFiles") m_settings.showHiddenFiles = asBool();
                else if (k == "showDotFiles") m_settings.showDotFiles = asBool();
                else if (k == "sidebarWidth") { try { m_settings.sidebarWidth = std::clamp(std::stod(v), 160.0, 360.0); } catch (...) {} }
                else if (k == "windowWidth") { try { m_settings.windowWidth = std::clamp(std::stod(v), 680.0, 3840.0); } catch (...) {} }
                else if (k == "windowHeight") { try { m_settings.windowHeight = std::clamp(std::stod(v), 440.0, 2160.0); } catch (...) {} }
                else if (k == "showColModified") m_settings.showColModified = asBool();
                else if (k == "showColCreated") m_settings.showColCreated = asBool();
                else if (k == "showColSize") m_settings.showColSize = asBool();
                else if (k == "showColKind") m_settings.showColKind = asBool();
                else if (k == "showColTags") m_settings.showColTags = asBool();
                else if (k == "showPathBar") m_settings.showPathBar = asBool();
                else if (k == "lastViewMode") m_settings.lastViewMode = std::clamp(asInt(), 0, 3);
                else if (k == "lastSortColumn") m_settings.lastSortColumn = std::clamp(asInt(), 0, 8);
                else if (k == "lastSortAsc") m_settings.lastSortAsc = asBool();
                else if (k == "warnOnExtensionChange") m_settings.warnOnExtensionChange = asBool();
                else if (k == "warnBeforeEmptyTrash") m_settings.warnBeforeEmptyTrash = asBool();
                else if (k == "keepFoldersOnTop") m_settings.keepFoldersOnTop = asBool();
                else if (k == "searchScope") m_settings.searchScope = asInt();
                else if (k == "tintFoldersByTag") m_settings.tintFoldersByTag = asBool();
                else if (k == "showFavoritesSection") m_settings.showFavoritesSection = asBool();
                else if (k == "showLocationsSection") m_settings.showLocationsSection = asBool();
                else if (k == "showTagsSection") m_settings.showTagsSection = asBool();
                else if (k == "showRecents") m_settings.showRecents = asBool();
                else if (k == "showApplications") m_settings.showApplications = asBool();
                else if (k == "showDesktop") m_settings.showDesktop = asBool();
                else if (k == "showDownloads") m_settings.showDownloads = asBool();
                else if (k == "showDocuments") m_settings.showDocuments = asBool();
                else if (k == "showPictures") m_settings.showPictures = asBool();
                else if (k == "showMusic") m_settings.showMusic = asBool();
                else if (k == "showVideos") m_settings.showVideos = asBool();
                else if (k == "showHome") m_settings.showHome = asBool();
                else if (k == "showThisPC") m_settings.showThisPC = asBool();
                else if (k == "showLocalDisks") m_settings.showLocalDisks = asBool();
                else if (k == "showExternalDisks") m_settings.showExternalDisks = asBool();
                else if (k == "showNetwork") m_settings.showNetwork = asBool();
                else if (k == "showRecycleBin") m_settings.showRecycleBin = asBool();
                else if (k == "enableWinEHotkey") m_settings.enableWinEHotkey = asBool();
            }
        }

        // 2. Pinned folders
        {
            m_settings.pinnedFolders.clear();
            std::ifstream in(dir / L"pinned.txt");
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty()) m_settings.pinnedFolders.push_back(Utf8ToWide(line));
            }
        }

        // 3. Sidebar favorites custom order
        {
            m_settings.sidebarFavoritesOrder.clear();
            std::ifstream in(dir / L"sidebar_order.txt");
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty()) m_settings.sidebarFavoritesOrder.push_back(Utf8ToWide(line));
            }
        }

        // 4. Custom Tag Definitions (name|colorHex|showInSidebar|isFavorite)
        {
            std::ifstream in(dir / L"tag_defs.txt");
            if (in.is_open())
            {
                std::vector<TagDefinition> loaded;
                std::string line;
                while (std::getline(in, line))
                {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty() || line == "#v1") continue;
                    std::vector<std::string> parts;
                    std::stringstream ss(line);
                    std::string item;
                    while (std::getline(ss, item, '|')) parts.push_back(item);
                    if (parts.size() >= 2)
                    {
                        TagDefinition td;
                        td.name = Utf8ToWide(parts[0]);
                        td.colorHex = Utf8ToWide(parts[1]);
                        td.showInSidebar = (parts.size() >= 3) ? (parts[2] == "1") : true;
                        td.isFavorite = (parts.size() >= 4) ? (parts[3] == "1") : true;
                        if (!td.name.empty()) loaded.push_back(std::move(td));
                    }
                }
                // Respect user's saved tag list even if they deleted all tags
                m_tagDefs = std::move(loaded);
            }
        }

        // 4b. Explicit ordered Favorite Tags (up to 7, respects empty list once saved!)
        {
            m_favoriteTagNames.clear();
            std::ifstream in(dir / L"favorite_tags.txt");
            if (in.is_open())
            {
                std::string line;
                while (std::getline(in, line))
                {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty() || line == "#v1") continue;
                    auto name = Utf8ToWide(line);
                    bool exists = false;
                    for (auto const& td : m_tagDefs) { if (td.name == name) { exists = true; break; } }
                    if (exists && std::find(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), name) == m_favoriteTagNames.end())
                    {
                        m_favoriteTagNames.push_back(std::move(name));
                        if (m_favoriteTagNames.size() >= 7) break;
                    }
                }
            }
            else
            {
                // First-time migration from TagDefinition::isFavorite
                for (auto const& td : m_tagDefs)
                {
                    if (td.isFavorite)
                    {
                        m_favoriteTagNames.push_back(td.name);
                        if (m_favoriteTagNames.size() >= 7) break;
                    }
                }
            }
            for (auto& td : m_tagDefs)
            {
                td.isFavorite = (std::find(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), td.name) != m_favoriteTagNames.end());
            }
        }

        // 5. File path -> Multi-Tag assignments (pipe-delimited, backward compatible with single tag)
        {
            m_pathToTags.clear();
            m_keyToOrigPath.clear();
            std::ifstream in(dir / L"tags.txt");
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                auto tab = line.find('\t');
                if (tab == std::string::npos) continue;
                auto p = Utf8ToWide(line.substr(0, tab));
                auto rawTags = line.substr(tab + 1);
                if (p.empty() || rawTags.empty()) continue;
                auto key = NormalizeKey(p);
                m_keyToOrigPath[key] = p;
                auto& vec = m_pathToTags[key];
                std::stringstream ss(rawTags);
                std::string tok;
                while (std::getline(ss, tok, '|'))
                {
                    auto tw = Utf8ToWide(tok);
                    if (!tw.empty() && std::find(vec.begin(), vec.end(), tw) == vec.end())
                        vec.push_back(std::move(tw));
                }
                if (vec.empty()) m_pathToTags.erase(key);
            }
        }
        LoadFolderViewPrefs();
    }

    void SettingsStore::Save() const
    {
        auto dir = std::filesystem::path(GetConfigDir());

        // 1. settings.ini
        {
            std::ofstream out(dir / L"settings.ini", std::ios::trunc);
            out << "newWindowFolder=" << WideToUtf8(m_settings.newWindowFolder) << "\n";
            out << "showFileExtensions=" << (m_settings.showFileExtensions ? "1" : "0") << "\n";
            out << "showHiddenFiles=" << (m_settings.showHiddenFiles ? "1" : "0") << "\n";
            out << "showDotFiles=" << (m_settings.showDotFiles ? "1" : "0") << "\n";
            out << "sidebarWidth=" << m_settings.sidebarWidth << "\n";
            out << "windowWidth=" << m_settings.windowWidth << "\n";
            out << "windowHeight=" << m_settings.windowHeight << "\n";
            out << "showColModified=" << (m_settings.showColModified ? "1" : "0") << "\n";
            out << "showColCreated=" << (m_settings.showColCreated ? "1" : "0") << "\n";
            out << "showColSize=" << (m_settings.showColSize ? "1" : "0") << "\n";
            out << "showColKind=" << (m_settings.showColKind ? "1" : "0") << "\n";
            out << "showColTags=" << (m_settings.showColTags ? "1" : "0") << "\n";
            out << "showPathBar=" << (m_settings.showPathBar ? "1" : "0") << "\n";
            out << "lastViewMode=" << m_settings.lastViewMode << "\n";
            out << "lastSortColumn=" << m_settings.lastSortColumn << "\n";
            out << "lastSortAsc=" << (m_settings.lastSortAsc ? 1 : 0) << "\n";
            out << "warnOnExtensionChange=" << (m_settings.warnOnExtensionChange ? "1" : "0") << "\n";
            out << "warnBeforeEmptyTrash=" << (m_settings.warnBeforeEmptyTrash ? "1" : "0") << "\n";
            out << "keepFoldersOnTop=" << (m_settings.keepFoldersOnTop ? "1" : "0") << "\n";
            out << "searchScope=" << m_settings.searchScope << "\n";
            out << "tintFoldersByTag=" << (m_settings.tintFoldersByTag ? "1" : "0") << "\n";
            out << "showFavoritesSection=" << (m_settings.showFavoritesSection ? "1" : "0") << "\n";
            out << "showLocationsSection=" << (m_settings.showLocationsSection ? "1" : "0") << "\n";
            out << "showTagsSection=" << (m_settings.showTagsSection ? "1" : "0") << "\n";
            out << "showRecents=" << (m_settings.showRecents ? "1" : "0") << "\n";
            out << "showApplications=" << (m_settings.showApplications ? "1" : "0") << "\n";
            out << "showDesktop=" << (m_settings.showDesktop ? "1" : "0") << "\n";
            out << "showDownloads=" << (m_settings.showDownloads ? "1" : "0") << "\n";
            out << "showDocuments=" << (m_settings.showDocuments ? "1" : "0") << "\n";
            out << "showPictures=" << (m_settings.showPictures ? "1" : "0") << "\n";
            out << "showMusic=" << (m_settings.showMusic ? "1" : "0") << "\n";
            out << "showVideos=" << (m_settings.showVideos ? "1" : "0") << "\n";
            out << "showHome=" << (m_settings.showHome ? "1" : "0") << "\n";
            out << "showThisPC=" << (m_settings.showThisPC ? "1" : "0") << "\n";
            out << "showLocalDisks=" << (m_settings.showLocalDisks ? "1" : "0") << "\n";
            out << "showExternalDisks=" << (m_settings.showExternalDisks ? "1" : "0") << "\n";
            out << "showNetwork=" << (m_settings.showNetwork ? "1" : "0") << "\n";
            out << "showRecycleBin=" << (m_settings.showRecycleBin ? "1" : "0") << "\n";
            out << "enableWinEHotkey=" << (m_settings.enableWinEHotkey ? "1" : "0") << "\n";
        }

        // 2. pinned.txt
        {
            std::ofstream out(dir / L"pinned.txt", std::ios::trunc);
            for (auto const& p : m_settings.pinnedFolders)
                out << WideToUtf8(p) << "\n";
        }

        // 3. sidebar_order.txt
        {
            std::ofstream out(dir / L"sidebar_order.txt", std::ios::trunc);
            for (auto const& k : m_settings.sidebarFavoritesOrder)
                out << WideToUtf8(k) << "\n";
        }

        // 4. tag_defs.txt
        {
            std::ofstream out(dir / L"tag_defs.txt", std::ios::trunc);
            out << "#v1\n";
            for (auto const& td : m_tagDefs)
            {
                out << WideToUtf8(td.name) << "|"
                    << WideToUtf8(td.colorHex) << "|"
                    << (td.showInSidebar ? "1" : "0") << "|"
                    << (td.isFavorite ? "1" : "0") << "\n";
            }
        }

        // 4b. favorite_tags.txt (explicit ordered list, respects empty list!)
        {
            std::ofstream out(dir / L"favorite_tags.txt", std::ios::trunc);
            out << "#v1\n";
            for (auto const& fn : m_favoriteTagNames)
            {
                out << WideToUtf8(fn) << "\n";
            }
        }

        // 5. tags.txt (multi-tag pipe-delimited)
        {
            std::ofstream out(dir / L"tags.txt", std::ios::trunc);
            for (auto const& [k, vec] : m_pathToTags)
            {
                if (vec.empty()) continue;
                auto origIt = m_keyToOrigPath.find(k);
                std::wstring const& outPath = (origIt != m_keyToOrigPath.end() && !origIt->second.empty()) ? origIt->second : k;
                out << WideToUtf8(outPath) << "\t";
                for (size_t i = 0; i < vec.size(); ++i)
                {
                    if (i > 0) out << "|";
                    out << WideToUtf8(vec[i]);
                }
                out << "\n";
            }
        }
    }

    std::vector<TagDefinition> SettingsStore::GetFavoriteTags() const
    {
        std::vector<TagDefinition> out;
        for (auto const& favName : m_favoriteTagNames)
        {
            for (auto const& td : m_tagDefs)
            {
                if (td.name == favName)
                {
                    out.push_back(td);
                    break;
                }
            }
            if (out.size() >= 7) break;
        }
        return out;
    }

    void SettingsStore::AddTag(std::wstring const& name, std::wstring const& colorHex, bool showInSidebar, bool isFavorite)
    {
        if (name.empty()) return;
        for (auto const& td : m_tagDefs)
        {
            if (td.name == name) return;
        }
        bool addedFav = false;
        if (isFavorite && m_favoriteTagNames.size() < 7)
        {
            m_favoriteTagNames.push_back(name);
            addedFav = true;
        }
        m_tagDefs.push_back(TagDefinition{ name, colorHex.empty() ? L"#0A84FF" : colorHex, showInSidebar, addedFav });
        Save();
        NotifyChanged();
    }

    void SettingsStore::UpdateTag(size_t index, std::wstring const& newName, std::wstring const& newColorHex, bool showInSidebar, bool isFavorite)
    {
        if (index >= m_tagDefs.size() || newName.empty()) return;
        std::wstring oldName = m_tagDefs[index].name;
        m_tagDefs[index].name = newName;
        if (!newColorHex.empty()) m_tagDefs[index].colorHex = newColorHex;
        m_tagDefs[index].showInSidebar = showInSidebar;

        if (oldName != newName)
        {
            for (auto& [p, vec] : m_pathToTags)
            {
                for (auto& t : vec)
                    if (t == oldName) t = newName;
            }
            for (auto& fn : m_favoriteTagNames)
            {
                if (fn == oldName) fn = newName;
            }
        }
        if (isFavorite)
        {
            if (std::find(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), newName) == m_favoriteTagNames.end())
            {
                if (m_favoriteTagNames.size() < 7)
                    m_favoriteTagNames.push_back(newName);
            }
        }
        else
        {
            m_favoriteTagNames.erase(std::remove(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), newName), m_favoriteTagNames.end());
        }
        m_tagDefs[index].isFavorite = (std::find(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), newName) != m_favoriteTagNames.end());
        Save();
        NotifyChanged();
    }

    void SettingsStore::RemoveTag(size_t index)
    {
        if (index >= m_tagDefs.size()) return;
        std::wstring removed = m_tagDefs[index].name;
        m_tagDefs.erase(m_tagDefs.begin() + index);
        m_favoriteTagNames.erase(std::remove(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), removed), m_favoriteTagNames.end());
        for (auto it = m_pathToTags.begin(); it != m_pathToTags.end(); )
        {
            auto& vec = it->second;
            vec.erase(std::remove(vec.begin(), vec.end(), removed), vec.end());
            if (vec.empty()) it = m_pathToTags.erase(it);
            else ++it;
        }
        Save();
        NotifyChanged();
    }

    void SettingsStore::SetTagShowInSidebar(size_t index, bool show)
    {
        if (index >= m_tagDefs.size()) return;
        m_tagDefs[index].showInSidebar = show;
        Save();
        NotifyChanged();
    }

    void SettingsStore::SetTagFavorite(size_t index, bool fav)
    {
        if (index >= m_tagDefs.size()) return;
        if (fav) AddFavoriteTag(m_tagDefs[index].name);
        else RemoveFavoriteTag(m_tagDefs[index].name);
    }

    void SettingsStore::AddFavoriteTag(std::wstring const& tagName)
    {
        if (tagName.empty()) return;
        bool exists = false;
        for (auto const& td : m_tagDefs) { if (td.name == tagName) { exists = true; break; } }
        if (!exists) return;
        if (std::find(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), tagName) == m_favoriteTagNames.end())
        {
            if (m_favoriteTagNames.size() >= 7)
                m_favoriteTagNames.pop_back();
            m_favoriteTagNames.push_back(tagName);
        }
        for (auto& td : m_tagDefs)
            td.isFavorite = (std::find(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), td.name) != m_favoriteTagNames.end());
        Save();
        NotifyChanged();
    }

    void SettingsStore::RemoveFavoriteTag(std::wstring const& tagName)
    {
        auto before = m_favoriteTagNames.size();
        m_favoriteTagNames.erase(std::remove(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), tagName), m_favoriteTagNames.end());
        for (auto& td : m_tagDefs)
            td.isFavorite = (std::find(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), td.name) != m_favoriteTagNames.end());
        if (m_favoriteTagNames.size() != before)
        {
            Save();
            NotifyChanged();
        }
    }

    bool SettingsStore::IsFavoriteTag(std::wstring const& tagName) const
    {
        return std::find(m_favoriteTagNames.begin(), m_favoriteTagNames.end(), tagName) != m_favoriteTagNames.end();
    }

    std::vector<std::wstring> SettingsStore::GetTagsForPath(std::wstring const& path) const
    {
        auto it = m_pathToTags.find(NormalizeKey(path));
        return (it != m_pathToTags.end()) ? it->second : std::vector<std::wstring>{};
    }

    bool SettingsStore::PathHasTag(std::wstring const& path, std::wstring const& tagName) const
    {
        auto it = m_pathToTags.find(NormalizeKey(path));
        if (it == m_pathToTags.end()) return false;
        return std::find(it->second.begin(), it->second.end(), tagName) != it->second.end();
    }

    void SettingsStore::AddTagToPath(std::wstring const& path, std::wstring const& tagName)
    {
        if (path.empty() || tagName.empty()) return;
        // Auto-create custom tag definition if not yet defined
        bool defined = false;
        for (auto const& d : m_tagDefs) { if (d.name == tagName) { defined = true; break; } }
        if (!defined)
            m_tagDefs.push_back(TagDefinition{ tagName, L"#8E8E93", true, false });

        auto key = NormalizeKey(path);
        m_keyToOrigPath[key] = path;
        auto& vec = m_pathToTags[key];
        if (std::find(vec.begin(), vec.end(), tagName) == vec.end())
        {
            vec.push_back(tagName);
            Save();
            NotifyChanged();
        }
    }

    void SettingsStore::RemoveTagFromPath(std::wstring const& path, std::wstring const& tagName)
    {
        auto key = NormalizeKey(path);
        auto it = m_pathToTags.find(key);
        if (it == m_pathToTags.end()) return;
        auto& vec = it->second;
        auto before = vec.size();
        vec.erase(std::remove(vec.begin(), vec.end(), tagName), vec.end());
        if (vec.size() != before)
        {
            if (vec.empty()) m_pathToTags.erase(it);
            Save();
            NotifyChanged();
        }
    }

    void SettingsStore::ToggleTagForPath(std::wstring const& path, std::wstring const& tagName)
    {
        if (PathHasTag(path, tagName)) RemoveTagFromPath(path, tagName);
        else AddTagToPath(path, tagName);
    }

    void SettingsStore::ClearTagsForPath(std::wstring const& path)
    {
        auto key = NormalizeKey(path);
        if (m_pathToTags.erase(key) > 0)
        {
            Save();
            NotifyChanged();
        }
    }

    bool SettingsStore::RenameTag(std::wstring const& oldName, std::wstring const& newName)
    {
        if (oldName.empty() || newName.empty() || oldName == newName) return false;
        for (auto const& d : m_tagDefs)
            if (d.name == newName) return false;
        for (size_t i = 0; i < m_tagDefs.size(); ++i)
        {
            if (m_tagDefs[i].name == oldName)
            {
                UpdateTag(i, newName, m_tagDefs[i].colorHex, m_tagDefs[i].showInSidebar, m_tagDefs[i].isFavorite);
                return true;
            }
        }
        return false;
    }

    bool SettingsStore::UpdateTagColor(std::wstring const& tagName, std::wstring const& newColorHex)
    {
        if (tagName.empty() || newColorHex.empty()) return false;
        for (size_t i = 0; i < m_tagDefs.size(); ++i)
        {
            if (m_tagDefs[i].name == tagName)
            {
                UpdateTag(i, m_tagDefs[i].name, newColorHex, m_tagDefs[i].showInSidebar, m_tagDefs[i].isFavorite);
                return true;
            }
        }
        return false;
    }

    bool SettingsStore::RemoveTagByName(std::wstring const& tagName)
    {
        for (size_t i = 0; i < m_tagDefs.size(); ++i)
        {
            if (m_tagDefs[i].name == tagName)
            {
                RemoveTag(i);
                return true;
            }
        }
        return false;
    }

    bool SettingsStore::SetTagShowInSidebarByName(std::wstring const& tagName, bool show)
    {
        for (size_t i = 0; i < m_tagDefs.size(); ++i)
        {
            if (m_tagDefs[i].name == tagName)
            {
                SetTagShowInSidebar(i, show);
                return true;
            }
        }
        return false;
    }

    std::wstring SettingsStore::GetTagForPath(std::wstring const& path) const
    {
        auto it = m_pathToTags.find(NormalizeKey(path));
        return (it != m_pathToTags.end() && !it->second.empty()) ? it->second.front() : L"";
    }

    std::wstring SettingsStore::GetTagColorHex(std::wstring const& tagName) const
    {
        for (auto const& d : m_tagDefs)
        {
            if (d.name == tagName) return d.colorHex;
        }
        return L"#8E8E93";
    }

    void SettingsStore::SetTagForPath(std::wstring const& path, std::wstring const& tagName)
    {
        if (tagName.empty()) ClearTagsForPath(path);
        else
        {
            auto key = NormalizeKey(path);
            m_keyToOrigPath[key] = path;
            m_pathToTags[key] = { tagName };
            Save();
            NotifyChanged();
        }
    }

    std::vector<std::wstring> SettingsStore::GetPathsWithTag(std::wstring const& tagName) const
    {
        std::vector<std::wstring> out;
        for (auto const& [k, vec] : m_pathToTags)
        {
            if (std::find(vec.begin(), vec.end(), tagName) != vec.end())
            {
                auto origIt = m_keyToOrigPath.find(k);
                std::wstring const& p = (origIt != m_keyToOrigPath.end() && !origIt->second.empty()) ? origIt->second : k;
                if (std::filesystem::exists(p))
                    out.push_back(p);
            }
        }
        return out;
    }

    void SettingsStore::PinFolder(std::wstring const& path)
    {
        if (IsPinned(path)) return;
        m_settings.pinnedFolders.push_back(path);
        Save();
        NotifyChanged();
    }

    void SettingsStore::UnpinFolder(std::wstring const& path)
    {
        auto norm = NormalizeKey(path);
        auto& vec = m_settings.pinnedFolders;
        vec.erase(std::remove_if(vec.begin(), vec.end(), [&](std::wstring const& p) {
            return NormalizeKey(p) == norm;
        }), vec.end());
        Save();
        NotifyChanged();
    }

    bool SettingsStore::IsPinned(std::wstring const& path) const
    {
        auto norm = NormalizeKey(path);
        for (auto const& p : m_settings.pinnedFolders)
            if (NormalizeKey(p) == norm) return true;
        return false;
    }

    void SettingsStore::ReorderTagDefinitions(std::vector<std::wstring> const& orderedNames)
    {
        std::vector<TagDefinition> reordered;
        reordered.reserve(m_tagDefs.size());
        std::vector<bool> used(m_tagDefs.size(), false);
        for (auto const& name : orderedNames)
        {
            for (size_t i = 0; i < m_tagDefs.size(); ++i)
            {
                if (!used[i] && m_tagDefs[i].name == name)
                {
                    reordered.push_back(m_tagDefs[i]);
                    used[i] = true;
                    break;
                }
            }
        }
        for (size_t i = 0; i < m_tagDefs.size(); ++i)
        {
            if (!used[i]) reordered.push_back(m_tagDefs[i]);
        }
        m_tagDefs = std::move(reordered);
        Save();
        NotifyChanged();
    }

    void SettingsStore::SetSidebarFavoritesOrder(std::vector<std::wstring> order)
    {
        m_settings.sidebarFavoritesOrder = std::move(order);
        Save();
    }



    // ---------------------------------------------------------------------
    // Per-folder view & sort memory (macOS Finder style)
    // File: <config dir>\folder_views.txt, UTF-8, one folder per line:
    //   <path>\t<viewMode|->\t<sortColumn|->\t<sortAsc|->\t<lastUsed FILETIME>
    // ---------------------------------------------------------------------
    namespace
    {
        constexpr size_t kMaxFolderViewPrefs = 2000;
        constexpr wchar_t kFolderViewPrefsFile[] = L"folder_views.txt";

        uint64_t NowFileTimeTicks()
        {
            FILETIME ft{};
            GetSystemTimeAsFileTime(&ft);
            return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        }

        bool IsVirtualLocationPath(std::wstring const& p)
        {
            auto startsWithNoCase = [&](wchar_t const* prefix) {
                size_t n = wcslen(prefix);
                return p.size() >= n && _wcsnicmp(p.c_str(), prefix, n) == 0;
            };
            if (startsWithNoCase(L"founder://") || startsWithNoCase(L"TAG:") || startsWithNoCase(L"SEARCH:")) return true;
            if (startsWithNoCase(L"shell:") || startsWithNoCase(L"::")) return true;
            return _wcsicmp(p.c_str(), L"THIS_PC") == 0 || _wcsicmp(p.c_str(), L"RECENTS") == 0 || _wcsicmp(p.c_str(), L"APPS") == 0;
        }

        std::wstring TrimWs(std::wstring s)
        {
            auto ws = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
            size_t b = 0, e = s.size();
            while (b < e && ws(s[b])) ++b;
            while (e > b && ws(s[e - 1])) --e;
            return s.substr(b, e - b);
        }

        std::optional<int> ParseOptInt(std::string const& s, int lo, int hi)
        {
            if (s.empty() || s == "-") return std::nullopt;
            try { return std::clamp(std::stoi(s), lo, hi); } catch (...) { return std::nullopt; }
        }
    }

    std::wstring SettingsStore::NormalizeFolderPrefsKey(std::wstring path)
    {
        path = TrimWs(std::move(path));
        if (path.empty()) return path;

        if (path.size() >= 4 && _wcsnicmp(path.c_str(), L"zip:", 4) == 0)
        {
            // zip://<archive path>[|<internal path with '/'>]
            std::wstring rest = path.substr(4);
            while (!rest.empty() && (rest.front() == L'/' || rest.front() == L'\\')) rest.erase(rest.begin());
            auto bar = rest.find(L'|');
            std::wstring archive = (bar == std::wstring::npos) ? rest : rest.substr(0, bar);
            std::wstring inner = (bar == std::wstring::npos) ? L"" : rest.substr(bar + 1);
            std::replace(archive.begin(), archive.end(), L'/', L'\\');
            std::replace(inner.begin(), inner.end(), L'\\', L'/');
            while (archive.size() > 3 && archive.back() == L'\\') archive.pop_back();
            while (!inner.empty() && inner.back() == L'/') inner.pop_back();
            path = L"zip://" + archive + (inner.empty() ? L"" : L"|" + inner);
        }
        else if (!IsVirtualLocationPath(path))
        {
            std::replace(path.begin(), path.end(), L'/', L'\\');
            // Collapse duplicated separators, keeping the leading "\\" of UNC paths.
            std::wstring collapsed;
            collapsed.reserve(path.size());
            for (size_t i = 0; i < path.size(); ++i)
            {
                if (path[i] == L'\\' && !collapsed.empty() && collapsed.back() == L'\\' && !(i == 1 && collapsed.size() == 1))
                    continue;
                collapsed.push_back(path[i]);
            }
            path = std::move(collapsed);
            // Strip trailing separators except for drive roots like "C:\".
            while (path.size() > 3 && path.back() == L'\\') path.pop_back();
            if (path.size() == 2 && path[1] == L':') path.push_back(L'\\');
        }

        if (!path.empty())
            CharLowerBuffW(path.data(), static_cast<DWORD>(path.size()));
        return path;
    }

    void SettingsStore::LoadFolderViewPrefs()
    {
        m_folderViewPrefs.clear();
        m_folderKeyToOrigPath.clear();
        auto dir = std::filesystem::path(GetConfigDir());
        std::ifstream in(dir / kFolderViewPrefsFile, std::ios::binary);
        if (!in.is_open()) return;
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            std::vector<std::string> parts;
            size_t start = 0;
            while (true)
            {
                auto tab = line.find('\t', start);
                if (tab == std::string::npos) { parts.push_back(line.substr(start)); break; }
                parts.push_back(line.substr(start, tab - start));
                start = tab + 1;
            }
            if (parts.size() < 4) continue;
            auto orig = Utf8ToWide(parts[0]);
            auto key = NormalizeFolderPrefsKey(orig);
            if (key.empty()) continue;
            FolderViewPrefs fp;
            fp.viewMode = ParseOptInt(parts[1], 0, 3);
            fp.sortColumn = ParseOptInt(parts[2], 0, 8);
            if (parts[3] == "0") fp.sortAscending = false;
            else if (parts[3] == "1") fp.sortAscending = true;
            if (fp.sortColumn.has_value() != fp.sortAscending.has_value())
            {
                // Sort key and direction are always stored together.
                fp.sortColumn.reset();
                fp.sortAscending.reset();
            }
            if (parts.size() >= 5)
            {
                try { fp.lastUsed = std::stoull(parts[4]); } catch (...) { fp.lastUsed = 0; }
            }
            if (fp.Empty()) continue;
            m_folderViewPrefs[key] = fp;
            m_folderKeyToOrigPath[key] = orig;
        }
        TrimFolderViewPrefs();
    }

    void SettingsStore::TrimFolderViewPrefs()
    {
        if (m_folderViewPrefs.size() <= kMaxFolderViewPrefs) return;
        std::vector<std::pair<uint64_t, std::wstring>> order;
        order.reserve(m_folderViewPrefs.size());
        for (auto const& [k, v] : m_folderViewPrefs) order.emplace_back(v.lastUsed, k);
        std::sort(order.begin(), order.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
        size_t removeCount = m_folderViewPrefs.size() - kMaxFolderViewPrefs;
        for (size_t i = 0; i < removeCount; ++i)
        {
            m_folderViewPrefs.erase(order[i].second);
            m_folderKeyToOrigPath.erase(order[i].second);
        }
    }

    void SettingsStore::SaveFolderViewPrefs() const
    {
        auto dir = std::filesystem::path(GetConfigDir());
        auto target = dir / kFolderViewPrefsFile;
        auto tmp = dir / L"folder_views.txt.tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) return;
            out << "#v1\n";
            for (auto const& [k, fp] : m_folderViewPrefs)
            {
                if (fp.Empty()) continue;
                auto it = m_folderKeyToOrigPath.find(k);
                std::wstring const& outPath = (it != m_folderKeyToOrigPath.end() && !it->second.empty()) ? it->second : k;
                out << WideToUtf8(outPath) << "\t";
                if (fp.viewMode) out << *fp.viewMode; else out << "-";
                out << "\t";
                if (fp.sortColumn) out << *fp.sortColumn; else out << "-";
                out << "\t";
                if (fp.sortAscending) out << (*fp.sortAscending ? "1" : "0"); else out << "-";
                out << "\t" << fp.lastUsed << "\n";
            }
            out.flush();
            if (!out.good()) { out.close(); std::error_code ec; std::filesystem::remove(tmp, ec); return; }
        }
        // Atomic replace so a crash mid-write never leaves a truncated file.
        if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            std::error_code ec;
            std::filesystem::remove(tmp, ec);
        }
    }

    EffectiveFolderView SettingsStore::ResolveFolderView(std::wstring const& path) const
    {
        EffectiveFolderView eff;
        eff.viewMode = std::clamp(m_settings.lastViewMode, 0, 3);
        eff.sortColumn = std::clamp(m_settings.lastSortColumn, 0, 8);
        eff.sortAscending = m_settings.lastSortAsc;
        auto key = NormalizeFolderPrefsKey(path);
        if (key.empty()) return eff;
        auto it = m_folderViewPrefs.find(key);
        if (it == m_folderViewPrefs.end()) return eff;
        if (it->second.viewMode) eff.viewMode = std::clamp(*it->second.viewMode, 0, 3);
        if (it->second.sortColumn && it->second.sortAscending)
        {
            eff.sortColumn = std::clamp(*it->second.sortColumn, 0, 8);
            eff.sortAscending = *it->second.sortAscending;
        }
        return eff;
    }

    bool SettingsStore::HasFolderViewPrefs(std::wstring const& path) const
    {
        auto key = NormalizeFolderPrefsKey(path);
        if (key.empty()) return false;
        auto it = m_folderViewPrefs.find(key);
        return it != m_folderViewPrefs.end() && !it->second.Empty();
    }

    void SettingsStore::RememberFolderViewMode(std::wstring const& path, int viewMode)
    {
        auto key = NormalizeFolderPrefsKey(path);
        if (key.empty() || key.rfind(L"search:", 0) == 0) return;
        auto& fp = m_folderViewPrefs[key];
        fp.viewMode = std::clamp(viewMode, 0, 3);
        fp.lastUsed = NowFileTimeTicks();
        m_folderKeyToOrigPath[key] = TrimWs(path);
        TrimFolderViewPrefs();
        SaveFolderViewPrefs();
    }

    void SettingsStore::RememberFolderSort(std::wstring const& path, int sortColumn, bool sortAscending)
    {
        auto key = NormalizeFolderPrefsKey(path);
        if (key.empty() || key.rfind(L"search:", 0) == 0) return;
        auto& fp = m_folderViewPrefs[key];
        fp.sortColumn = std::clamp(sortColumn, 0, 8);
        fp.sortAscending = sortAscending;
        fp.lastUsed = NowFileTimeTicks();
        m_folderKeyToOrigPath[key] = TrimWs(path);
        TrimFolderViewPrefs();
        SaveFolderViewPrefs();
    }

    void SettingsStore::ClearFolderViewPrefs(std::wstring const& path)
    {
        auto key = NormalizeFolderPrefsKey(path);
        if (key.empty()) return;
        if (m_folderViewPrefs.erase(key) > 0)
        {
            m_folderKeyToOrigPath.erase(key);
            SaveFolderViewPrefs();
        }
    }

    void SettingsStore::SetGlobalViewSortDefaults(int viewMode, int sortColumn, bool sortAscending)
    {
        m_settings.lastViewMode = std::clamp(viewMode, 0, 3);
        m_settings.lastSortColumn = std::clamp(sortColumn, 0, 8);
        m_settings.lastSortAsc = sortAscending;
        Save();
    }

    void SettingsStore::NotifyChanged()
    {
        auto listenersCopy = m_listeners;
        for (auto const& [id, cb] : listenersCopy)
        {
            if (cb) cb();
        }
    }

    size_t SettingsStore::Subscribe(std::function<void()> cb)
    {
        size_t id = m_nextListenerId++;
        m_listeners[id] = std::move(cb);
        return id;
    }

    void SettingsStore::Unsubscribe(size_t id)
    {
        m_listeners.erase(id);
    }
}
