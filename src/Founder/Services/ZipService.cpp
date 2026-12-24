#include "pch.h"
#include "ZipService.h"
#include "I18n.h"

namespace FounderCore
{
    namespace
    {
        struct ZipCentralEntry
        {
            std::string rawNameBytes;      // Original raw entry name bytes (for tar fallback)
            std::wstring relPath;          // Normalized forward-slash relative path, no leading/trailing '/'
            std::wstring name;             // Leaf name
            std::wstring parentRelPath;    // Parent folder relPath ("" for root)
            uint16_t flags{ 0 };
            uint16_t method{ 0 };
            uint64_t compressedSize{ 0 };
            uint64_t uncompressedSize{ 0 };
            uint64_t localHeaderOffset{ 0 };
            FILETIME modifiedFt{};
            int64_t modifiedTicks{ 0 };
            bool isDirectory{ false };
            bool isImplicitDir{ false };
        };

        struct ZipArchiveIndex
        {
            std::wstring zipPath;
            uint64_t fileSize{ 0 };
            int64_t mtimeTicks{ 0 };
            std::vector<ZipCentralEntry> entries;
            std::unordered_map<std::wstring, size_t> pathToIndex; // lowercased relPath -> index
        };

        std::mutex g_zipCacheMutex;
        std::list<std::shared_ptr<ZipArchiveIndex>> g_zipCacheLru;
        constexpr size_t kMaxCachedArchives = 16;

        uint16_t ReadU16(uint8_t const* p)
        {
            return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
        }

        uint32_t ReadU32(uint8_t const* p)
        {
            return static_cast<uint32_t>(p[0])
                | (static_cast<uint32_t>(p[1]) << 8)
                | (static_cast<uint32_t>(p[2]) << 16)
                | (static_cast<uint32_t>(p[3]) << 24);
        }

        uint64_t ReadU64(uint8_t const* p)
        {
            return static_cast<uint64_t>(ReadU32(p)) | (static_cast<uint64_t>(ReadU32(p + 4)) << 32);
        }

        std::wstring ToLowerW(std::wstring s)
        {
            std::transform(s.begin(), s.end(), s.begin(), ::towlower);
            return s;
        }

        std::wstring NormalizeZipRelPath(std::wstring const& raw)
        {
            std::wstring out;
            out.reserve(raw.size());
            for (wchar_t ch : raw)
            {
                if (ch == L'\\') ch = L'/';
                if (ch == L'/' && (out.empty() || out.back() == L'/')) continue;
                out.push_back(ch);
            }
            while (!out.empty() && out.back() == L'/') out.pop_back();
            return out;
        }

        // Strict zip-slip sanitization: returns false if path contains '..', drive letter, or invalid segments
        bool SanitizeZipRelativePath(std::wstring const& raw, std::wstring& outClean)
        {
            outClean.clear();
            if (raw.empty()) return false;

            std::vector<std::wstring> parts;
            size_t i = 0;
            size_t n = raw.size();
            while (i < n)
            {
                while (i < n && (raw[i] == L'/' || raw[i] == L'\\')) ++i;
                if (i >= n) break;
                size_t start = i;
                while (i < n && raw[i] != L'/' && raw[i] != L'\\') ++i;
                std::wstring seg = raw.substr(start, i - start);
                if (seg.empty() || seg == L".") continue;
                if (seg == L"..") return false;
                if (seg.find(L':') != std::wstring::npos) return false;
                for (wchar_t ch : seg)
                {
                    if (ch < 32) return false;
                }
                parts.push_back(std::move(seg));
            }
            if (parts.empty()) return false;
            for (size_t k = 0; k < parts.size(); ++k)
            {
                if (k > 0) outClean.push_back(L'/');
                outClean += parts[k];
            }
            return true;
        }

        std::wstring DecodeZipEntryName(char const* bytes, size_t len, bool isUtf8Flag)
        {
            if (len == 0) return L"";
            auto tryCodePage = [&](UINT cp, DWORD flags) -> std::wstring
            {
                int need = MultiByteToWideChar(cp, flags, bytes, static_cast<int>(len), nullptr, 0);
                if (need <= 0) return L"";
                std::wstring out(static_cast<size_t>(need), L'\0');
                if (MultiByteToWideChar(cp, flags, bytes, static_cast<int>(len), out.data(), need) <= 0)
                    return L"";
                return out;
            };

            if (isUtf8Flag)
            {
                std::wstring s = tryCodePage(CP_UTF8, 0);
                if (!s.empty()) return s;
            }
            else
            {
                // Many modern tools emit UTF-8 without setting GP bit 11; try strict UTF-8 first
                std::wstring s = tryCodePage(CP_UTF8, MB_ERR_INVALID_CHARS);
                if (!s.empty()) return s;
            }
            // Fallback to Windows ANSI/GBK (CP_ACP) for legacy Chinese/Windows ZIPs
            std::wstring acp = tryCodePage(CP_ACP, 0);
            if (!acp.empty()) return acp;
            return tryCodePage(CP_OEMCP, 0);
        }

        FILETIME DosDateTimeToUtcFileTime(uint16_t dosDate, uint16_t dosTime)
        {
            FILETIME localFt{};
            FILETIME utcFt{};
            if (dosDate != 0 && DosDateTimeToFileTime(dosDate, dosTime, &localFt))
            {
                if (LocalFileTimeToFileTime(&localFt, &utcFt))
                    return utcFt;
                return localFt;
            }
            return utcFt;
        }

        int64_t FileTimeToTicks(FILETIME const& ft)
        {
            ULARGE_INTEGER uli{};
            uli.LowPart = ft.dwLowDateTime;
            uli.HighPart = ft.dwHighDateTime;
            return static_cast<int64_t>(uli.QuadPart);
        }

