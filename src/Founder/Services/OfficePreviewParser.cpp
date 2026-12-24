#include "pch.h"
#include "OfficePreviewParser.h"

namespace FounderCore
{
    namespace
    {
        std::wstring Utf8ToWide(std::string const& s)
        {
            if (s.empty()) return L"";
            int need = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
            if (need <= 0)
            {
                need = MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
                if (need <= 0) return L"";
                std::wstring out(static_cast<size_t>(need), L'\0');
                MultiByteToWideChar(CP_ACP, 0, s.data(), static_cast<int>(s.size()), out.data(), need);
                return out;
            }
            std::wstring out(static_cast<size_t>(need), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), need);
            return out;
        }

        // ==================== Compact RFC 1951 Deflate Decoder ====================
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

        bool InflateRaw(uint8_t const* src, size_t srcLen, std::vector<uint8_t>& out, size_t maxOut = 32 * 1024 * 1024)
        {
            BitReader br{ src, srcLen, 0, 0, 0 };
            out.clear();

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
            while (!bfinal)
            {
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
                    if (out.size() + len > maxOut) return false;
                    out.insert(out.end(), br.data + br.pos, br.data + br.pos + len);
                    br.pos += len;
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
                        litLenTab.Build(litLens, 288);
                        distTab.Build(distLens, 32);
                    }
                    else
                    {
                        int hlit = static_cast<int>(br.ReadBits(5)) + 257;
                        int hdist = static_cast<int>(br.ReadBits(5)) + 1;
                        int hclen = static_cast<int>(br.ReadBits(4)) + 4;
                        if (hlit > 286 || hdist > 30) return false;

                        uint8_t codeLens[19]{};
                        for (int i = 0; i < hclen; ++i)
                            codeLens[kOrder[i]] = static_cast<uint8_t>(br.ReadBits(3));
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
                                lengths[idx++] = static_cast<uint8_t>(sym);
                            }
                            else if (sym == 16)
                            {
                                if (idx == 0) return false;
                                int rep = static_cast<int>(br.ReadBits(2)) + 3;
                                uint8_t prev = lengths[idx - 1];
                                while (rep-- > 0 && idx < hlit + hdist) lengths[idx++] = prev;
                            }
                            else if (sym == 17)
                            {
                                int rep = static_cast<int>(br.ReadBits(3)) + 3;
                                while (rep-- > 0 && idx < hlit + hdist) lengths[idx++] = 0;
                            }
                            else if (sym == 18)
                            {
                                int rep = static_cast<int>(br.ReadBits(7)) + 11;
                                while (rep-- > 0 && idx < hlit + hdist) lengths[idx++] = 0;
                            }
                            else return false;
                        }
                        if (!litLenTab.Build(lengths.data(), hlit)) return false;
                        if (!distTab.Build(lengths.data() + hlit, hdist)) return false;
                    }

                    while (true)
                    {
                        int sym = litLenTab.Decode(br);
                        if (sym < 0) return false;
                        if (sym < 256)
                        {
                            if (out.size() >= maxOut) return true;
                            out.push_back(static_cast<uint8_t>(sym));
                        }
                        else if (sym == 256)
                        {
                            break;
                        }
                        else
                        {
                            int lenIdx = sym - 257;
                            if (lenIdx < 0 || lenIdx >= 29) return false;
                            int length = kLenBase[lenIdx] + static_cast<int>(br.ReadBits(kLenExtra[lenIdx]));
                            int distSym = distTab.Decode(br);
                            if (distSym < 0 || distSym >= 30) return false;
                            int dist = kDistBase[distSym] + static_cast<int>(br.ReadBits(kDistExtra[distSym]));
                            if (dist <= 0 || static_cast<size_t>(dist) > out.size()) return false;
                            for (int i = 0; i < length; ++i)
                            {
                                if (out.size() >= maxOut) return true;
                                out.push_back(out[out.size() - static_cast<size_t>(dist)]);
                            }
                        }
                    }
                }
                else
                {
                    return false;
                }
            }
            return true;
        }

        // ==================== Minimal ZIP Reader ====================
        struct ZipEntryInfo
        {
            std::string name;
            uint16_t method{ 0 };
            uint32_t compSize{ 0 };
            uint32_t uncompSize{ 0 };
            uint32_t localHeaderOffset{ 0 };
        };

        class ZipArchive
        {
        public:
            bool Open(std::wstring const& path)
            {
                std::ifstream ifs(std::filesystem::path(path), std::ios::binary | std::ios::ate);
                if (!ifs) return false;
                auto sz = ifs.tellg();
                if (sz < 22 || sz > 128 * 1024 * 1024) return false;
                m_buf.resize(static_cast<size_t>(sz));
                ifs.seekg(0, std::ios::beg);
                ifs.read(reinterpret_cast<char*>(m_buf.data()), sz);
                if (!ifs) return false;

                // Locate End of Central Directory (0x06054b50)
                size_t searchStart = m_buf.size() > 65557 ? m_buf.size() - 65557 : 0;
                size_t eocd = std::string::npos;
                for (size_t i = m_buf.size() - 22; ; --i)
                {
                    if (ReadU32(i) == 0x06054b50u) { eocd = i; break; }
                    if (i == searchStart) break;
                }
                if (eocd == std::string::npos) return false;

                uint16_t totalEntries = ReadU16(eocd + 10);
                uint32_t cdSize = ReadU32(eocd + 12);
                uint32_t cdOffset = ReadU32(eocd + 16);
                if (static_cast<size_t>(cdOffset) + cdSize > m_buf.size()) return false;

                size_t p = cdOffset;
                for (uint16_t i = 0; i < totalEntries && p + 46 <= m_buf.size(); ++i)
                {
                    if (ReadU32(p) != 0x02014b50u) break;
                    ZipEntryInfo info;
                    info.method = ReadU16(p + 10);
                    info.compSize = ReadU32(p + 20);
                    info.uncompSize = ReadU32(p + 24);
                    uint16_t nameLen = ReadU16(p + 28);
                    uint16_t extraLen = ReadU16(p + 30);
                    uint16_t commentLen = ReadU16(p + 32);
                    info.localHeaderOffset = ReadU32(p + 42);
                    if (p + 46 + nameLen > m_buf.size()) break;
                    info.name.assign(reinterpret_cast<char const*>(m_buf.data() + p + 46), nameLen);
                    m_entries.push_back(std::move(info));
                    p += 46 + nameLen + extraLen + commentLen;
                }
                return !m_entries.empty();
            }

            std::vector<ZipEntryInfo> const& Entries() const { return m_entries; }

            bool ReadEntry(std::string const& name, std::vector<uint8_t>& out) const
            {
                for (auto const& e : m_entries)
                {
                    if (_stricmp(e.name.c_str(), name.c_str()) == 0)
                        return Extract(e, out);
                }
                return false;
            }

            bool Extract(ZipEntryInfo const& e, std::vector<uint8_t>& out) const
            {
                size_t off = e.localHeaderOffset;
                if (off + 30 > m_buf.size() || ReadU32(off) != 0x04034b50u) return false;
                uint16_t nameLen = ReadU16(off + 26);
                uint16_t extraLen = ReadU16(off + 28);
                size_t dataOff = off + 30 + nameLen + extraLen;
                if (dataOff + e.compSize > m_buf.size()) return false;

                if (e.method == 0)
                {
                    out.assign(m_buf.begin() + dataOff, m_buf.begin() + dataOff + e.compSize);
                    return true;
                }
                if (e.method == 8)
                {
                    return InflateRaw(m_buf.data() + dataOff, e.compSize, out);
                }
                return false;
            }

        private:
            uint16_t ReadU16(size_t o) const
            {
                return static_cast<uint16_t>(m_buf[o] | (m_buf[o + 1] << 8));
            }
            uint32_t ReadU32(size_t o) const
            {
                return static_cast<uint32_t>(m_buf[o]) |
                       (static_cast<uint32_t>(m_buf[o + 1]) << 8) |
                       (static_cast<uint32_t>(m_buf[o + 2]) << 16) |
                       (static_cast<uint32_t>(m_buf[o + 3]) << 24);
            }

            std::vector<uint8_t> m_buf;
            std::vector<ZipEntryInfo> m_entries;
        };

        // ==================== Lightweight XML Helpers ====================
        std::wstring UnescapeXml(std::string const& raw)
        {
            std::string dec;
            dec.reserve(raw.size());
            for (size_t i = 0; i < raw.size(); ++i)
            {
                if (raw[i] == '&')
                {
                    auto semi = raw.find(';', i + 1);
                    if (semi != std::string::npos && semi - i <= 10)
                    {
                        std::string ent = raw.substr(i + 1, semi - i - 1);
                        if (ent == "amp") { dec.push_back('&'); i = semi; continue; }
                        if (ent == "lt") { dec.push_back('<'); i = semi; continue; }
                        if (ent == "gt") { dec.push_back('>'); i = semi; continue; }
                        if (ent == "quot") { dec.push_back('"'); i = semi; continue; }
                        if (ent == "apos") { dec.push_back('\''); i = semi; continue; }
                        if (!ent.empty() && ent[0] == '#')
                        {
                            uint32_t cp = 0;
                            if (ent.size() > 2 && (ent[1] == 'x' || ent[1] == 'X'))
                                cp = static_cast<uint32_t>(strtoul(ent.c_str() + 2, nullptr, 16));
                            else
                                cp = static_cast<uint32_t>(strtoul(ent.c_str() + 1, nullptr, 10));
                            if (cp > 0 && cp < 0x80)
                            {
                                dec.push_back(static_cast<char>(cp));
                                i = semi;
                                continue;
                            }
                            else if (cp >= 0x80 && cp < 0x800)
                            {
                                dec.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                                dec.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                                i = semi;
                                continue;
                            }
                            else if (cp >= 0x800 && cp <= 0xFFFF)
                            {
                                dec.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                                dec.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                dec.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                                i = semi;
                                continue;
                            }
                        }
                    }
                }
                dec.push_back(raw[i]);
            }
            return Utf8ToWide(dec);
        }

        std::string GetXmlAttr(std::string const& tag, std::string const& attrName)
        {
            std::string needle1 = attrName + "=\"";
            auto pos = tag.find(needle1);
            char quote = '"';
            if (pos == std::string::npos)
            {
                needle1 = attrName + "='";
                pos = tag.find(needle1);
                quote = '\'';
            }
            if (pos == std::string::npos) return "";
            size_t start = pos + needle1.size();
            auto end = tag.find(quote, start);
            if (end == std::string::npos) return "";
            return tag.substr(start, end - start);
        }

        std::wstring ExtractTagTexts(std::string const& xml, std::string const& textTag)
        {
            std::wstring result;
            std::string openPrefix = "<" + textTag;
            std::string closeTag = "</" + textTag + ">";
            size_t pos = 0;
            while (pos < xml.size())
            {
                auto tStart = xml.find(openPrefix, pos);
                if (tStart == std::string::npos) break;
                char nextCh = (tStart + openPrefix.size() < xml.size()) ? xml[tStart + openPrefix.size()] : '\0';
                if (nextCh != '>' && nextCh != ' ' && nextCh != '/')
                {
                    pos = tStart + openPrefix.size();
                    continue;
                }
                auto gt = xml.find('>', tStart);
                if (gt == std::string::npos) break;
                if (gt > tStart && xml[gt - 1] == '/')
                {
                    pos = gt + 1;
                    continue;
                }
                auto tEnd = xml.find(closeTag, gt + 1);
                if (tEnd == std::string::npos) break;
                result += UnescapeXml(xml.substr(gt + 1, tEnd - gt - 1));
                pos = tEnd + closeTag.size();
            }
            return result;
        }

        std::wstring TrimWide(std::wstring const& s)
        {
            size_t a = 0;
            while (a < s.size() && iswspace(s[a])) ++a;
            size_t b = s.size();
            while (b > a && iswspace(s[b - 1])) --b;
            return s.substr(a, b - a);
        }

        int ColLettersToIndex(std::string const& ref)
        {
            int idx = 0;
            for (char ch : ref)
            {
                if (ch >= 'A' && ch <= 'Z') idx = idx * 26 + (ch - 'A' + 1);
                else if (ch >= 'a' && ch <= 'z') idx = idx * 26 + (ch - 'a' + 1);
                else break;
            }
            return idx > 0 ? idx - 1 : -1;
        }
    }

    // ==================== DOCX Parser ====================
    DocxDocument OfficePreviewParser::ParseDocx(std::wstring const& path)
    {
        DocxDocument doc;
        ZipArchive zip;
        if (!zip.Open(path)) return doc;

        std::vector<uint8_t> raw;
        if (!zip.ReadEntry("word/document.xml", raw)) return doc;
        std::string xml(reinterpret_cast<char const*>(raw.data()), raw.size());

        auto bodyStart = xml.find("<w:body");
        if (bodyStart == std::string::npos) bodyStart = 0;
        else
        {
            auto gt = xml.find('>', bodyStart);
            if (gt != std::string::npos) bodyStart = gt + 1;
        }

        size_t pos = bodyStart;
        while (pos < xml.size() && doc.blocks.size() < 400)
        {
            auto pPos = xml.find("<w:p", pos);
            auto tblPos = xml.find("<w:tbl", pos);
            if (pPos == std::string::npos && tblPos == std::string::npos) break;

            // Validate tag boundary
            while (pPos != std::string::npos)
            {
                char nc = (pPos + 4 < xml.size()) ? xml[pPos + 4] : '\0';
                if (nc == '>' || nc == ' ' || nc == '/') break;
                pPos = xml.find("<w:p", pPos + 4);
            }
            while (tblPos != std::string::npos)
            {
                char nc = (tblPos + 6 < xml.size()) ? xml[tblPos + 6] : '\0';
                if (nc == '>' || nc == ' ' || nc == '/') break;
                tblPos = xml.find("<w:tbl", tblPos + 6);
            }
            if (pPos == std::string::npos && tblPos == std::string::npos) break;

            if (tblPos != std::string::npos && (pPos == std::string::npos || tblPos < pPos))
            {
                auto tblEnd = xml.find("</w:tbl>", tblPos);
                if (tblEnd == std::string::npos) break;
                std::string tblXml = xml.substr(tblPos, tblEnd - tblPos + 8);
                DocxBlock blk;
                blk.kind = DocxBlock::Kind::Table;

                size_t rPos = 0;
                while (blk.tableRows.size() < 60)
                {
                    auto trStart = tblXml.find("<w:tr", rPos);
                    if (trStart == std::string::npos) break;
                    auto trEnd = tblXml.find("</w:tr>", trStart);
                    if (trEnd == std::string::npos) break;
                    std::string trXml = tblXml.substr(trStart, trEnd - trStart);

                    std::vector<std::wstring> row;
                    size_t cPos = 0;
                    while (row.size() < 16)
                    {
                        auto tcStart = trXml.find("<w:tc", cPos);
                        if (tcStart == std::string::npos) break;
                        auto tcEnd = trXml.find("</w:tc>", tcStart);
                        if (tcEnd == std::string::npos) break;
                        std::string tcXml = trXml.substr(tcStart, tcEnd - tcStart);
                        row.push_back(TrimWide(ExtractTagTexts(tcXml, "w:t")));
                        cPos = tcEnd + 7;
                    }
                    if (!row.empty()) blk.tableRows.push_back(std::move(row));
                    rPos = trEnd + 7;
                }
                if (!blk.tableRows.empty())
                    doc.blocks.push_back(std::move(blk));
                pos = tblEnd + 8;
            }
            else
            {
                auto gt = xml.find('>', pPos);
                if (gt == std::string::npos) break;
                if (xml[gt - 1] == '/') { pos = gt + 1; continue; }
                auto pEnd = xml.find("</w:p>", gt + 1);
                if (pEnd == std::string::npos) break;
                std::string pXml = xml.substr(pPos, pEnd - pPos + 6);

                std::wstring text = TrimWide(ExtractTagTexts(pXml, "w:t"));
                if (!text.empty())
                {
                    DocxBlock blk;
                    blk.kind = DocxBlock::Kind::Paragraph;
                    auto stPos = pXml.find("<w:pStyle");
                    if (stPos != std::string::npos)
                    {
                        auto stEnd = pXml.find('>', stPos);
                        if (stEnd != std::string::npos)
                        {
                            std::string val = GetXmlAttr(pXml.substr(stPos, stEnd - stPos + 1), "w:val");
                            if (val.find("Title") != std::string::npos || val == "Heading1" || val == "1")
                                blk.kind = DocxBlock::Kind::Heading1;
                            else if (val == "Heading2" || val == "2" || val.find("Subtitle") != std::string::npos)
                                blk.kind = DocxBlock::Kind::Heading2;
                            else if (val.find("Heading") != std::string::npos || val == "3")
                                blk.kind = DocxBlock::Kind::Heading3;
                        }
                    }
                    blk.text = std::move(text);
                    doc.blocks.push_back(std::move(blk));
                }
                pos = pEnd + 6;
            }
        }

        doc.ok = true;
        return doc;
    }

    // ==================== XLSX Parser ====================
    SpreadsheetData OfficePreviewParser::ParseXlsx(std::wstring const& path, size_t maxRows, size_t maxCols)
    {
        SpreadsheetData data;
        ZipArchive zip;
        if (!zip.Open(path)) return data;

        // 1. Read sharedStrings.xml if present
        std::vector<std::wstring> sharedStrings;
        {
            std::vector<uint8_t> ssRaw;
            if (zip.ReadEntry("xl/sharedStrings.xml", ssRaw))
            {
                std::string ssXml(reinterpret_cast<char const*>(ssRaw.data()), ssRaw.size());
                size_t pos = 0;
                while (pos < ssXml.size())
                {
                    auto siStart = ssXml.find("<si", pos);
                    if (siStart == std::string::npos) break;
                    auto siEnd = ssXml.find("</si>", siStart);
                    if (siEnd == std::string::npos) break;
                    sharedStrings.push_back(ExtractTagTexts(ssXml.substr(siStart, siEnd - siStart), "t"));
                    pos = siEnd + 5;
                }
            }
        }

        // 2. Read sheet name from xl/workbook.xml
        data.sheetName = L"Sheet1";
        {
            std::vector<uint8_t> wbRaw;
            if (zip.ReadEntry("xl/workbook.xml", wbRaw))
            {
                std::string wbXml(reinterpret_cast<char const*>(wbRaw.data()), wbRaw.size());
                auto shPos = wbXml.find("<sheet ");
                if (shPos != std::string::npos)
                {
                    auto shEnd = wbXml.find('>', shPos);
                    if (shEnd != std::string::npos)
                    {
                        std::string nm = GetXmlAttr(wbXml.substr(shPos, shEnd - shPos + 1), "name");
                        if (!nm.empty()) data.sheetName = UnescapeXml(nm);
                    }
                }
            }
        }

        // 3. Find first worksheet XML
        std::vector<uint8_t> sheetRaw;
        if (!zip.ReadEntry("xl/worksheets/sheet1.xml", sheetRaw))
        {
            for (auto const& e : zip.Entries())
            {
                if (e.name.rfind("xl/worksheets/sheet", 0) == 0 && e.name.size() > 4 &&
                    e.name.substr(e.name.size() - 4) == ".xml")
                {
                    if (zip.Extract(e, sheetRaw)) break;
                }
            }
        }
        if (sheetRaw.empty()) return data;

        std::string shXml(reinterpret_cast<char const*>(sheetRaw.data()), sheetRaw.size());
        size_t pos = 0;
        while (pos < shXml.size())
        {
            auto rStart = shXml.find("<row", pos);
            if (rStart == std::string::npos) break;
            auto gt = shXml.find('>', rStart);
            if (gt == std::string::npos) break;
            if (shXml[gt - 1] == '/') { pos = gt + 1; continue; }
            auto rEnd = shXml.find("</row>", gt + 1);
            if (rEnd == std::string::npos) break;

            if (data.rows.size() >= maxRows)
            {
                data.truncated = true;
                break;
            }

            std::string rowXml = shXml.substr(gt + 1, rEnd - gt - 1);
            std::vector<std::wstring> row;
            size_t cPos = 0;
            int fallbackCol = 0;
            while (cPos < rowXml.size())
            {
                auto cStart = rowXml.find("<c", cPos);
                if (cStart == std::string::npos) break;
                char nc = (cStart + 2 < rowXml.size()) ? rowXml[cStart + 2] : '\0';
                if (nc != '>' && nc != ' ' && nc != '/') { cPos = cStart + 2; continue; }
                auto cGt = rowXml.find('>', cStart);
                if (cGt == std::string::npos) break;
                std::string cTag = rowXml.substr(cStart, cGt - cStart + 1);
                bool selfClose = (rowXml[cGt - 1] == '/');
                size_t cEnd = selfClose ? cGt : rowXml.find("</c>", cGt + 1);
                if (cEnd == std::string::npos) break;

                std::string ref = GetXmlAttr(cTag, "r");
                std::string type = GetXmlAttr(cTag, "t");
                int colIdx = ref.empty() ? fallbackCol : ColLettersToIndex(ref);
                if (colIdx < 0) colIdx = fallbackCol;
                fallbackCol = colIdx + 1;

                if (static_cast<size_t>(colIdx) < maxCols)
                {
                    std::wstring cellVal;
                    if (!selfClose)
                    {
                        std::string inner = rowXml.substr(cGt + 1, cEnd - cGt - 1);
                        if (type == "inlineStr")
                        {
                            cellVal = ExtractTagTexts(inner, "t");
                        }
                        else
                        {
                            auto vStart = inner.find("<v");
                            if (vStart != std::string::npos)
                            {
                                auto vGt = inner.find('>', vStart);
                                auto vEnd = (vGt != std::string::npos) ? inner.find("</v>", vGt + 1) : std::string::npos;
                                if (vGt != std::string::npos && vEnd != std::string::npos)
                                {
                                    std::string vStr = inner.substr(vGt + 1, vEnd - vGt - 1);
                                    if (type == "s")
                                    {
                                        size_t si = static_cast<size_t>(strtoull(vStr.c_str(), nullptr, 10));
                                        if (si < sharedStrings.size()) cellVal = sharedStrings[si];
                                    }
                                    else if (type == "b")
                                    {
                                        cellVal = (vStr == "1") ? L"TRUE" : L"FALSE";
                                    }
                                    else
                                    {
                                        cellVal = UnescapeXml(vStr);
                                    }
                                }
                            }
                        }
                    }
                    if (row.size() <= static_cast<size_t>(colIdx))
                        row.resize(static_cast<size_t>(colIdx) + 1);
                    row[static_cast<size_t>(colIdx)] = std::move(cellVal);
                    if (row.size() > data.maxCols) data.maxCols = row.size();
                }

                cPos = selfClose ? (cGt + 1) : (cEnd + 4);
            }

            data.rows.push_back(std::move(row));
            pos = rEnd + 6;
        }

        data.ok = true;
        return data;
    }

    // ==================== CSV / TSV Parser ====================
    SpreadsheetData OfficePreviewParser::ParseCsv(std::wstring const& path, wchar_t delimiter, size_t maxRows, size_t maxCols)
    {
        SpreadsheetData data;
        std::ifstream ifs(std::filesystem::path(path), std::ios::binary);
        if (!ifs) return data;

        constexpr size_t kMaxBytes = 512 * 1024;
        std::string raw(kMaxBytes, '\0');
        ifs.read(raw.data(), static_cast<std::streamsize>(kMaxBytes));
        raw.resize(static_cast<size_t>(std::max<std::streamsize>(0, ifs.gcount())));
        if (!ifs.eof()) data.truncated = true;

        size_t offset = 0;
        if (raw.size() >= 3 && static_cast<uint8_t>(raw[0]) == 0xEF && static_cast<uint8_t>(raw[1]) == 0xBB && static_cast<uint8_t>(raw[2]) == 0xBF)
            offset = 3;

        std::wstring text = Utf8ToWide(offset > 0 ? raw.substr(offset) : raw);
        data.sheetName = std::filesystem::path(path).filename().wstring();

        std::vector<std::wstring> row;
        std::wstring cell;
        bool inQuotes = false;

        for (size_t i = 0; i <= text.size(); ++i)
        {
            wchar_t ch = (i < text.size()) ? text[i] : L'\n';
            if (inQuotes)
            {
                if (ch == L'"')
                {
                    if (i + 1 < text.size() && text[i + 1] == L'"') { cell.push_back(L'"'); ++i; }
                    else inQuotes = false;
                }
                else cell.push_back(ch);
            }
            else
            {
                if (ch == L'"' && cell.empty())
                {
                    inQuotes = true;
                }
                else if (ch == delimiter)
                {
                    if (row.size() < maxCols) row.push_back(std::move(cell));
                    cell.clear();
                }
                else if (ch == L'\r' || ch == L'\n')
                {
                    if (ch == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') ++i;
                    if (!cell.empty() || !row.empty())
                    {
                        if (row.size() < maxCols) row.push_back(std::move(cell));
                        cell.clear();
                        if (row.size() > data.maxCols) data.maxCols = row.size();
                        data.rows.push_back(std::move(row));
                        row.clear();
                        if (data.rows.size() >= maxRows)
                        {
                            data.truncated = true;
                            break;
                        }
                    }
                }
                else
                {
                    cell.push_back(ch);
                }
            }
        }

        data.ok = true;
        return data;
    }

    // ==================== PPTX Parser ====================
    PptxPresentation OfficePreviewParser::ParsePptx(std::wstring const& path, size_t maxSlides)
    {
        PptxPresentation pres;
        ZipArchive zip;
        if (!zip.Open(path)) return pres;

        // Optional presentation thumbnail
        zip.ReadEntry("docProps/thumbnail.jpeg", pres.thumbnailBytes);
        if (pres.thumbnailBytes.empty())
            zip.ReadEntry("docProps/thumbnail.png", pres.thumbnailBytes);

        // Collect ppt/slides/slideN.xml sorted numerically
        std::vector<std::pair<int, ZipEntryInfo>> slideEntries;
        for (auto const& e : zip.Entries())
        {
            if (e.name.rfind("ppt/slides/slide", 0) == 0 && e.name.size() > 20 &&
                e.name.substr(e.name.size() - 4) == ".xml")
            {
                std::string numStr = e.name.substr(16, e.name.size() - 20);
                bool allDigits = !numStr.empty() && std::all_of(numStr.begin(), numStr.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
                if (allDigits)
                    slideEntries.emplace_back(std::stoi(numStr), e);
            }
        }
        std::sort(slideEntries.begin(), slideEntries.end(), [](auto const& a, auto const& b) { return a.first < b.first; });

        for (auto const& [num, entry] : slideEntries)
        {
            if (pres.slides.size() >= maxSlides) break;
            std::vector<uint8_t> raw;
            if (!zip.Extract(entry, raw)) continue;
            std::string xml(reinterpret_cast<char const*>(raw.data()), raw.size());

            PptxSlide slide;
            slide.index = num;

            size_t pos = 0;
            while (pos < xml.size())
            {
                auto pStart = xml.find("<a:p", pos);
                if (pStart == std::string::npos) break;
                char nc = (pStart + 4 < xml.size()) ? xml[pStart + 4] : '\0';
                if (nc != '>' && nc != ' ' && nc != '/') { pos = pStart + 4; continue; }
                auto gt = xml.find('>', pStart);
                if (gt == std::string::npos) break;
                if (xml[gt - 1] == '/') { pos = gt + 1; continue; }
                auto pEnd = xml.find("</a:p>", gt + 1);
                if (pEnd == std::string::npos) break;

                std::wstring line = TrimWide(ExtractTagTexts(xml.substr(gt + 1, pEnd - gt - 1), "a:t"));
                if (!line.empty())
                {
                    if (slide.title.empty()) slide.title = std::move(line);
                    else slide.bullets.push_back(std::move(line));
                }
                pos = pEnd + 6;
            }

            pres.slides.push_back(std::move(slide));
        }

        pres.ok = true;
        return pres;
    }
}
