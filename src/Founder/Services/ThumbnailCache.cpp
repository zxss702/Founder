#include "pch.h"
#include "ThumbnailCache.h"
#include "ZipService.h"
#include <commoncontrols.h>
#include <wincodec.h>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml::Media;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;

namespace FounderCore
{
    namespace
    {

        // Sentinel meaning "request was dropped from the queue, not decoded and not failed".
        std::shared_ptr<DecodedThumbnail> MakeDroppedMarker()
        {
            static auto marker = std::make_shared<DecodedThumbnail>();
            return marker;
        }

        std::mutex& ShellImageListMutex()
        {
            static std::mutex m;
            return m;
        }

        // Extract pure Shell thumbnail (folder content preview, video frame, PDF page) via IShellItemImageFactory
        // SIIGBF_THUMBNAILONLY never composites IShellIconOverlay blue NTFS compression arrows!
        std::shared_ptr<DecodedThumbnail> DecodeShellThumbnailOnly(std::wstring const& path, int sizePx)
        {
            com_ptr<IShellItemImageFactory> factory;
            if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(factory.put()))) || !factory)
                return nullptr;

            HBITMAP hbmp = nullptr;
            SIZE sz{ sizePx, sizePx };
            HRESULT hr = factory->GetImage(sz, SIIGBF_THUMBNAILONLY | SIIGBF_RESIZETOFIT | SIIGBF_BIGGERSIZEOK, &hbmp);
            if (FAILED(hr) || !hbmp)
                return nullptr;

            std::shared_ptr<DecodedThumbnail> decoded;
            BITMAP bm{};
            GetObjectW(hbmp, sizeof(bm), &bm);
            int w = bm.bmWidth, h = bm.bmHeight;
            if (w > 0 && h > 0)
            {
                BITMAPINFO bmi{};
                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth = w;
                bmi.bmiHeader.biHeight = -h;
                bmi.bmiHeader.biPlanes = 1;
                bmi.bmiHeader.biBitCount = 32;
                bmi.bmiHeader.biCompression = BI_RGB;

                decoded = std::make_shared<DecodedThumbnail>();
                decoded->width = w;
                decoded->height = h;
                decoded->bgraPixels.resize(static_cast<size_t>(w) * h * 4);

                HDC hdc = GetDC(nullptr);
                int rows = GetDIBits(hdc, hbmp, 0, h, decoded->bgraPixels.data(), &bmi, DIB_RGB_COLORS);
                ReleaseDC(nullptr, hdc);
                if (rows == 0)
                {
                    decoded = nullptr;
                }
                else
                {
                    bool anyVisible = false;
                    for (size_t i = 0; i < decoded->bgraPixels.size(); i += 4)
                    {
                        if (decoded->bgraPixels[i] || decoded->bgraPixels[i + 1] ||
                            decoded->bgraPixels[i + 2] || decoded->bgraPixels[i + 3])
                        {
                            anyVisible = true;
                            break;
                        }
                    }
                    if (!anyVisible) decoded = nullptr;
                }
            }
            DeleteObject(hbmp);
            return decoded;
        }

        std::wstring ToLowerExt(std::wstring const& path)
        {
            std::filesystem::path p(path);
            std::wstring ext = p.extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            return ext;
        }

        bool IsImageExtension(std::wstring const& ext)
        {
            return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".webp" ||
                   ext == L".gif" || ext == L".bmp" || ext == L".ico" || ext == L".tif" || ext == L".tiff";
        }


        bool IsMarkdownExtension(std::wstring const& ext)
        {
            return ext == L".md" || ext == L".markdown";
        }

        std::wstring StripInlineMarkdown(std::wstring const& line)
        {
            std::wstring out;
            out.reserve(line.size());
            for (size_t i = 0; i < line.size(); )
            {
                // [text](url) -> text
                if (line[i] == L'[')
                {
                    auto closeB = line.find(L']', i + 1);
                    if (closeB != std::wstring::npos && closeB + 1 < line.size() && line[closeB + 1] == L'(')
                    {
                        auto closeP = line.find(L')', closeB + 2);
                        if (closeP != std::wstring::npos)
                        {
                            out += line.substr(i + 1, closeB - i - 1);
                            i = closeP + 1;
                            continue;
                        }
                    }
                }
                if (line[i] == L'*' || line[i] == L'`' || line[i] == L'~')
                {
                    ++i;
                    continue;
                }
                out.push_back(line[i++]);
            }
            return out;
        }

        // Fast native Direct2D + DirectWrite rendered Markdown document page thumbnail (zero WebView)
        std::shared_ptr<DecodedThumbnail> RenderMarkdownThumbnail(std::wstring const& path, int sizePx)
        {
            if (sizePx < 64) return nullptr;

            // Read up to 4 KB of UTF-8 markdown text
            std::ifstream ifs(std::filesystem::path(path), std::ios::binary);
            if (!ifs) return nullptr;
            std::string raw(4096, '\0');
            ifs.read(raw.data(), static_cast<std::streamsize>(raw.size()));
            raw.resize(static_cast<size_t>(std::max<std::streamsize>(0, ifs.gcount())));

            std::wstring text;
            if (!raw.empty())
            {
                size_t start = (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) ? 3 : 0;
                int needed = MultiByteToWideChar(CP_UTF8, 0, raw.data() + start, static_cast<int>(raw.size() - start), nullptr, 0);
                if (needed > 0)
                {
                    text.resize(needed);
                    MultiByteToWideChar(CP_UTF8, 0, raw.data() + start, static_cast<int>(raw.size() - start), text.data(), needed);
                }
            }

            int h = std::clamp(sizePx, 64, 256);
            int w = std::max(48, static_cast<int>(std::round(h * 0.78)));

            com_ptr<IWICImagingFactory> wic;
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) || !wic)
                return nullptr;

            com_ptr<IWICBitmap> wicBmp;
            if (FAILED(wic->CreateBitmap(static_cast<UINT>(w), static_cast<UINT>(h), GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, wicBmp.put())) || !wicBmp)
                return nullptr;

            com_ptr<ID2D1Factory> d2d;
            if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.put())) || !d2d)
                return nullptr;

            D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            com_ptr<ID2D1RenderTarget> rt;
            if (FAILED(d2d->CreateWicBitmapRenderTarget(wicBmp.get(), rtProps, rt.put())) || !rt)
                return nullptr;

            com_ptr<IDWriteFactory> dwrite;
            if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite.put()))) || !dwrite)
                return nullptr;

            float scale = static_cast<float>(h) / 160.0f;
            com_ptr<IDWriteTextFormat> fmtH1, fmtH2, fmtBody, fmtCode;
            dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, std::max(7.5f, 11.5f * scale), L"", fmtH1.put());
            dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, std::max(6.8f, 9.2f * scale), L"", fmtH2.put());
            dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, std::max(5.5f, 6.8f * scale), L"", fmtBody.put());
            dwrite->CreateTextFormat(L"Consolas", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, std::max(5.2f, 6.2f * scale), L"", fmtCode.put());

            if (!fmtH1 || !fmtH2 || !fmtBody || !fmtCode) return nullptr;
            fmtH1->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            fmtH2->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            fmtBody->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            fmtCode->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

            com_ptr<ID2D1SolidColorBrush> brHeading, brBody, brMuted, brDivider, brCodeBg, brQuoteBar, brBorder;
            rt->CreateSolidColorBrush(D2D1::ColorF(0x16181D, 1.0f), brHeading.put());
            rt->CreateSolidColorBrush(D2D1::ColorF(0x363A45, 1.0f), brBody.put());
            rt->CreateSolidColorBrush(D2D1::ColorF(0x757B87, 1.0f), brMuted.put());
            rt->CreateSolidColorBrush(D2D1::ColorF(0xE5E7EB, 1.0f), brDivider.put());
            rt->CreateSolidColorBrush(D2D1::ColorF(0xF3F4F6, 1.0f), brCodeBg.put());
            rt->CreateSolidColorBrush(D2D1::ColorF(0x0A84FF, 0.75f), brQuoteBar.put());
            rt->CreateSolidColorBrush(D2D1::ColorF(0xDCDFE6, 1.0f), brBorder.put());

            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(D2D1::ColorF::White, 1.0f));

            float padX = std::max(7.0f, 11.0f * scale);
            float y = std::max(8.0f, 12.0f * scale);
            float maxY = static_cast<float>(h) - padX;
            float contentW = static_cast<float>(w) - padX * 2.0f;

            std::wistringstream wss(text);
            std::wstring line;
            bool inCode = false;
            int drawnLines = 0;

            while (std::getline(wss, line) && y < maxY && drawnLines < 18)
            {
                if (!line.empty() && line.back() == L'\r') line.pop_back();
                size_t firstNonSpace = line.find_first_not_of(L" \t");
                if (firstNonSpace == std::wstring::npos)
                {
                    y += 3.5f * scale;
                    continue;
                }
                std::wstring trimmed = line.substr(firstNonSpace);

                if (trimmed.rfind(L"```", 0) == 0)
                {
                    inCode = !inCode;
                    y += 2.0f * scale;
                    continue;
                }

                if (inCode)
                {
                    float lineH = std::max(7.5f, 8.8f * scale);
                    rt->FillRectangle(D2D1::RectF(padX, y, padX + contentW, std::min(maxY, y + lineH)), brCodeBg.get());
                    D2D1_RECT_F rc = D2D1::RectF(padX + 3.0f * scale, y, padX + contentW - 2.0f * scale, std::min(maxY, y + lineH));
                    rt->DrawTextW(trimmed.c_str(), static_cast<UINT32>(trimmed.size()), fmtCode.get(), rc, brBody.get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    y += lineH + 1.0f * scale;
                    ++drawnLines;
                    continue;
                }

                if (trimmed == L"---" || trimmed == L"***" || trimmed == L"___")
                {
                    rt->DrawLine(D2D1::Point2F(padX, y + 3.0f * scale), D2D1::Point2F(padX + contentW, y + 3.0f * scale), brDivider.get(), std::max(0.8f, 1.0f * scale));
                    y += 6.0f * scale;
                    continue;
                }

                // Heading
                if (trimmed[0] == L'#')
                {
                    size_t hashes = 0;
                    while (hashes < trimmed.size() && hashes < 6 && trimmed[hashes] == L'#') ++hashes;
                    std::wstring hText = StripInlineMarkdown(trimmed.substr(hashes));
                    size_t ns = hText.find_first_not_of(L" \t");
                    if (ns != std::wstring::npos) hText = hText.substr(ns);
                    float lineH = (hashes == 1) ? std::max(11.0f, 15.0f * scale) : std::max(9.5f, 12.0f * scale);
                    D2D1_RECT_F rc = D2D1::RectF(padX, y, padX + contentW, std::min(maxY, y + lineH * 1.4f));
                    rt->DrawTextW(hText.c_str(), static_cast<UINT32>(hText.size()), (hashes == 1 ? fmtH1.get() : fmtH2.get()), rc, brHeading.get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    y += lineH + 2.0f * scale;
                    if (hashes <= 2 && y < maxY)
                    {
                        rt->DrawLine(D2D1::Point2F(padX, y), D2D1::Point2F(padX + contentW, y), brDivider.get(), std::max(0.6f, 0.8f * scale));
                        y += 3.5f * scale;
                    }
                    ++drawnLines;
                    continue;
                }

                // Blockquote
                if (trimmed[0] == L'>')
                {
                    std::wstring qText = StripInlineMarkdown(trimmed.substr(1));
                    size_t ns = qText.find_first_not_of(L" \t");
                    if (ns != std::wstring::npos) qText = qText.substr(ns);
                    float lineH = std::max(8.0f, 9.5f * scale);
                    rt->FillRectangle(D2D1::RectF(padX, y, padX + std::max(1.5f, 2.0f * scale), std::min(maxY, y + lineH)), brQuoteBar.get());
                    D2D1_RECT_F rc = D2D1::RectF(padX + 5.0f * scale, y, padX + contentW, std::min(maxY, y + lineH));
                    rt->DrawTextW(qText.c_str(), static_cast<UINT32>(qText.size()), fmtBody.get(), rc, brMuted.get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    y += lineH + 2.0f * scale;
                    ++drawnLines;
                    continue;
                }

                // Bullet item
                float indent = 0.0f;
                std::wstring display = trimmed;
                if ((trimmed.size() >= 2 && (trimmed[0] == L'-' || trimmed[0] == L'*') && trimmed[1] == L' '))
                {
                    display = L"\u2022 " + StripInlineMarkdown(trimmed.substr(2));
                    indent = 3.0f * scale;
                }
                else
                {
                    display = StripInlineMarkdown(trimmed);
                }

                float lineH = std::max(7.5f, 9.2f * scale);
                D2D1_RECT_F rc = D2D1::RectF(padX + indent, y, padX + contentW, std::min(maxY, y + lineH));
                rt->DrawTextW(display.c_str(), static_cast<UINT32>(display.size()), fmtBody.get(), rc, brBody.get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                y += lineH + 1.8f * scale;
                ++drawnLines;
            }

            // Subtle crisp paper border
            rt->DrawRectangle(D2D1::RectF(0.5f, 0.5f, static_cast<float>(w) - 0.5f, static_cast<float>(h) - 0.5f), brBorder.get(), 1.0f);

            if (FAILED(rt->EndDraw())) return nullptr;

            auto decoded = std::make_shared<DecodedThumbnail>();
            decoded->width = w;
            decoded->height = h;
            decoded->bgraPixels.resize(static_cast<size_t>(w) * h * 4);
            if (FAILED(wicBmp->CopyPixels(nullptr, static_cast<UINT>(w * 4), static_cast<UINT>(decoded->bgraPixels.size()), decoded->bgraPixels.data())))
                return nullptr;

            return decoded;
        }

        bool IsVideoOrPdfExtension(std::wstring const& ext)
        {
            return ext == L".mp4" || ext == L".mov" || ext == L".mkv" || ext == L".avi" ||
                   ext == L".wmv" || ext == L".webm" || ext == L".m4v" || ext == L".pdf";
        }

        void CenterLegacyTopLeftIcon(DecodedThumbnail& thumb);

        // Convert an HICON into a 32-bit transparent BGRA DecodedThumbnail at exact outSize
        std::shared_ptr<DecodedThumbnail> RenderIconToThumbnail(HICON hIcon, int sizePx)
        {
            if (!hIcon) return nullptr;
            int outSize = std::clamp(sizePx, 16, 256);
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = outSize;
            bmi.bmiHeader.biHeight = -outSize; // Top-down 32-bit DIB
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            void* bits = nullptr;
            HDC screenDc = GetDC(nullptr);
            HDC memDc = CreateCompatibleDC(screenDc);
            HBITMAP dib = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            std::shared_ptr<DecodedThumbnail> result;

            if (dib && bits)
            {
                HGDIOBJ oldBmp = SelectObject(memDc, dib);
                memset(bits, 0, static_cast<size_t>(outSize) * outSize * 4);
                DrawIconEx(memDc, 0, 0, hIcon, outSize, outSize, 0, nullptr, DI_NORMAL);
                SelectObject(memDc, oldBmp);

                result = std::make_shared<DecodedThumbnail>();
                result->width = outSize;
                result->height = outSize;
                result->bgraPixels.resize(static_cast<size_t>(outSize) * outSize * 4);
                memcpy(result->bgraPixels.data(), bits, result->bgraPixels.size());

                // Legacy 24-bit / mask icons can be drawn by DrawIconEx with an all-zero alpha
                // channel. Such a bitmap is fully transparent = an invisible (blank white) tile.
                // Rebuild alpha from the 1-bit mask, or force opaque when the mask says nothing.
                {
                    auto& px = result->bgraPixels;
                    bool anyAlpha = false;
                    bool anyColor = false;
                    for (size_t i = 0; i < px.size(); i += 4)
                    {
                        if (px[i + 3] != 0) { anyAlpha = true; break; }
                        if (px[i] || px[i + 1] || px[i + 2]) anyColor = true;
                    }
                    if (!anyAlpha)
                    {
                        bool maskApplied = false;
                        ICONINFO ii{};
                        if (anyColor && GetIconInfo(hIcon, &ii))
                        {
                            if (ii.hbmMask)
                            {
                                BITMAP mbm{};
                                GetObjectW(ii.hbmMask, sizeof(mbm), &mbm);
                                int mw = mbm.bmWidth;
                                int mh = ii.hbmColor ? mbm.bmHeight : mbm.bmHeight / 2;
                                if (mw > 0 && mh > 0)
                                {
                                    std::vector<uint8_t> maskBits(static_cast<size_t>(mw) * mh * 4, 0);
                                    BITMAPINFO mbmi{};
                                    mbmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                                    mbmi.bmiHeader.biWidth = mw;
                                    mbmi.bmiHeader.biHeight = -mh;
                                    mbmi.bmiHeader.biPlanes = 1;
                                    mbmi.bmiHeader.biBitCount = 32;
                                    mbmi.bmiHeader.biCompression = BI_RGB;
                                    HDC mdc = GetDC(nullptr);
                                    int got = GetDIBits(mdc, ii.hbmMask, 0, mh, maskBits.data(), &mbmi, DIB_RGB_COLORS);
                                    ReleaseDC(nullptr, mdc);
                                    if (got != 0)
                                    {
                                        size_t transparentCount = 0;
                                        for (int y = 0; y < outSize; ++y)
                                        {
                                            int my = std::min(mh - 1, y * mh / outSize);
                                            for (int x = 0; x < outSize; ++x)
                                            {
                                                int mx = std::min(mw - 1, x * mw / outSize);
                                                size_t mi = (static_cast<size_t>(my) * mw + mx) * 4;
                                                bool transparent = (maskBits[mi] | maskBits[mi + 1] | maskBits[mi + 2]) != 0;
                                                size_t di = (static_cast<size_t>(y) * outSize + x) * 4;
                                                if (transparent) { px[di] = px[di + 1] = px[di + 2] = 0; px[di + 3] = 0; ++transparentCount; }
                                                else px[di + 3] = 255;
                                            }
                                        }
                                        // A mask that hides everything would blank the icon again
                                        maskApplied = transparentCount < static_cast<size_t>(outSize) * outSize;
                                        if (!maskApplied)
                                            for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
                                        maskApplied = true;
                                    }
                                }
                            }
                            if (ii.hbmMask) DeleteObject(ii.hbmMask);
                            if (ii.hbmColor) DeleteObject(ii.hbmColor);
                        }
                        if (!maskApplied)
                        {
                            if (!anyColor)
                            {
                                result = nullptr; // nothing drawn at all -> let caller fall back
                            }
                            else
                            {
                                for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
                            }
                        }
                    }
                }
                if (result) CenterLegacyTopLeftIcon(*result);
            }

            if (dib) DeleteObject(dib);
            if (memDc) DeleteDC(memDc);
            ReleaseDC(nullptr, screenDc);
            return result;
        }


        // Windows SHIL_JUMBO (256x256) returns legacy small icons (16/32/48 px) pasted at (0, 0)
        // inside a transparent 256x256 canvas. Detect that top-left placement and redraw the icon
        // content centered (and scaled up) so it matches normal full-size Fluent file icons.
        void CenterLegacyTopLeftIcon(DecodedThumbnail& thumb)
        {
            const int w = thumb.width;
            const int h = thumb.height;
            if (w < 64 || h < 64) return;
            auto& px = thumb.bgraPixels;
            if (px.size() < static_cast<size_t>(w) * h * 4) return;

            auto alphaAt = [&](int x, int y) -> uint8_t { return px[(static_cast<size_t>(y) * w + x) * 4 + 3]; };

            int minX = w, minY = h, maxX = -1, maxY = -1;
            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    if (alphaAt(x, y) > 8)
                    {
                        if (x < minX) minX = x;
                        if (x > maxX) maxX = x;
                        if (y < minY) minY = y;
                        if (y > maxY) maxY = y;
                    }
                }
            }
            if (maxX < minX || maxY < minY) return;

            const int bw = maxX - minX + 1;
            const int bh = maxY - minY + 1;
            const int maxDim = std::max(bw, bh);
            const int canvas = std::min(w, h);

            // Only legacy small-icon sizes (<= 48 px source, allow a little anti-aliased padding)
            if (maxDim > canvas * 52 / 100) return;
            // Content must be stuck toward the top-left: its box must not reach the canvas center
            if (maxX >= w / 2 || maxY >= h / 2) return;
            // ... and must start near the top-left corner
            if (minX > w / 8 || minY > h / 8) return;

            const int side = maxDim;
            const int margin = std::max(1, static_cast<int>(std::lround(canvas * 0.09)));
            const int target = std::max(1, canvas - 2 * margin);
            const int dstX0 = (w - target) / 2;
            const int dstY0 = (h - target) / 2;

            // Square crop centered on the content bounding box
            const double cropSide = static_cast<double>(side);
            const double cropX = minX + bw / 2.0 - cropSide / 2.0;
            const double cropY = minY + bh / 2.0 - cropSide / 2.0;
            const double scale = cropSide / static_cast<double>(target);

            auto cubic = [](double t) -> double
            {
                t = std::abs(t);
                constexpr double a = -0.5; // Catmull-Rom
                if (t <= 1.0) return (a + 2.0) * t * t * t - (a + 3.0) * t * t + 1.0;
                if (t < 2.0) return a * t * t * t - 5.0 * a * t * t + 8.0 * a * t - 4.0 * a;
                return 0.0;
            };

            std::vector<uint8_t> out(static_cast<size_t>(w) * h * 4, 0);
            for (int dy = 0; dy < target; ++dy)
            {
                double sy = cropY + (dy + 0.5) * scale - 0.5;
                int iy = static_cast<int>(std::floor(sy));
                double fy = sy - iy;
                for (int dx = 0; dx < target; ++dx)
                {
                    double sx = cropX + (dx + 0.5) * scale - 0.5;
                    int ix = static_cast<int>(std::floor(sx));
                    double fx = sx - ix;

                    double acc[4] = { 0, 0, 0, 0 };
                    double wsum = 0;
                    for (int m = -1; m <= 2; ++m)
                    {
                        double wy = cubic(m - fy);
                        int yy = std::clamp(iy + m, minY, maxY);
                        for (int n = -1; n <= 2; ++n)
                        {
                            double wx = cubic(n - fx);
                            double wgt = wx * wy;
                            if (wgt == 0.0) continue;
                            int xx = std::clamp(ix + n, minX, maxX);
                            size_t si = (static_cast<size_t>(yy) * w + xx) * 4;
                            double al = px[si + 3];
                            // Weight color by alpha so transparent pixels do not bleed dark fringes
                            acc[0] += wgt * px[si + 0] * al;
                            acc[1] += wgt * px[si + 1] * al;
                            acc[2] += wgt * px[si + 2] * al;
                            acc[3] += wgt * al;
                            wsum += wgt;
                        }
                    }
                    if (wsum == 0.0) continue;
                    double a = acc[3] / wsum;
                    size_t di = (static_cast<size_t>(dstY0 + dy) * w + (dstX0 + dx)) * 4;
                    if (a <= 0.5 || acc[3] <= 0.0)
                    {
                        continue;
                    }
                    out[di + 0] = static_cast<uint8_t>(std::clamp(acc[0] / acc[3], 0.0, 255.0));
                    out[di + 1] = static_cast<uint8_t>(std::clamp(acc[1] / acc[3], 0.0, 255.0));
                    out[di + 2] = static_cast<uint8_t>(std::clamp(acc[2] / acc[3], 0.0, 255.0));
                    out[di + 3] = static_cast<uint8_t>(std::clamp(a, 0.0, 255.0));
                }
            }
            px.swap(out);
        }

        // Extract an icon directly from an exe/dll/ico resource (100% overlay-free)
        std::shared_ptr<DecodedThumbnail> ExtractIconFromResourceFile(std::wstring const& filePath, int iconIndex, int sizePx)
        {
            int want = std::clamp(sizePx, 16, 256);
            HICON hIcon = nullptr;
            UINT iconId = 0;
            UINT extracted = PrivateExtractIconsW(filePath.c_str(), iconIndex, want, want, &hIcon, &iconId, 1, LR_DEFAULTCOLOR);
            if (extracted == 0 || !hIcon)
            {
                // Fallback to ExtractIconExW for smaller/legacy binaries
                HICON hLarge = nullptr, hSmall = nullptr;
                UINT cnt = ExtractIconExW(filePath.c_str(), iconIndex, &hLarge, &hSmall, 1);
                if (cnt > 0)
                {
                    hIcon = (want <= 20 && hSmall) ? hSmall : (hLarge ? hLarge : hSmall);
                    if (hLarge && hLarge != hIcon) DestroyIcon(hLarge);
                    if (hSmall && hSmall != hIcon) DestroyIcon(hSmall);
                }
            }
            if (!hIcon) return nullptr;
            auto res = RenderIconToThumbnail(hIcon, want);
            DestroyIcon(hIcon);
            return res;
        }

        // Decode image directly via WIC to exact target size — ZERO shell overlays, crystal-clear up to 1200px!
        std::shared_ptr<DecodedThumbnail> DecodeImageWithWic(std::wstring const& path, int maxSizePx)
        {
            com_ptr<IWICImagingFactory> wicFactory;
            if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wicFactory.put()))) || !wicFactory)
                return nullptr;

            com_ptr<IWICBitmapDecoder> decoder;
            if (FAILED(wicFactory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.put())) || !decoder)
                return nullptr;

            com_ptr<IWICBitmapFrameDecode> frame;
            if (FAILED(decoder->GetFrame(0, frame.put())) || !frame)
                return nullptr;

            UINT srcW = 0, srcH = 0;
            if (FAILED(frame->GetSize(&srcW, &srcH)) || srcW == 0 || srcH == 0)
                return nullptr;

            UINT dstW = srcW, dstH = srcH;
            UINT limit = static_cast<UINT>(std::clamp(maxSizePx, 16, 1280));
            if (srcW > limit || srcH > limit)
            {
                if (srcW >= srcH)
                {
                    dstW = limit;
                    dstH = std::max<UINT>(1, static_cast<UINT>(static_cast<double>(srcH) * limit / srcW));
                }
                else
                {
                    dstH = limit;
                    dstW = std::max<UINT>(1, static_cast<UINT>(static_cast<double>(srcW) * limit / srcH));
                }
            }

            com_ptr<IWICBitmapSource> source = frame;
            if (dstW != srcW || dstH != srcH)
            {
                com_ptr<IWICBitmapScaler> scaler;
                if (SUCCEEDED(wicFactory->CreateBitmapScaler(scaler.put())) && scaler &&
                    SUCCEEDED(scaler->Initialize(frame.get(), dstW, dstH, WICBitmapInterpolationModeFant)))
                {
                    source = scaler;
                }
            }

            com_ptr<IWICFormatConverter> converter;
            if (FAILED(wicFactory->CreateFormatConverter(converter.put())) || !converter)
                return nullptr;
            if (FAILED(converter->Initialize(source.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
                return nullptr;

            auto result = std::make_shared<DecodedThumbnail>();
            result->width = static_cast<int>(dstW);
            result->height = static_cast<int>(dstH);
            UINT stride = dstW * 4;
            result->bgraPixels.resize(static_cast<size_t>(stride) * dstH);
            if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(result->bgraPixels.size()), result->bgraPixels.data())))
                return nullptr;

            return result;
        }

        // Parse desktop.ini inside a folder for custom KnownFolder / user folder IconResource (100% overlay-free!)
        std::shared_ptr<DecodedThumbnail> TryDecodeCustomFolderIcon(std::wstring const& folderPath, int sizePx)
        {
            std::filesystem::path iniPath = std::filesystem::path(folderPath) / L"desktop.ini";
            DWORD iniAttrs = GetFileAttributesW(iniPath.c_str());
            if (iniAttrs == INVALID_FILE_ATTRIBUTES) return nullptr;

            wchar_t rawVal[1024]{};
            DWORD len = GetPrivateProfileStringW(L".ShellClassInfo", L"IconResource", L"", rawVal, 1024, iniPath.c_str());
            std::wstring iconFile;
            int iconIndex = 0;

            if (len > 0)
            {
                std::wstring val(rawVal, len);
                size_t comma = val.rfind(L',');
                if (comma != std::wstring::npos)
                {
                    iconFile = val.substr(0, comma);
                    try { iconIndex = std::stoi(val.substr(comma + 1)); } catch (...) { iconIndex = 0; }
                }
                else
                {
                    iconFile = val;
                }
            }
            else
            {
                len = GetPrivateProfileStringW(L".ShellClassInfo", L"IconFile", L"", rawVal, 1024, iniPath.c_str());
                if (len > 0)
                {
                    iconFile.assign(rawVal, len);
                    iconIndex = static_cast<int>(GetPrivateProfileIntW(L".ShellClassInfo", L"IconIndex", 0, iniPath.c_str()));
                }
            }

            if (iconFile.empty()) return nullptr;

            // Trim whitespace and quotes
            while (!iconFile.empty() && (iconFile.front() == L' ' || iconFile.front() == L'"')) iconFile.erase(iconFile.begin());
            while (!iconFile.empty() && (iconFile.back() == L' ' || iconFile.back() == L'"')) iconFile.pop_back();

            wchar_t expanded[1024]{};
            if (ExpandEnvironmentStringsW(iconFile.c_str(), expanded, 1024) > 0)
                iconFile = expanded;

            std::filesystem::path resolved(iconFile);
            if (resolved.is_relative())
                resolved = std::filesystem::path(folderPath) / resolved;

            return ExtractIconFromResourceFile(resolved.wstring(), iconIndex, sizePx);
        }

        // Resolve .lnk shortcut icon or target icon (100% overlay-free — no shortcut or NTFS arrow overlays)
        std::shared_ptr<DecodedThumbnail> TryDecodeShortcutIcon(std::wstring const& lnkPath, int sizePx)
        {
            com_ptr<IShellLinkW> link;
            if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))) || !link)
                return nullptr;
            com_ptr<IPersistFile> pf = link.try_as<IPersistFile>();
            if (!pf || FAILED(pf->Load(lnkPath.c_str(), STGM_READ)))
                return nullptr;

            wchar_t iconLoc[MAX_PATH]{};
            int iconIdx = 0;
            if (SUCCEEDED(link->GetIconLocation(iconLoc, MAX_PATH, &iconIdx)) && iconLoc[0] != 0)
            {
                wchar_t expanded[1024]{};
                std::wstring file = (ExpandEnvironmentStringsW(iconLoc, expanded, 1024) > 0) ? expanded : iconLoc;
                if (auto res = ExtractIconFromResourceFile(file, iconIdx, sizePx))
                    return res;
            }

            wchar_t targetPath[MAX_PATH]{};
            if (SUCCEEDED(link->GetPath(targetPath, MAX_PATH, nullptr, 0)) && targetPath[0] != 0)
            {
                std::wstring tp(targetPath);
                std::wstring ext = ToLowerExt(tp);
                if (ext == L".exe" || ext == L".dll" || ext == L".ico")
                {
                    if (auto res = ExtractIconFromResourceFile(tp, 0, sizePx))
                        return res;
                }
            }
            return nullptr;
        }

        // Pure SHGFI_USEFILEATTRIBUTES lookup — NEVER reads disk NTFS compression attributes -> 100% ZERO blue arrows!
        std::shared_ptr<DecodedThumbnail> DecodeAttributeOnlySystemIcon(std::wstring const& virtualName, DWORD fileAttrs, int sizePx)
        {
            std::lock_guard<std::mutex> guard(ShellImageListMutex());
            SHFILEINFOW sfi{};
            if (!SHGetFileInfoW(virtualName.c_str(), fileAttrs, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES))
                return nullptr;

            int shil = (sizePx > 48) ? SHIL_JUMBO : SHIL_EXTRALARGE;
            com_ptr<IImageList> imgList;
            if (FAILED(SHGetImageList(shil, IID_PPV_ARGS(imgList.put()))) || !imgList)
            {
                if (FAILED(SHGetImageList(SHIL_EXTRALARGE, IID_PPV_ARGS(imgList.put()))) || !imgList)
                    return nullptr;
            }

            HICON hIcon = nullptr;
            if (FAILED(imgList->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &hIcon)) || !hIcon)
                return nullptr;

            auto res = RenderIconToThumbnail(hIcon, sizePx);
            DestroyIcon(hIcon);
            return res;
        }

        // Smooth anti-aliased rounded-rectangle alpha clipping for rectangular media/document thumbnails
        void ApplyRoundedCorners(DecodedThumbnail& thumb, float radiusPx)
        {
            int w = thumb.width;
            int h = thumb.height;
            if (w < 16 || h < 16 || radiusPx <= 0.5f || thumb.bgraPixels.size() < static_cast<size_t>(w) * h * 4)
                return;

            float r = std::min(radiusPx, std::min(static_cast<float>(w), static_cast<float>(h)) * 0.45f);
            float halfW = static_cast<float>(w) * 0.5f;
            float halfH = static_cast<float>(h) * 0.5f;
            float bx = halfW - r;
            float by = halfH - r;
            auto& px = thumb.bgraPixels;

            for (int y = 0; y < h; ++y)
            {
                float dy = std::abs((static_cast<float>(y) + 0.5f) - halfH) - by;
                if (dy <= -1.0f) continue; // Interior vertical band is 100% opaque
                for (int x = 0; x < w; ++x)
                {
                    float dx = std::abs((static_cast<float>(x) + 0.5f) - halfW) - bx;
                    if (dx <= -1.0f) continue;
                    float qx = std::max(dx, 0.0f);
                    float qy = std::max(dy, 0.0f);
                    float dist = std::sqrt(qx * qx + qy * qy) + std::min(std::max(dx, dy), 0.0f) - r;
                    if (dist <= -0.5f) continue;
                    size_t idx = (static_cast<size_t>(y) * w + x) * 4;
                    if (dist >= 0.5f)
                    {
                        px[idx + 0] = 0;
                        px[idx + 1] = 0;
                        px[idx + 2] = 0;
                        px[idx + 3] = 0;
                    }
                    else
                    {
                        float cov = std::clamp(0.5f - dist, 0.0f, 1.0f);
                        px[idx + 0] = static_cast<uint8_t>(std::lround(px[idx + 0] * cov));
                        px[idx + 1] = static_cast<uint8_t>(std::lround(px[idx + 1] * cov));
                        px[idx + 2] = static_cast<uint8_t>(std::lround(px[idx + 2] * cov));
                        px[idx + 3] = static_cast<uint8_t>(std::lround(px[idx + 3] * cov));
                    }
                }
            }
        }

        // Bake a subtle, tiny-radius macOS-style silhouette drop shadow directly from the icon's alpha channel
        void ApplySubtleDropShadow(DecodedThumbnail& thumb)
        {
            int w = thumb.width;
            int h = thumb.height;
            if (w < 64 || h < 64 || w > 300 || h > 300 || thumb.bgraPixels.size() < static_cast<size_t>(w) * h * 4)
                return;

            std::vector<uint8_t> alpha(static_cast<size_t>(w) * h);
            for (int i = 0; i < w * h; ++i)
                alpha[i] = thumb.bgraPixels[i * 4 + 3];

            std::vector<uint8_t> tmp(static_cast<size_t>(w) * h, 0);
            std::vector<uint8_t> shadow(static_cast<size_t>(w) * h, 0);
            constexpr int r = 2;
            constexpr int dy = 2;

            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    int sum = 0;
                    for (int k = -r; k <= r; ++k)
                    {
                        int sx = std::clamp(x + k, 0, w - 1);
                        sum += alpha[y * w + sx];
                    }
                    tmp[y * w + x] = static_cast<uint8_t>(sum / (2 * r + 1));
                }
            }
            for (int y = 0; y < h; ++y)
            {
                int srcYBase = y - dy;
                for (int x = 0; x < w; ++x)
                {
                    int sum = 0;
                    for (int k = -r; k <= r; ++k)
                    {
                        int sy = srcYBase + k;
                        if (sy >= 0 && sy < h) sum += tmp[sy * w + x];
                    }
                    shadow[y * w + x] = static_cast<uint8_t>((sum / (2 * r + 1)) * 28 / 255);
                }
            }

            auto& px = thumb.bgraPixels;
            for (int i = 0; i < w * h; ++i)
            {
                uint32_t sa = shadow[i];
                if (sa == 0) continue;
                uint32_t fa = px[i * 4 + 3];
                if (fa == 255) continue;
                uint32_t invFa = 255 - fa;
                uint32_t outA = fa + ((sa * invFa + 127) / 255);
                px[i * 4 + 3] = static_cast<uint8_t>(std::min<uint32_t>(255, outA));
            }
        }
    }

    ThumbnailCache& ThumbnailCache::Instance()
    {
        static ThumbnailCache inst;
        return inst;
    }

    ThumbnailCache::ThumbnailCache()
    {
        unsigned int hw = std::thread::hardware_concurrency();
        size_t workerCount = std::clamp<size_t>(hw > 0 ? hw : 8u, 6u, 12u);
        m_workers.reserve(workerCount);
        for (size_t i = 0; i < workerCount; ++i)
        {
            m_workers.emplace_back([this]() { WorkerLoop(); });
        }
    }

    ThumbnailCache::~ThumbnailCache()
    {
        Shutdown();
    }

    void ThumbnailCache::Shutdown()
    {
        if (m_stop.exchange(true)) return;
        m_queueCv.notify_all();
        for (auto& t : m_workers)
        {
            if (t.joinable()) t.join();
        }
        m_workers.clear();
    }

    void ThumbnailCache::Clear()
    {
        std::lock_guard<std::mutex> lock(m_cacheMutex);
        m_lruMap.clear();
        m_lruList.clear();
        m_extIconCache.clear();
    }

    std::wstring ThumbnailCache::MakeKey(std::wstring const& path, int sizeBucket, int64_t modifiedTicks, uint32_t tagTintArgb)
    {
        std::wstring key = path;
        std::transform(key.begin(), key.end(), key.begin(), ::towlower);
        key += L"|";
        key += std::to_wstring(sizeBucket);
        key += L"|";
        key += std::to_wstring(modifiedTicks);
        if (tagTintArgb != 0)
        {
            key += L"|";
            key += std::to_wstring(tagTintArgb);
        }
        return key;
    }

    std::wstring ThumbnailCache::MakeExtKey(std::wstring const& extension, bool isDirectory, int sizeBucket, uint32_t tagTintArgb)
    {
        std::wstring key = isDirectory ? L"<DIR>" : extension;
        std::transform(key.begin(), key.end(), key.begin(), ::towlower);
        key += L"|";
        key += std::to_wstring(sizeBucket);
        if (isDirectory && tagTintArgb != 0)
        {
            key += L"|";
            key += std::to_wstring(tagTintArgb);
        }
        return key;
    }

    std::shared_ptr<DecodedThumbnail> ThumbnailCache::TryGetCached(
        std::wstring const& path,
        int sizeBucket,
        int64_t modifiedTicks,
        uint32_t tagTintArgb)
    {
        auto key = MakeKey(path, sizeBucket, modifiedTicks, tagTintArgb);
        std::lock_guard<std::mutex> lock(m_cacheMutex);
        auto it = m_lruMap.find(key);
        if (it == m_lruMap.end()) return nullptr;
        m_lruList.splice(m_lruList.begin(), m_lruList, it->second);
        return it->second->data;
    }

    std::shared_ptr<DecodedThumbnail> ThumbnailCache::TryGetCachedExtIcon(
        std::wstring const& extension,
        bool isDirectory,
        int sizeBucket,
        uint32_t tagTintArgb)
    {
        if (!isDirectory && extension.empty()) return nullptr;
        auto key = MakeExtKey(extension, isDirectory, sizeBucket, tagTintArgb);
        {
            std::lock_guard<std::mutex> lock(m_cacheMutex);
            auto it = m_extIconCache.find(key);
            if (it != m_extIconCache.end()) return it->second;
        }
        // Populate the generic folder placeholder strictly from SHGFI_USEFILEATTRIBUTES
        // (plain Windows 11 yellow folder icon), NEVER from a real folder like Favorites with desktop.ini!
        if (isDirectory)
        {
            auto gen = DecodeAttributeOnlySystemIcon(L"folder", FILE_ATTRIBUTE_DIRECTORY, sizeBucket);
            if (gen)
            {
                if (sizeBucket >= 64) ApplySubtleDropShadow(*gen);
                std::lock_guard<std::mutex> lock(m_cacheMutex);
                if (m_extIconCache.size() < 256)
                    m_extIconCache.emplace(std::move(key), gen);
                return gen;
            }
        }
        return nullptr;
    }

    void ThumbnailCache::PutExtIconIfEligible(
        std::wstring const& path,
        bool isDirectory,
        int sizeBucket,
        uint32_t tagTintArgb,
        std::shared_ptr<DecodedThumbnail> const& data)
    {
        if (!data || isDirectory) return; // Never pollute generic <dir> cache with real/custom folders (e.g. Favorites)
        std::wstring ext;
        if (!isDirectory)
        {
            ext = std::filesystem::path(path).extension().wstring();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
            if (ext.empty()) return;
            // Never cache unique content thumbnails (images/videos/PDF/MD/EXE/LNK) as generic extension placeholders
            static const std::wstring_view kUniqueExts[] = {
                L".png", L".jpg", L".jpeg", L".bmp", L".gif", L".webp", L".ico", L".heic", L".avif", L".tif", L".tiff", L".svg",
                L".mp4", L".mkv", L".mov", L".avi", L".wmv", L".webm", L".m4v",
                L".pdf", L".md", L".markdown", L".exe", L".lnk", L".url", L".msi"
            };
            for (auto u : kUniqueExts)
                if (ext == u) return;
        }
        auto key = MakeExtKey(ext, isDirectory, sizeBucket, tagTintArgb);
        std::lock_guard<std::mutex> lock(m_cacheMutex);
        if (m_extIconCache.size() < 256 && m_extIconCache.find(key) == m_extIconCache.end())
        {
            m_extIconCache.emplace(std::move(key), data);
        }
    }

    void ThumbnailCache::CancelStaleRequests(
        std::shared_ptr<std::atomic<uint64_t>> const& activeGen,
        uint64_t currentGeneration)
    {
        if (!activeGen) return;
        std::lock_guard<std::mutex> lock(m_queueMutex);
        m_queue.erase(
            std::remove_if(m_queue.begin(), m_queue.end(), [&](Request const& r)
            {
                return r.activeGen == activeGen && r.generation != currentGeneration;
            }),
            m_queue.end());
    }

    void ThumbnailCache::PutCache(std::wstring const& key, std::shared_ptr<DecodedThumbnail> data)
    {
        if (!data) return;
        std::lock_guard<std::mutex> lock(m_cacheMutex);
        auto it = m_lruMap.find(key);
        if (it != m_lruMap.end())
        {
            it->second->data = std::move(data);
            m_lruList.splice(m_lruList.begin(), m_lruList, it->second);
            return;
        }
        m_lruList.push_front(CacheEntry{ key, std::move(data) });
        m_lruMap[key] = m_lruList.begin();
        while (m_lruList.size() > kMaxCacheEntries)
        {
            auto& back = m_lruList.back();
            m_lruMap.erase(back.key);
            m_lruList.pop_back();
        }
    }

    void ThumbnailCache::PredecodeBatch(
        std::vector<PredecodeItem> const& items,
        int sizeBucket,
        std::shared_ptr<std::atomic<uint64_t>> const& activeGen,
        uint64_t generation,
        uint64_t maxBudgetMs)
    {
        if (items.empty() || m_stop.load()) return;

        std::vector<PredecodeItem> uncached;
        uncached.reserve(items.size());
        for (auto const& it : items)
        {
            if (activeGen && activeGen->load() != generation) return;
            if (!TryGetCached(it.path, sizeBucket, it.modifiedTicks, it.tagTintArgb))
                uncached.push_back(it);
        }
        if (uncached.empty()) return;

        uint64_t deadline = GetTickCount64() + maxBudgetMs;
        std::atomic<size_t> nextIdx{ 0 };
        size_t threadCount = std::min<size_t>(4, uncached.size());
        std::vector<std::thread> pool;
        pool.reserve(threadCount);

        for (size_t t = 0; t < threadCount; ++t)
        {
            pool.emplace_back([this, &uncached, &nextIdx, sizeBucket, &activeGen, generation, deadline]()
            {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                while (!m_stop.load())
                {
                    if (activeGen && activeGen->load() != generation) break;
                    if (GetTickCount64() >= deadline) break;
                    size_t idx = nextIdx.fetch_add(1);
                    if (idx >= uncached.size()) break;
                    auto const& it = uncached[idx];
                    auto key = MakeKey(it.path, sizeBucket, it.modifiedTicks, it.tagTintArgb);
                    auto dec = DecodeShellThumbnail(it.path, sizeBucket, it.isDirectory, it.tagTintArgb);
                    if (dec) PutCache(key, std::move(dec));
                }
                CoUninitialize();
            });
        }
        for (auto& th : pool)
        {
            if (th.joinable()) th.join();
        }
    }

    void ThumbnailCache::RequestThumbnailAsync(
        std::wstring path,
        int sizeBucket,
        int64_t modifiedTicks,
        bool isDirectory,
        uint32_t tagTintArgb,
        uint64_t generation,
        std::shared_ptr<std::atomic<uint64_t>> activeGen,
        std::function<void(std::shared_ptr<DecodedThumbnail>)> onDecoded)
    {
        if (m_stop.load()) return;
        Request dropped;
        bool hasDropped = false;
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            if (m_queue.size() > 4096)
            {
                // Drop the oldest (lowest priority under LIFO) queued request, but tell its
                // owner with the dropped marker so the item is never left silently blank;
                // the visible-tile sweep re-requests it when it is on screen.
                dropped = std::move(m_queue.front());
                m_queue.pop_front();
                hasDropped = true;
            }
            m_queue.push_back(Request{
                std::move(path),
                sizeBucket,
                modifiedTicks,
                isDirectory,
                tagTintArgb,
                generation,
                std::move(activeGen),
                std::move(onDecoded)
            });
        }
        m_queueCv.notify_one();
        // Notify outside the queue lock
        if (hasDropped && dropped.onDecoded && (!dropped.activeGen || dropped.activeGen->load() == dropped.generation))
        {
            dropped.onDecoded(MakeDroppedMarker());
        }
    }

    std::shared_ptr<DecodedThumbnail> ThumbnailCache::DecodeShellThumbnail(
        std::wstring const& path,
        int sizePx,
        bool isDirectory,
        uint32_t tagTintArgb)
    {
        std::shared_ptr<DecodedThumbnail> decoded;
        std::wstring ext = ToLowerExt(path);
        bool isMediaPreview = false;

        if (ZipService::IsZipVirtualPath(path))
        {
            if (isDirectory)
            {
                decoded = DecodeAttributeOnlySystemIcon(L"folder", FILE_ATTRIBUTE_DIRECTORY, sizePx);
            }
            else
            {
                std::wstring zipFile, rel;
                std::wstring zExt;
                if (ZipService::ParseZipVirtualPath(path, zipFile, rel))
                    zExt = ToLowerExt(rel);
                std::wstring virtualName = zExt.empty() ? L"file" : (L"file" + zExt);
                decoded = DecodeAttributeOnlySystemIcon(virtualName, FILE_ATTRIBUTE_NORMAL, sizePx);
            }
        }
        else if (isDirectory)
        {
            DWORD folderAttrs = GetFileAttributesW(path.c_str());
            bool isReparseOrInaccessible = (folderAttrs == INVALID_FILE_ATTRIBUTES) ||
                                           ((folderAttrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0);

            // 1. Check drive root (e.g. "C:\")
            if (path.size() <= 3 && path.size() >= 2 && path[1] == L':')
            {
                // Clean drive icon via stock icon (zero NTFS overlays)
                SHSTOCKICONINFO ssii{};
                ssii.cbSize = sizeof(ssii);
                UINT driveType = GetDriveTypeW(path.c_str());
                SHSTOCKICONID sid = (driveType == DRIVE_REMOVABLE) ? SIID_DRIVEREMOVE
                                  : (driveType == DRIVE_REMOTE) ? SIID_DRIVENET
                                  : (driveType == DRIVE_CDROM) ? SIID_DRIVECD
                                  : SIID_DRIVEFIXED;
                std::lock_guard<std::mutex> guard(ShellImageListMutex());
                if (SUCCEEDED(SHGetStockIconInfo(sid, SHGSI_SYSICONINDEX, &ssii)))
                {
                    int shil = (sizePx > 48) ? SHIL_JUMBO : SHIL_EXTRALARGE;
                    com_ptr<IImageList> imgList;
                    if (SUCCEEDED(SHGetImageList(shil, IID_PPV_ARGS(imgList.put()))) && imgList)
                    {
                        HICON hIcon = nullptr;
                        if (SUCCEEDED(imgList->GetIcon(ssii.iSysImageIndex, ILD_TRANSPARENT, &hIcon)) && hIcon)
                        {
                            decoded = RenderIconToThumbnail(hIcon, sizePx);
                            DestroyIcon(hIcon);
                        }
                    }
                }
            }

            // 2. Check custom desktop.ini IconResource (skip reparse points / junctions like Start Menu)
            if (!decoded && !isReparseOrInaccessible)
            {
                decoded = TryDecodeCustomFolderIcon(path, sizePx);
            }

            // 2b. Windows 11 Known Folders (Downloads, Documents, Pictures, Music, Videos, Desktop, Saved Games, etc.)
            //     whose desktop.ini has LocalizedResourceName without explicit IconResource.
            if (!decoded && !isReparseOrInaccessible && (folderAttrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM)) != 0)
            {
                std::lock_guard<std::mutex> guard(ShellImageListMutex());
                SHFILEINFOW sfi{}, genericSfi{};
                bool gotReal = SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX) != 0;
                bool gotGeneric = SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &genericSfi, sizeof(genericSfi), SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES) != 0;
                if (gotReal && (!gotGeneric || sfi.iIcon != genericSfi.iIcon))
                {
                    int shil = (sizePx > 48) ? SHIL_JUMBO : SHIL_EXTRALARGE;
                    com_ptr<IImageList> imgList;
                    if (FAILED(SHGetImageList(shil, IID_PPV_ARGS(imgList.put()))) || !imgList)
                        SHGetImageList(SHIL_EXTRALARGE, IID_PPV_ARGS(imgList.put()));
                    if (imgList)
                    {
                        HICON hIcon = nullptr;
                        if (SUCCEEDED(imgList->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &hIcon)) && hIcon)
                        {
                            decoded = RenderIconToThumbnail(hIcon, sizePx);
                            DestroyIcon(hIcon);
                        }
                    }
                }
            }

            // 3. Native Windows 11 folder content preview (papers/thumbnails inside non-empty folders, ZERO NTFS overlays)
            if (!decoded && !isReparseOrInaccessible && sizePx >= 64)
            {
                decoded = DecodeShellThumbnailOnly(path, sizePx);
            }

            // 4. Empty folder, junction/reparse point, or small list icon: clean Windows 11 Fluent folder icon
            if (!decoded)
            {
                decoded = DecodeAttributeOnlySystemIcon(L"folder", FILE_ATTRIBUTE_DIRECTORY, sizePx);
            }
            if (!decoded)
            {
                SHSTOCKICONINFO ssii{};
                ssii.cbSize = sizeof(ssii);
                if (SUCCEEDED(SHGetStockIconInfo(SIID_FOLDER, SHGSI_ICON | SHGSI_LARGEICON, &ssii)) && ssii.hIcon)
                {
                    decoded = RenderIconToThumbnail(ssii.hIcon, sizePx);
                    DestroyIcon(ssii.hIcon);
                }
            }
        }
        else if (IsImageExtension(ext))
        {
            // Direct WIC decode -> crystal clear, ZERO shell overlays!
            decoded = DecodeImageWithWic(path, sizePx);
            if (decoded)
            {
                isMediaPreview = true;
            }
            else
            {
                decoded = DecodeAttributeOnlySystemIcon(L"file" + ext, FILE_ATTRIBUTE_NORMAL, sizePx);
            }
        }
        else if (IsMarkdownExtension(ext) && sizePx >= 64)
        {
            decoded = RenderMarkdownThumbnail(path, sizePx);
            if (decoded)
            {
                isMediaPreview = true;
            }
            else
            {
                decoded = DecodeAttributeOnlySystemIcon(L"file" + ext, FILE_ATTRIBUTE_NORMAL, sizePx);
            }
        }
        else if (IsVideoOrPdfExtension(ext))
        {
            decoded = DecodeShellThumbnailOnly(path, sizePx);
            if (decoded)
            {
                isMediaPreview = true;
            }
            else
            {
                decoded = DecodeAttributeOnlySystemIcon(L"file" + ext, FILE_ATTRIBUTE_NORMAL, sizePx);
            }
        }
        else if (ext == L".exe")
        {
            decoded = ExtractIconFromResourceFile(path, 0, sizePx);
            if (!decoded)
                decoded = DecodeAttributeOnlySystemIcon(L"file.exe", FILE_ATTRIBUTE_NORMAL, sizePx);
        }
        else if (ext == L".lnk")
        {
            decoded = TryDecodeShortcutIcon(path, sizePx);
            if (!decoded)
                decoded = DecodeAttributeOnlySystemIcon(L"file.lnk", FILE_ATTRIBUTE_NORMAL, sizePx);
        }
        else
        {
            // Regular files (.swift, .cpp, .txt, .json, .zip, etc.):
            // SHGFI_USEFILEATTRIBUTES + FILE_ATTRIBUTE_NORMAL NEVER touches NTFS disk attributes -> 100% ZERO blue arrows!
            std::wstring virtualName = ext.empty() ? L"file" : (L"file" + ext);
            decoded = DecodeAttributeOnlySystemIcon(virtualName, FILE_ATTRIBUTE_NORMAL, sizePx);
        }

        if (!decoded)
        {
            decoded = DecodeAttributeOnlySystemIcon(L"file", FILE_ATTRIBUTE_NORMAL, sizePx);
        }
        if (!decoded) return nullptr;

        // Inspect alpha channel and ensure proper premultiplied BGRA8 for WinUI WriteableBitmap
        auto& px = decoded->bgraPixels;
        size_t totalBytes = px.size();
        bool anyNonZeroAlpha = false;
        bool needsPremultiply = false;

        for (size_t i = 0; i < totalBytes; i += 4)
        {
            uint8_t b = px[i + 0];
            uint8_t g = px[i + 1];
            uint8_t r = px[i + 2];
            uint8_t a = px[i + 3];
            if (a != 0) anyNonZeroAlpha = true;
            if (b > a || g > a || r > a) needsPremultiply = true;
        }

        if (!anyNonZeroAlpha)
        {
            bool anyColor = false;
            for (size_t i = 0; i < totalBytes; i += 4)
            {
                if (px[i] || px[i + 1] || px[i + 2]) { anyColor = true; break; }
            }
            if (!anyColor && totalBytes > 0)
            {
                // Completely empty bitmap: never hand back an invisible tile
                return nullptr;
            }
            for (size_t i = 3; i < totalBytes; i += 4)
                px[i] = 255;
        }
        else if (needsPremultiply)
        {
            for (size_t i = 0; i < totalBytes; i += 4)
            {
                uint32_t a = px[i + 3];
                if (a == 0)
                {
                    px[i + 0] = 0;
                    px[i + 1] = 0;
                    px[i + 2] = 0;
                }
                else if (a < 255)
                {
                    px[i + 0] = static_cast<uint8_t>((static_cast<uint32_t>(px[i + 0]) * a + 127) / 255);
                    px[i + 1] = static_cast<uint8_t>((static_cast<uint32_t>(px[i + 1]) * a + 127) / 255);
                    px[i + 2] = static_cast<uint8_t>((static_cast<uint32_t>(px[i + 2]) * a + 127) / 255);
                }
            }
        }

        // Optional: macOS Finder "根据标签调整文件夹色调" folder tinting
        if (isDirectory && tagTintArgb != 0)
        {
            float tr = static_cast<float>((tagTintArgb >> 16) & 0xFF) / 255.0f;
            float tg = static_cast<float>((tagTintArgb >> 8) & 0xFF) / 255.0f;
            float tb = static_cast<float>(tagTintArgb & 0xFF) / 255.0f;

            for (size_t i = 0; i < totalBytes; i += 4)
            {
                uint8_t a = px[i + 3];
                if (a == 0) continue;
                float af = static_cast<float>(a) / 255.0f;
                float ub = (static_cast<float>(px[i + 0]) / 255.0f) / af;
                float ug = (static_cast<float>(px[i + 1]) / 255.0f) / af;
                float ur = (static_cast<float>(px[i + 2]) / 255.0f) / af;
                // True Multiply blend on unpremultiplied RGB: preserves highlights, shading & crisp folder detail
                constexpr float kStrength = 0.82f;
                float mr = (1.0f - kStrength) + kStrength * tr;
                float mg = (1.0f - kStrength) + kStrength * tg;
                float mb = (1.0f - kStrength) + kStrength * tb;

                float nr = std::clamp(ur * mr, 0.0f, 1.0f);
                float ng = std::clamp(ug * mg, 0.0f, 1.0f);
                float nb = std::clamp(ub * mb, 0.0f, 1.0f);

                px[i + 0] = static_cast<uint8_t>(std::clamp(nb * af * 255.0f, 0.0f, 255.0f));
                px[i + 1] = static_cast<uint8_t>(std::clamp(ng * af * 255.0f, 0.0f, 255.0f));
                px[i + 2] = static_cast<uint8_t>(std::clamp(nr * af * 255.0f, 0.0f, 255.0f));
            }
        }

        // Smooth rounded corners on all rectangular media/photo/video/PDF previews
        if (isMediaPreview)
        {
            float minDim = static_cast<float>(std::min(decoded->width, decoded->height));
            float radius = std::clamp(minDim * 0.08f, 4.0f, 16.0f);
            ApplyRoundedCorners(*decoded, radius);
        }

        // Subtle macOS-style silhouette drop shadow for large Icon thumbnails
        if (sizePx >= 96 && sizePx <= 256)
        {
            ApplySubtleDropShadow(*decoded);
        }

        return decoded;
    }

    ImageSource ThumbnailCache::CreateImageSourceOnUIThread(DecodedThumbnail const& thumb)
    {
        if (thumb.width <= 0 || thumb.height <= 0 || thumb.bgraPixels.empty()) return nullptr;
        WriteableBitmap wb(thumb.width, thumb.height);
        auto buf = wb.PixelBuffer();
        size_t copyBytes = std::min<size_t>(buf.Length(), thumb.bgraPixels.size());
        memcpy(buf.data(), thumb.bgraPixels.data(), copyBytes);
        wb.Invalidate();
        return wb;
    }

    void ThumbnailCache::WorkerLoop()
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        while (!m_stop.load())
        {
            Request req;
            {
                std::unique_lock<std::mutex> lock(m_queueMutex);
                m_queueCv.wait(lock, [this]() { return m_stop.load() || !m_queue.empty(); });
                if (m_stop.load()) break;
                // LIFO pop so currently visible viewport items decode first
                req = std::move(m_queue.back());
                m_queue.pop_back();
            }

            if (req.activeGen && req.activeGen->load() != req.generation)
                continue; // superseded folder: its items are gone, nothing to report

            auto key = MakeKey(req.path, req.sizeBucket, req.modifiedTicks, req.tagTintArgb);
            auto cached = TryGetCached(req.path, req.sizeBucket, req.modifiedTicks, req.tagTintArgb);
            if (!cached)
            {
                cached = DecodeShellThumbnail(req.path, req.sizeBucket, req.isDirectory, req.tagTintArgb);
                if (cached)
                {
                    PutCache(key, cached);
                    PutExtIconIfEligible(req.path, req.isDirectory, req.sizeBucket, req.tagTintArgb, cached);
                }
            }

            // ALWAYS report back, even when decoding failed (nullptr), so the UI can show the
            // fallback icon instead of leaving the tile blank white forever.
            if (req.onDecoded && (!req.activeGen || req.activeGen->load() == req.generation))
            {
                req.onDecoded(std::move(cached));
            }
        }
        CoUninitialize();
    }
}