        bool ReadAt(HANDLE hFile, uint64_t offset, void* buffer, size_t bytesToRead)
        {
            LARGE_INTEGER li{};
            li.QuadPart = static_cast<LONGLONG>(offset);
            if (!SetFilePointerEx(hFile, li, nullptr, FILE_BEGIN)) return false;

            uint8_t* dst = static_cast<uint8_t*>(buffer);
            size_t totalRead = 0;
            while (totalRead < bytesToRead)
            {
                DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytesToRead - totalRead, 16u * 1024u * 1024u));
                DWORD got = 0;
                if (!ReadFile(hFile, dst + totalRead, chunk, &got, nullptr) || got == 0)
                    return false;
                totalRead += got;
            }
            return true;
        }

        // ==================== RFC 1951 Deflate Decoder (Unbounded Streaming Output) ====================
        struct BitReader
        {
            uint8_t const* data{ nullptr };
            size_t size{ 0 };
            size_t pos{ 0 };
            uint32_t bitBuf{ 0 };
            int bitCount{ 0 };

            bool Ensure(int n)
            {
                while (bitCount < n)
                {
                    if (pos >= size) return false;
                    bitBuf |= static_cast<uint32_t>(data[pos++]) << bitCount;
                    bitCount += 8;
                }
                return true;
            }

            uint32_t ReadBits(int n)
            {
                if (n == 0) return 0;
                if (!Ensure(n)) return 0;
                uint32_t val = bitBuf & ((1u << n) - 1u);
                bitBuf >>= n;
                bitCount -= n;
                return val;
            }

            void AlignByte()
            {
                bitBuf = 0;
                bitCount = 0;
            }
        };

        struct HuffmanTable
        {
            static constexpr int MaxBits = 15;
            int count[MaxBits + 1]{};
            std::vector<int> symbol;

            bool Build(uint8_t const* lengths, int numSymbols)
            {
                memset(count, 0, sizeof(count));
                for (int i = 0; i < numSymbols; ++i)
                {
                    if (lengths[i] > MaxBits) return false;
                    if (lengths[i] > 0) count[lengths[i]]++;
                }
                int offs[MaxBits + 1]{};
                int total = 0;
                for (int b = 1; b <= MaxBits; ++b)
                {
                    offs[b] = total;
                    total += count[b];
                }
                symbol.assign(static_cast<size_t>(std::max(1, total)), 0);
                for (int i = 0; i < numSymbols; ++i)
                {
                    if (lengths[i] > 0)
                        symbol[offs[lengths[i]]++] = i;
                }
                return true;
            }

            int Decode(BitReader& br) const
            {
                int code = 0;
                int first = 0;
                int index = 0;
                for (int len = 1; len <= MaxBits; ++len)
                {
                    if (!br.Ensure(1)) return -1;
                    code |= static_cast<int>(br.ReadBits(1));
                    int c = count[len];
                    if (code - c < first)
                        return symbol[static_cast<size_t>(index + (code - first))];
                    index += c;
                    first = (first + c) << 1;
                    code <<= 1;
                }
                return -1;
            }
        };

        bool WriteAllToHandle(HANDLE hOut, uint8_t const* data, size_t len)
        {
            size_t total = 0;
            while (total < len)
            {
                DWORD chunk = static_cast<DWORD>(std::min<size_t>(len - total, 16u * 1024u * 1024u));
                DWORD written = 0;
                if (!WriteFile(hOut, data + total, chunk, &written, nullptr) || written == 0)
                    return false;
                total += written;
            }
            return true;
        }

        // Streaming RFC 1951 inflate using a 64KB sliding window -> writes directly to output HANDLE
        bool InflateToHandle(uint8_t const* src, size_t srcLen, HANDLE hOut, std::atomic<bool> const* cancelFlag)
        {
            BitReader br{ src, srcLen, 0, 0, 0 };

            static constexpr size_t kWinSize = 65536;
            static constexpr size_t kWinMask = kWinSize - 1;
            std::vector<uint8_t> window(kWinSize, 0);
            size_t winPos = 0;
            size_t flushStart = 0;

            auto flushWindow = [&]() -> bool
            {
                if (winPos == flushStart) return true;
                if (winPos > flushStart)
                {
                    if (!WriteAllToHandle(hOut, window.data() + flushStart, winPos - flushStart))
                        return false;
                }
                else
                {
                    if (!WriteAllToHandle(hOut, window.data() + flushStart, kWinSize - flushStart))
                        return false;
                    if (winPos > 0 && !WriteAllToHandle(hOut, window.data(), winPos))
                        return false;
                }
                flushStart = winPos;
                return true;
            };

            auto emitByte = [&](uint8_t b) -> bool
            {
                window[winPos] = b;
                winPos = (winPos + 1) & kWinMask;
                if (((winPos - flushStart) & kWinMask) >= 32768)
                {
                    if (!flushWindow()) return false;
                }
                return true;
            };

            static constexpr int kLenBase[29] = {
                3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
            };
            static constexpr int kLenExtra[29] = {
                0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
            };
            static constexpr int kDistBase[30] = {
                1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
                1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
            };
            static constexpr int kDistExtra[30] = {
                0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
            };
            static constexpr int kOrder[19] = {
                16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
            };

            bool bfinal = false;
            size_t totalEmitted = 0;
            while (!bfinal)
            {
                if (cancelFlag && cancelFlag->load()) return false;
                if (!br.Ensure(3)) return false;
                bfinal = (br.ReadBits(1) != 0);
                uint32_t btype = br.ReadBits(2);

                if (btype == 0)
                {
                    br.AlignByte();
                    if (br.pos + 4 > br.size) return false;
                    uint16_t len = static_cast<uint16_t>(br.data[br.pos] | (br.data[br.pos + 1] << 8));
                    uint16_t nlen = static_cast<uint16_t>(br.data[br.pos + 2] | (br.data[br.pos + 3] << 8));
                    br.pos += 4;
                    if (static_cast<uint16_t>(~len) != nlen) return false;
                    if (br.pos + len > br.size) return false;
                    for (uint16_t k = 0; k < len; ++k)
                    {
                        if (!emitByte(br.data[br.pos++])) return false;
                    }
                    totalEmitted += len;
                }
                else if (btype == 1 || btype == 2)
                {
                    HuffmanTable litLenTab, distTab;
                    if (btype == 1)
                    {
                        uint8_t litLens[288];
                        for (int i = 0; i <= 143; ++i) litLens[i] = 8;
                        for (int i = 144; i <= 255; ++i) litLens[i] = 9;
                        for (int i = 256; i <= 279; ++i) litLens[i] = 7;
                        for (int i = 280; i <= 287; ++i) litLens[i] = 8;
                        uint8_t distLens[32];
                        for (int i = 0; i < 32; ++i) distLens[i] = 5;
                        if (!litLenTab.Build(litLens, 288) || !distTab.Build(distLens, 32)) return false;
                    }
                    else
                    {
                        if (!br.Ensure(14)) return false;
                        int hlit = static_cast<int>(br.ReadBits(5)) + 257;
                        int hdist = static_cast<int>(br.ReadBits(5)) + 1;
                        int hclen = static_cast<int>(br.ReadBits(4)) + 4;
                        if (hlit > 286 || hdist > 30) return false;

                        uint8_t codeLens[19]{};
                        for (int i = 0; i < hclen; ++i)
                        {
                            if (!br.Ensure(3)) return false;
                            codeLens[kOrder[i]] = static_cast<uint8_t>(br.ReadBits(3));
                        }
                        HuffmanTable codeTab;
                        if (!codeTab.Build(codeLens, 19)) return false;

                        std::vector<uint8_t> lengths(static_cast<size_t>(hlit + hdist), 0);
                        int idx = 0;
                        while (idx < hlit + hdist)
                        {
                            int sym = codeTab.Decode(br);
                            if (sym < 0) return false;
                            if (sym < 16)
                            {
                                lengths[static_cast<size_t>(idx++)] = static_cast<uint8_t>(sym);
                            }
                            else if (sym == 16)
                            {
                                if (idx == 0 || !br.Ensure(2)) return false;
                                int rep = static_cast<int>(br.ReadBits(2)) + 3;
                                uint8_t prev = lengths[static_cast<size_t>(idx - 1)];
                                while (rep-- > 0 && idx < hlit + hdist)
                                    lengths[static_cast<size_t>(idx++)] = prev;
                            }
                            else if (sym == 17)
                            {
                                if (!br.Ensure(3)) return false;
                                int rep = static_cast<int>(br.ReadBits(3)) + 3;
                                while (rep-- > 0 && idx < hlit + hdist)
                                    lengths[static_cast<size_t>(idx++)] = 0;
                            }
                            else if (sym == 18)
                            {
                                if (!br.Ensure(7)) return false;
                                int rep = static_cast<int>(br.ReadBits(7)) + 11;
                                while (rep-- > 0 && idx < hlit + hdist)
                                    lengths[static_cast<size_t>(idx++)] = 0;
                            }
                            else
                            {
                                return false;
                            }
                        }
                        if (!litLenTab.Build(lengths.data(), hlit) || !distTab.Build(lengths.data() + hlit, hdist))
                            return false;
                    }

                    for (;;)
                    {
                        int sym = litLenTab.Decode(br);
                        if (sym < 0) return false;
                        if (sym < 256)
                        {
                            if (!emitByte(static_cast<uint8_t>(sym))) return false;
                            ++totalEmitted;
                        }
                        else if (sym == 256)
                        {
                            break;
                        }
                        else
                        {
                            int lenIdx = sym - 257;
                            if (lenIdx < 0 || lenIdx >= 29) return false;
                            int extraLenBits = kLenExtra[lenIdx];
                            if (extraLenBits > 0 && !br.Ensure(extraLenBits)) return false;
                            int matchLen = kLenBase[lenIdx] + (extraLenBits > 0 ? static_cast<int>(br.ReadBits(extraLenBits)) : 0);

                            int distSym = distTab.Decode(br);
                            if (distSym < 0 || distSym >= 30) return false;
                            int extraDistBits = kDistExtra[distSym];
                            if (extraDistBits > 0 && !br.Ensure(extraDistBits)) return false;
                            size_t dist = static_cast<size_t>(kDistBase[distSym] + (extraDistBits > 0 ? static_cast<int>(br.ReadBits(extraDistBits)) : 0));
                            if (dist == 0 || dist > totalEmitted || dist > 32768) return false;

                            for (int k = 0; k < matchLen; ++k)
                            {
                                uint8_t b = window[(winPos - dist) & kWinMask];
                                if (!emitByte(b)) return false;
                            }
                            totalEmitted += static_cast<size_t>(matchLen);
                        }
                    }
                }
                else
                {
                    return false;
                }
            }

            return flushWindow();
        }

        // Parse Central Directory of a ZIP32/ZIP64 file
        std::shared_ptr<ZipArchiveIndex> LoadArchiveIndex(std::wstring const& zipPath)
        {
            HANDLE hFile = CreateFileW(
                zipPath.c_str(),
                GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL,
                nullptr);
            if (hFile == INVALID_HANDLE_VALUE) return nullptr;

            BY_HANDLE_FILE_INFORMATION fi{};
            if (!GetFileInformationByHandle(hFile, &fi))
            {
                CloseHandle(hFile);
                return nullptr;
            }
            uint64_t fileSize = (static_cast<uint64_t>(fi.nFileSizeHigh) << 32) | fi.nFileSizeLow;
            int64_t mtimeTicks = FileTimeToTicks(fi.ftLastWriteTime);
            std::wstring keyLower = ToLowerW(zipPath);

            // Check LRU cache
            {
                std::lock_guard<std::mutex> lock(g_zipCacheMutex);
                for (auto it = g_zipCacheLru.begin(); it != g_zipCacheLru.end(); ++it)
                {
                    if (ToLowerW((*it)->zipPath) == keyLower &&
                        (*it)->fileSize == fileSize &&
                        (*it)->mtimeTicks == mtimeTicks)
                    {
                        auto found = *it;
                        g_zipCacheLru.splice(g_zipCacheLru.begin(), g_zipCacheLru, it);
                        CloseHandle(hFile);
                        return found;
                    }
                }
            }

            if (fileSize < 22)
            {
                CloseHandle(hFile);
                return nullptr;
            }

            // Locate End of Central Directory (EOCD)
            size_t tailLen = static_cast<size_t>(std::min<uint64_t>(fileSize, 65557));
            uint64_t tailStart = fileSize - tailLen;
            std::vector<uint8_t> tail(tailLen);
            if (!ReadAt(hFile, tailStart, tail.data(), tailLen))
            {
                CloseHandle(hFile);
                return nullptr;
            }

            int64_t eocdRel = -1;
            for (int64_t i = static_cast<int64_t>(tailLen) - 22; i >= 0; --i)
            {
                if (ReadU32(tail.data() + i) == 0x06054b50u)
                {
                    uint16_t commentLen = ReadU16(tail.data() + i + 20);
                    if (static_cast<size_t>(i) + 22 + commentLen == tailLen)
                    {
                        eocdRel = i;
                        break;
                    }
                }
            }
            if (eocdRel < 0)
            {
                CloseHandle(hFile);
                return nullptr;
            }

            uint8_t const* eocd = tail.data() + eocdRel;
            uint64_t cdCount = ReadU16(eocd + 10);
            uint64_t cdSize = ReadU32(eocd + 12);
            uint64_t cdOffset = ReadU32(eocd + 16);
            uint64_t eocdAbsOffset = tailStart + static_cast<uint64_t>(eocdRel);

            // Check ZIP64 EOCD Locator if needed
            if (cdCount == 0xFFFFu || cdSize == 0xFFFFFFFFu || cdOffset == 0xFFFFFFFFu)
            {
                if (eocdAbsOffset >= 20)
                {
                    uint8_t loc[20]{};
                    if (ReadAt(hFile, eocdAbsOffset - 20, loc, 20) && ReadU32(loc) == 0x07064b50u)
                    {
                        uint64_t zip64EocdOff = ReadU64(loc + 8);
                        uint8_t z64[56]{};
                        if (zip64EocdOff + 56 <= fileSize && ReadAt(hFile, zip64EocdOff, z64, 56) && ReadU32(z64) == 0x06064b50u)
                        {
                            cdCount = ReadU64(z64 + 32);
                            cdSize = ReadU64(z64 + 40);
                            cdOffset = ReadU64(z64 + 48);
                        }
                    }
                }
            }

            // Sanity bounds
            if (cdOffset > fileSize || cdSize > fileSize - cdOffset || cdSize > 256ull * 1024ull * 1024ull)
            {
                CloseHandle(hFile);
                return nullptr;
            }

            std::vector<uint8_t> cd(static_cast<size_t>(cdSize));
            if (cdSize > 0 && !ReadAt(hFile, cdOffset, cd.data(), static_cast<size_t>(cdSize)))
            {
                CloseHandle(hFile);
                return nullptr;
            }
            CloseHandle(hFile);

            auto index = std::make_shared<ZipArchiveIndex>();
            index->zipPath = zipPath;
            index->fileSize = fileSize;
            index->mtimeTicks = mtimeTicks;

            auto ensureParentDirs = [&](std::wstring const& relPath, FILETIME const& childFt, int64_t childTicks)
            {
                size_t pos = 0;
                while ((pos = relPath.find(L'/', pos)) != std::wstring::npos)
                {
                    std::wstring dirRel = relPath.substr(0, pos);
                    std::wstring dirKey = ToLowerW(dirRel);
                    if (index->pathToIndex.find(dirKey) == index->pathToIndex.end())
                    {
                        ZipCentralEntry de;
                        de.relPath = dirRel;
                        auto slash = dirRel.rfind(L'/');
                        if (slash == std::wstring::npos)
                        {
                            de.name = dirRel;
                            de.parentRelPath.clear();
                        }
                        else
                        {
                            de.name = dirRel.substr(slash + 1);
                            de.parentRelPath = dirRel.substr(0, slash);
                        }
                        de.modifiedFt = childFt;
                        de.modifiedTicks = childTicks;
                        de.isDirectory = true;
                        de.isImplicitDir = true;
                        size_t idx = index->entries.size();
                        index->entries.push_back(std::move(de));
                        index->pathToIndex[dirKey] = idx;
                    }
                    ++pos;
                }
            };

            size_t pos = 0;
            while (pos + 46 <= cd.size())
            {
                uint8_t const* h = cd.data() + pos;
                if (ReadU32(h) != 0x02014b50u) break;

                uint16_t flags = ReadU16(h + 8);
                uint16_t method = ReadU16(h + 10);
                uint16_t dosTime = ReadU16(h + 12);
                uint16_t dosDate = ReadU16(h + 14);
                uint64_t compSize = ReadU32(h + 20);
                uint64_t uncompSize = ReadU32(h + 24);
                uint16_t nameLen = ReadU16(h + 28);
                uint16_t extraLen = ReadU16(h + 30);
                uint16_t commentLen = ReadU16(h + 32);
                uint32_t extAttr = ReadU32(h + 38);
                uint64_t localOff = ReadU32(h + 42);

                size_t nextPos = pos + 46 + nameLen + extraLen + commentLen;
                if (nextPos > cd.size()) break;

                // Parse ZIP64 extra field if any 32-bit field is 0xFFFFFFFF
                if (uncompSize == 0xFFFFFFFFu || compSize == 0xFFFFFFFFu || localOff == 0xFFFFFFFFu)
                {
                    size_t exPos = pos + 46 + nameLen;
                    size_t exEnd = exPos + extraLen;
                    while (exPos + 4 <= exEnd)
                    {
                        uint16_t headerId = ReadU16(cd.data() + exPos);
                        uint16_t dataSize = ReadU16(cd.data() + exPos + 2);
                        exPos += 4;
                        if (exPos + dataSize > exEnd) break;
                        if (headerId == 0x0001u)
                        {
                            size_t zPos = exPos;
                            if (uncompSize == 0xFFFFFFFFu && zPos + 8 <= exPos + dataSize)
                            {
                                uncompSize = ReadU64(cd.data() + zPos);
                                zPos += 8;
                            }
                            if (compSize == 0xFFFFFFFFu && zPos + 8 <= exPos + dataSize)
                            {
                                compSize = ReadU64(cd.data() + zPos);
                                zPos += 8;
                            }
                            if (localOff == 0xFFFFFFFFu && zPos + 8 <= exPos + dataSize)
                            {
                                localOff = ReadU64(cd.data() + zPos);
                                zPos += 8;
                            }
                            break;
                        }
                        exPos += dataSize;
                    }
                }

                char const* rawNamePtr = reinterpret_cast<char const*>(cd.data() + pos + 46);
                std::string rawBytes(rawNamePtr, nameLen);
                bool trailingSlash = (nameLen > 0 && (rawNamePtr[nameLen - 1] == '/' || rawNamePtr[nameLen - 1] == '\\'));
                bool isDir = trailingSlash || ((extAttr & 0x10u) != 0);

                std::wstring decodedName = DecodeZipEntryName(rawNamePtr, nameLen, (flags & 0x0800u) != 0);
                std::wstring cleanRel;
                if (SanitizeZipRelativePath(decodedName, cleanRel))
                {
                    FILETIME ft = DosDateTimeToUtcFileTime(dosDate, dosTime);
                    if (ft.dwLowDateTime == 0 && ft.dwHighDateTime == 0)
                        ft = fi.ftLastWriteTime;
                    int64_t ticks = FileTimeToTicks(ft);

                    ensureParentDirs(cleanRel, ft, ticks);

                    std::wstring key = ToLowerW(cleanRel);
                    auto existingIt = index->pathToIndex.find(key);
                    if (existingIt != index->pathToIndex.end())
                    {
                        auto& existing = index->entries[existingIt->second];
                        if (existing.isImplicitDir && isDir)
                        {
                            existing.isImplicitDir = false;
                            existing.modifiedFt = ft;
                            existing.modifiedTicks = ticks;
                            existing.rawNameBytes = std::move(rawBytes);
                        }
                    }
                    else
                    {
                        ZipCentralEntry e;
                        e.rawNameBytes = std::move(rawBytes);
                        e.relPath = cleanRel;
                        auto slash = cleanRel.rfind(L'/');
                        if (slash == std::wstring::npos)
                        {
                            e.name = cleanRel;
                            e.parentRelPath.clear();
                        }
                        else
                        {
                            e.name = cleanRel.substr(slash + 1);
                            e.parentRelPath = cleanRel.substr(0, slash);
                        }
                        e.flags = flags;
                        e.method = method;
                        e.compressedSize = compSize;
                        e.uncompressedSize = isDir ? 0 : uncompSize;
                        e.localHeaderOffset = localOff;
                        e.modifiedFt = ft;
                        e.modifiedTicks = ticks;
                        e.isDirectory = isDir;
                        size_t idx = index->entries.size();
                        index->entries.push_back(std::move(e));
                        index->pathToIndex[key] = idx;
                    }
                }

                pos = nextPos;
            }

            {
                std::lock_guard<std::mutex> lock(g_zipCacheMutex);
                g_zipCacheLru.push_front(index);
                while (g_zipCacheLru.size() > kMaxCachedArchives)
                    g_zipCacheLru.pop_back();
            }

            return index;
        }

        uint64_t Fnv1a64(std::wstring const& s)
        {
            uint64_t h = 14695981039346656037ull;
            for (wchar_t ch : s)
            {
                h ^= static_cast<uint64_t>(ch);
                h *= 1099511628211ull;
            }
            return h;
        }

        std::wstring HexU64(uint64_t v)
        {
            wchar_t buf[24]{};
            swprintf_s(buf, L"%016llx", static_cast<unsigned long long>(v));
            return buf;
        }

        // Verify destPath is strictly inside rootDir (belt-and-suspenders zip-slip guard)
        bool IsPathInsideRoot(std::filesystem::path const& rootDir, std::filesystem::path const& destPath)
        {
            std::error_code ec;
            auto normRoot = rootDir.lexically_normal();
            auto normDest = destPath.lexically_normal();
            std::wstring r = ToLowerW(normRoot.wstring());
            std::wstring d = ToLowerW(normDest.wstring());
            while (!r.empty() && (r.back() == L'\\' || r.back() == L'/')) r.pop_back();
            if (d.size() <= r.size()) return false;
            if (d.compare(0, r.size(), r) != 0) return false;
            return d[r.size()] == L'\\' || d[r.size()] == L'/';
        }

        bool ExtractSingleEntryWithTarFallback(std::wstring const& zipPath, std::wstring const& relPath, std::wstring const& outDir)
        {
            std::error_code ec;
            std::filesystem::create_directories(outDir, ec);
            std::wstring args = L"-x -f \"" + zipPath + L"\" -C \"" + outDir + L"\" \"" + relPath + L"\"";
            SHELLEXECUTEINFOW sei{};
            sei.cbSize = sizeof(sei);
            sei.fMask = SEE_MASK_NOCLOSEPROCESS;
            sei.lpFile = L"tar.exe";
            sei.lpParameters = args.c_str();
            sei.nShow = SW_HIDE;
            if (ShellExecuteExW(&sei) && sei.hProcess)
            {
                WaitForSingleObject(sei.hProcess, 60000);
                DWORD exitCode = 1;
                GetExitCodeProcess(sei.hProcess, &exitCode);
                CloseHandle(sei.hProcess);
                return exitCode == 0;
            }
            return false;
        }

        bool ExtractSingleEntryToFile(
            HANDLE hZip,
            std::wstring const& zipPath,
            ZipCentralEntry const& entry,
            std::filesystem::path const& destFile,
            std::atomic<bool> const* cancelFlag,
            std::wstring* outError)
        {
            if (entry.flags & 0x0001u)
            {
                if (outError) *outError = I18n::Tr(L"此压缩文件已加密，暂不支持直接解压。", L"This archive entry is encrypted and cannot be extracted directly.");
                return false;
            }

            std::error_code ec;
            std::filesystem::create_directories(destFile.parent_path(), ec);

            // Read Local File Header (30 bytes)
            uint8_t lfh[30]{};
            if (!ReadAt(hZip, entry.localHeaderOffset, lfh, 30) || ReadU32(lfh) != 0x04034b50u)
            {
                if (outError) *outError = I18n::Tr(L"压缩文件头损坏。", L"Corrupted ZIP local file header.");
                return false;
            }
            uint16_t lfhNameLen = ReadU16(lfh + 26);
            uint16_t lfhExtraLen = ReadU16(lfh + 28);
            uint64_t dataOffset = entry.localHeaderOffset + 30 + lfhNameLen + lfhExtraLen;

            // Unsupported compression method -> try Windows tar.exe fallback
            if (entry.method != 0 && entry.method != 8)
            {
                std::filesystem::path tempDir = destFile.parent_path() / (L".founder_tar_" + HexU64(GetTickCount64()));
                bool ok = ExtractSingleEntryWithTarFallback(zipPath, entry.relPath, tempDir.wstring());
                if (ok)
                {
                    std::filesystem::path relNative = std::filesystem::path(entry.relPath);
                    std::filesystem::path extracted = tempDir / relNative;
                    if (std::filesystem::exists(extracted, ec))
                    {
                        MoveFileExW(extracted.c_str(), destFile.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
                        std::filesystem::remove_all(tempDir, ec);
                        return true;
                    }
                }
                std::filesystem::remove_all(tempDir, ec);
                if (outError) *outError = I18n::Tr(L"不支持的 ZIP 压缩算法。", L"Unsupported ZIP compression method.");
                return false;
            }

            std::filesystem::path tmpFile = destFile;
            tmpFile += L".founder_tmp";

            HANDLE hOut = CreateFileW(
                tmpFile.c_str(),
                GENERIC_WRITE,
                0,
                nullptr,
                CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr);
            if (hOut == INVALID_HANDLE_VALUE)
            {
                if (outError) *outError = I18n::Tr(L"无法创建目标文件。", L"Failed to create destination file.");
                return false;
            }

            bool ok = false;
            if (entry.method == 0)
            {
                // Store: stream in 1 MB chunks
                ok = true;
                std::vector<uint8_t> buf(1024 * 1024);
                uint64_t remaining = entry.compressedSize;
                uint64_t curOff = dataOffset;
                while (remaining > 0)
                {
                    if (cancelFlag && cancelFlag->load()) { ok = false; break; }
                    size_t chunk = static_cast<size_t>(std::min<uint64_t>(remaining, buf.size()));
                    if (!ReadAt(hZip, curOff, buf.data(), chunk) || !WriteAllToHandle(hOut, buf.data(), chunk))
                    {
                        ok = false;
                        break;
                    }
                    curOff += chunk;
                    remaining -= chunk;
                }
            }
            else if (entry.method == 8)
            {
                // Deflate: read compressed stream and inflate directly to output HANDLE
                if (entry.compressedSize <= 512ull * 1024ull * 1024ull)
                {
                    std::vector<uint8_t> comp(static_cast<size_t>(entry.compressedSize));
                    if (entry.compressedSize == 0 || ReadAt(hZip, dataOffset, comp.data(), comp.size()))
                    {
                        ok = InflateToHandle(comp.data(), comp.size(), hOut, cancelFlag);
                    }
                }
            }

            if (ok && (entry.modifiedFt.dwLowDateTime != 0 || entry.modifiedFt.dwHighDateTime != 0))
            {
                SetFileTime(hOut, nullptr, nullptr, &entry.modifiedFt);
            }
            CloseHandle(hOut);

            if (!ok)
            {
                DeleteFileW(tmpFile.c_str());
                if (outError && outError->empty())
                    *outError = I18n::Tr(L"解压文件失败。", L"Failed to decompress file.");
                return false;
            }

            if (!MoveFileExW(tmpFile.c_str(), destFile.c_str(), MOVEFILE_REPLACE_EXISTING))
            {
                DeleteFileW(tmpFile.c_str());
                if (outError) *outError = I18n::Tr(L"无法写入目标文件。", L"Failed to finalize extracted file.");
                return false;
            }
            return true;
        }
    }

    bool ZipService::IsZipVirtualPath(std::wstring const& path)
    {
        return path.size() > 6 && _wcsnicmp(path.c_str(), kZipScheme, 6) == 0;
    }

    bool ZipService::IsZipFilePath(std::wstring const& path)
    {
        if (path.empty() || IsZipVirtualPath(path)) return false;
        if (path.size() < 5) return false;
        std::wstring ext = std::filesystem::path(path).extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
        if (ext != L".zip") return false;
        DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) return false;
        return (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
    }

    bool ZipService::IsExecutableExtension(std::wstring const& pathOrName)
    {
        std::wstring target = pathOrName;
        std::wstring zipFile, rel;
        if (ParseZipVirtualPath(pathOrName, zipFile, rel))
            target = rel;
        std::wstring ext = std::filesystem::path(target).extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
        return ext == L".exe" || ext == L".msi" || ext == L".msix" ||
               ext == L".bat" || ext == L".cmd" || ext == L".com" ||
               ext == L".ps1" || ext == L".vbs" || ext == L".js" ||
               ext == L".wsf" || ext == L".scr" || ext == L".pif";
    }

    std::wstring ZipService::MakeZipVirtualPath(std::wstring const& zipFilePath, std::wstring const& internalRelPath)
    {
        std::wstring normRel = NormalizeZipRelPath(internalRelPath);
        if (normRel.empty())
            return std::wstring(kZipScheme) + zipFilePath;
        return std::wstring(kZipScheme) + zipFilePath + L"|" + normRel;
    }

    bool ZipService::ParseZipVirtualPath(std::wstring const& virtualPath, std::wstring& outZipFilePath, std::wstring& outInternalRelPath)
    {
        outZipFilePath.clear();
        outInternalRelPath.clear();
        if (!IsZipVirtualPath(virtualPath)) return false;

        std::wstring rest = virtualPath.substr(6);
        auto bar = rest.find(L'|');
        if (bar == std::wstring::npos)
        {
            outZipFilePath = rest;
            return !outZipFilePath.empty();
        }
        outZipFilePath = rest.substr(0, bar);
        outInternalRelPath = NormalizeZipRelPath(rest.substr(bar + 1));
        return !outZipFilePath.empty();
    }

    std::wstring ZipService::GetParentPath(std::wstring const& virtualPath)
    {
        std::wstring zipFile, rel;
        if (!ParseZipVirtualPath(virtualPath, zipFile, rel))
            return L"";
        if (rel.empty())
        {
            std::filesystem::path p(zipFile);
            return p.has_parent_path() ? p.parent_path().wstring() : L"THIS_PC";
        }
        auto slash = rel.rfind(L'/');
        if (slash == std::wstring::npos)
            return MakeZipVirtualPath(zipFile, L"");
        return MakeZipVirtualPath(zipFile, rel.substr(0, slash));
    }

    std::wstring ZipService::GetDisplayName(std::wstring const& virtualPath)
    {
        std::wstring zipFile, rel;
        if (!ParseZipVirtualPath(virtualPath, zipFile, rel))
            return virtualPath;
        if (rel.empty())
        {
            std::filesystem::path p(zipFile);
            auto fn = p.filename().wstring();
            return fn.empty() ? zipFile : fn;
        }
        auto slash = rel.rfind(L'/');
        return (slash == std::wstring::npos) ? rel : rel.substr(slash + 1);
    }

    std::vector<std::pair<std::wstring, std::wstring>> ZipService::GetBreadcrumbs(std::wstring const& virtualPath)
    {
        std::vector<std::pair<std::wstring, std::wstring>> crumbs;
        std::wstring zipFile, rel;
        if (!ParseZipVirtualPath(virtualPath, zipFile, rel))
            return crumbs;

        // Real filesystem ancestors of the .zip file
        std::vector<std::filesystem::path> fsParts;
        std::filesystem::path p(zipFile);
        auto parent = p.parent_path();
        while (!parent.empty())
        {
            fsParts.push_back(parent);
            auto up = parent.parent_path();
            if (up == parent) break;
            parent = up;
        }
        std::reverse(fsParts.begin(), fsParts.end());
        for (auto const& fp : fsParts)
        {
            std::wstring s = fp.wstring();
            std::wstring label = FileSystemService::GetLocalizedFolderName(s);
            if (label.empty()) label = fp.filename().wstring();
            if (label.empty()) label = s;
            crumbs.emplace_back(std::move(label), std::move(s));
        }

        // The .zip file itself
        std::wstring zipName = p.filename().wstring();
        if (zipName.empty()) zipName = zipFile;
        crumbs.emplace_back(zipName, MakeZipVirtualPath(zipFile, L""));

        // Subfolders inside the .zip
        if (!rel.empty())
        {
            size_t start = 0;
            while (start < rel.size())
            {
                auto slash = rel.find(L'/', start);
                std::wstring seg = (slash == std::wstring::npos) ? rel.substr(start) : rel.substr(start, slash - start);
                std::wstring prefix = (slash == std::wstring::npos) ? rel : rel.substr(0, slash);
                if (!seg.empty())
                    crumbs.emplace_back(seg, MakeZipVirtualPath(zipFile, prefix));
                if (slash == std::wstring::npos) break;
                start = slash + 1;
            }
        }
        return crumbs;
    }

    std::vector<FileEntry> ZipService::ListDirectory(std::wstring const& virtualPath, bool showExtensions)
    {
        std::vector<FileEntry> items;
        std::wstring zipFile, rel;
        if (!ParseZipVirtualPath(virtualPath, zipFile, rel))
            return items;

        auto index = LoadArchiveIndex(zipFile);
        if (!index) return items;

        std::wstring relLower = ToLowerW(rel);
        for (auto const& e : index->entries)
        {
            if (ToLowerW(e.parentRelPath) != relLower) continue;

            FileEntry fe;
            fe.isDirectory = e.isDirectory;
            fe.fullPath = MakeZipVirtualPath(zipFile, e.relPath);
            fe.modifiedTicks = e.modifiedTicks;
            fe.createdTicks = e.modifiedTicks;
            fe.accessedTicks = e.modifiedTicks;
            fe.dateModifiedText = FileSystemService::FormatFileTime(e.modifiedFt);
            fe.dateCreatedText = fe.dateModifiedText;

            if (e.isDirectory)
            {
                fe.name = e.name;
                fe.kind = I18n::Tr(L"文件夹", L"Folder");
                fe.sizeText = L"--";
                fe.iconGlyph = L"\uE8B7";
            }
            else
            {
                std::filesystem::path np(e.name);
                fe.extension = np.extension().wstring();
                std::transform(fe.extension.begin(), fe.extension.end(), fe.extension.begin(), ::towlower);
                fe.name = showExtensions ? e.name : (np.stem().wstring().empty() ? e.name : np.stem().wstring());
                fe.sizeBytes = e.uncompressedSize;
                fe.sizeText = FileSystemService::FormatSize(e.uncompressedSize);
                fe.kind = FileSystemService::GetFileKind(e.name, false);
                fe.iconGlyph = FileSystemService::GetGlyphForExtension(fe.extension, false);
            }
            items.push_back(std::move(fe));
        }

        return items;
    }

    DetailedFileInfo ZipService::GetDetailedInfo(std::wstring const& virtualPath)
    {
        DetailedFileInfo info{};
        info.fullPath = virtualPath;
        info.isReadOnly = true;

        std::wstring zipFile, rel;
        if (!ParseZipVirtualPath(virtualPath, zipFile, rel))
            return info;

        if (rel.empty())
        {
            // Root of the ZIP archive itself
            info = FileSystemService::GetDetailedInfo(zipFile);
            info.fullPath = virtualPath;
            info.isDirectory = true;
            info.isReadOnly = true;
            return info;
        }

        auto index = LoadArchiveIndex(zipFile);
        if (!index)
        {
            info.name = GetDisplayName(virtualPath);
            return info;
        }

        auto it = index->pathToIndex.find(ToLowerW(rel));
        if (it == index->pathToIndex.end())
        {
            info.name = GetDisplayName(virtualPath);
            return info;
        }

        auto const& e = index->entries[it->second];
        info.name = e.name;
        info.isDirectory = e.isDirectory;
        info.sizeBytes = e.uncompressedSize;
        info.sizeText = e.isDirectory ? I18n::Tr(L"正在计算...", L"Calculating...") : FileSystemService::FormatSize(e.uncompressedSize);
        info.modifiedText = FileSystemService::FormatFileTimeDetailed(e.modifiedFt);
        info.createdText = info.modifiedText;
        info.accessedText = info.modifiedText;
        info.kind = e.isDirectory ? I18n::Tr(L"文件夹", L"Folder") : FileSystemService::GetFileKind(e.name, false);
        info.defaultAppName = e.isDirectory ? L"Founder" : FileSystemService::GetDefaultAppFriendlyName(e.name);
        return info;
    }

    void ZipService::ComputeFolderStats(std::wstring const& virtualPath, std::atomic<bool> const& cancelFlag, uint64_t& outBytes, uint64_t& outItemCount)
    {
        outBytes = 0;
        outItemCount = 0;
        std::wstring zipFile, rel;
        if (!ParseZipVirtualPath(virtualPath, zipFile, rel))
            return;

        auto index = LoadArchiveIndex(zipFile);
        if (!index) return;

        std::wstring prefixLower = ToLowerW(rel);
        if (!prefixLower.empty()) prefixLower.push_back(L'/');

        for (auto const& e : index->entries)
        {
            if (cancelFlag.load()) return;
            if (prefixLower.empty())
            {
                ++outItemCount;
                if (!e.isDirectory) outBytes += e.uncompressedSize;
            }
            else
            {
                std::wstring pLower = ToLowerW(e.relPath);
                if (pLower.size() > prefixLower.size() && pLower.compare(0, prefixLower.size(), prefixLower) == 0)
                {
                    ++outItemCount;
                    if (!e.isDirectory) outBytes += e.uncompressedSize;
                }
            }
        }
    }

    bool ZipService::ExtractEntryToTempCache(std::wstring const& virtualPath, std::wstring& outExtractedPath, std::wstring* outError)
    {
        outExtractedPath.clear();
        std::wstring zipFile, rel;
        if (!ParseZipVirtualPath(virtualPath, zipFile, rel) || rel.empty())
        {
            if (outError) *outError = I18n::Tr(L"无效的压缩文件路径。", L"Invalid ZIP virtual path.");
            return false;
        }

        auto index = LoadArchiveIndex(zipFile);
        if (!index)
        {
            if (outError) *outError = I18n::Tr(L"无法读取压缩文件。", L"Failed to read ZIP archive.");
            return false;
        }

        auto it = index->pathToIndex.find(ToLowerW(rel));
        if (it == index->pathToIndex.end())
        {
            if (outError) *outError = I18n::Tr(L"在压缩文件中找不到该项目。", L"Entry not found in ZIP archive.");
            return false;
        }

        auto const& entry = index->entries[it->second];
        if (entry.isDirectory)
        {
            if (outError) *outError = I18n::Tr(L"无法作为单个文件提取文件夹。", L"Cannot extract a folder as a single file.");
            return false;
        }

        wchar_t tempBuf[MAX_PATH]{};
        DWORD tlen = GetTempPathW(MAX_PATH, tempBuf);
        if (tlen == 0) return false;

        std::wstring hashInput = ToLowerW(zipFile) + L"#" + std::to_wstring(index->fileSize) + L"#" + std::to_wstring(index->mtimeTicks);
        std::filesystem::path cacheRoot = std::filesystem::path(tempBuf) / L"Founder" / L"ZipCache" / HexU64(Fnv1a64(hashInput));

        std::wstring relNative = entry.relPath;
        for (auto& ch : relNative) { if (ch == L'/') ch = L'\\'; }
        std::filesystem::path destFile = cacheRoot / relNative;
        if (!IsPathInsideRoot(cacheRoot, destFile))
        {
            if (outError) *outError = I18n::Tr(L"检测到不安全的压缩文件路径。", L"Unsafe path detected inside ZIP archive.");
            return false;
        }

        // Reuse cached file if already extracted with matching size
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(destFile.c_str(), GetFileExInfoStandard, &fad) &&
            (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
        {
            uint64_t existingSize = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            if (existingSize == entry.uncompressedSize)
            {
                outExtractedPath = destFile.wstring();
                return true;
            }
        }

        HANDLE hZip = CreateFileW(
            zipFile.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (hZip == INVALID_HANDLE_VALUE)
        {
            if (outError) *outError = I18n::Tr(L"无法打开压缩文件。", L"Failed to open ZIP archive.");
            return false;
        }

        bool ok = ExtractSingleEntryToFile(hZip, zipFile, entry, destFile, nullptr, outError);
        CloseHandle(hZip);
        if (ok) outExtractedPath = destFile.wstring();
        return ok;
    }

    bool ZipService::ExtractAll(
        std::wstring const& zipFilePath,
        std::wstring const& destDir,
        std::atomic<bool> const& cancelFlag,
        ProgressCallback onProgress,
        std::wstring* outError)
    {
        auto index = LoadArchiveIndex(zipFilePath);
        if (!index)
        {
            if (outError) *outError = I18n::Tr(L"无法读取压缩文件。", L"Failed to read ZIP archive.");
            return false;
        }

        std::error_code ec;
        std::filesystem::path rootDir(destDir);
        std::filesystem::create_directories(rootDir, ec);
        if (ec)
        {
            if (outError) *outError = I18n::Tr(L"无法创建目标文件夹。", L"Failed to create destination folder.");
            return false;
        }

        HANDLE hZip = CreateFileW(
            zipFilePath.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (hZip == INVALID_HANDLE_VALUE)
        {
            if (outError) *outError = I18n::Tr(L"无法打开压缩文件。", L"Failed to open ZIP archive.");
            return false;
        }

        uint64_t totalItems = index->entries.size();
        uint64_t doneItems = 0;
        bool allOk = true;

        for (auto const& entry : index->entries)
        {
            if (cancelFlag.load())
            {
                allOk = false;
                break;
            }

            std::wstring relNative = entry.relPath;
            for (auto& ch : relNative) { if (ch == L'/') ch = L'\\'; }
            std::filesystem::path destPath = rootDir / relNative;
            if (!IsPathInsideRoot(rootDir, destPath))
            {
                ++doneItems;
                continue;
            }

            if (onProgress)
                onProgress(doneItems, totalItems, entry.name);

            if (entry.isDirectory)
            {
                std::filesystem::create_directories(destPath, ec);
            }
            else
            {
                std::wstring itemErr;
                if (!ExtractSingleEntryToFile(hZip, zipFilePath, entry, destPath, &cancelFlag, &itemErr))
                {
                    if (outError && outError->empty()) *outError = itemErr;
                    allOk = false;
                    break;
                }
            }
            ++doneItems;
        }

        CloseHandle(hZip);
        if (onProgress && allOk)
            onProgress(totalItems, totalItems, L"");
        return allOk;
    }

    std::wstring ZipService::GetDefaultExtractDestination(std::wstring const& zipFilePath)
    {
        std::filesystem::path zp(zipFilePath);
        std::wstring stem = zp.stem().wstring();
        if (stem.empty()) stem = I18n::Tr(L"已解压", L"Extracted");
        return (zp.parent_path() / stem).wstring();
    }

    void ZipService::ClearCache()
    {
        std::lock_guard<std::mutex> lock(g_zipCacheMutex);
        g_zipCacheLru.clear();
    }
}
