#include "pch.h"
#include "DragFlockOverlay.h"
#include <cmath>

namespace FounderCore
{
    namespace
    {
        constexpr wchar_t kOverlayClassName[] = L"FounderDragFlockOverlayWnd";
        constexpr UINT_PTR kAnimTimerId = 0xF10C;
        constexpr UINT kAnimIntervalMs = 16; // ~60 FPS

        float EaseOutCubic(float t)
        {
            t = std::clamp(t, 0.0f, 1.0f);
            float inv = 1.0f - t;
            return 1.0f - inv * inv * inv;
        }

        float Lerp(float a, float b, float t)
        {
            return a + (b - a) * t;
        }
    }

    DragFlockOverlay& DragFlockOverlay::Instance()
    {
        static DragFlockOverlay inst;
        return inst;
    }

    DragFlockOverlay::~DragFlockOverlay()
    {
        Stop();
        ReleaseSurface();
        if (m_hwnd)
        {
            DestroyWindow(m_hwnd);
            m_hwnd = nullptr;
        }
    }

    void DragFlockOverlay::EnsureWindowClass()
    {
        if (m_classRegistered) return;
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &DragFlockOverlay::WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kOverlayClassName;
        RegisterClassExW(&wc);
        m_classRegistered = true;
    }

    void DragFlockOverlay::EnsureD2D()
    {
        if (!m_d2dFactory)
        {
            D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, m_d2dFactory.put());
        }
        if (!m_dwriteFactory)
        {
            DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(m_dwriteFactory.put()));
        }
        if (m_dwriteFactory && (!m_labelFormat || std::abs(m_textFormatScale - m_dpiScale) > 0.01f))
        {
            m_labelFormat = nullptr;
            m_badgeFormat = nullptr;
            m_textFormatScale = m_dpiScale;
            m_dwriteFactory->CreateTextFormat(
                L"Segoe UI Variable Text",
                nullptr,
                DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                12.0f * m_dpiScale,
                L"",
                m_labelFormat.put());
            if (m_labelFormat)
            {
                m_labelFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                DWRITE_TRIMMING trim{};
                trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
                winrt::com_ptr<IDWriteInlineObject> ellipsis;
                m_dwriteFactory->CreateEllipsisTrimmingSign(m_labelFormat.get(), ellipsis.put());
                m_labelFormat->SetTrimming(&trim, ellipsis.get());
            }
            m_dwriteFactory->CreateTextFormat(
                L"Segoe UI Variable Text",
                nullptr,
                DWRITE_FONT_WEIGHT_BOLD,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                12.0f * m_dpiScale,
                L"",
                m_badgeFormat.put());
            if (m_badgeFormat)
            {
                m_badgeFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                m_badgeFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
        }
        if (m_d2dFactory && !m_dcTarget)
        {
            D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96.0f,
                96.0f);
            m_d2dFactory->CreateDCRenderTarget(&props, m_dcTarget.put());
        }
    }

    void DragFlockOverlay::ReleaseSurface()
    {
        if (m_memDC)
        {
            if (m_oldBmp) SelectObject(m_memDC, m_oldBmp);
            DeleteDC(m_memDC);
            m_memDC = nullptr;
            m_oldBmp = nullptr;
        }
        if (m_dib)
        {
            DeleteObject(m_dib);
            m_dib = nullptr;
        }
        m_dibBits = nullptr;
        m_surfaceW = 0;
        m_surfaceH = 0;
    }

    void DragFlockOverlay::EnsureSurface(int width, int height)
    {
        width = std::clamp(width, 64, 1100);
        height = std::clamp(height, 64, 860);
        if (m_memDC && m_dib && m_surfaceW == width && m_surfaceH == height)
            return;

        ReleaseSurface();
        HDC screenDC = GetDC(nullptr);
        m_memDC = CreateCompatibleDC(screenDC);
        ReleaseDC(nullptr, screenDC);

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = width;
        bmi.bmiHeader.biHeight = -height; // top-down DIB
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        m_dib = CreateDIBSection(m_memDC, &bmi, DIB_RGB_COLORS, &m_dibBits, nullptr, 0);
        if (m_dib)
        {
            m_oldBmp = static_cast<HBITMAP>(SelectObject(m_memDC, m_dib));
            m_surfaceW = width;
            m_surfaceH = height;
        }
    }

    void DragFlockOverlay::Start(
        HWND ownerHwnd,
        POINT startCursorScreen,
        std::vector<DragFlockItem> items,
        int totalCount,
        bool isListMode,
        bool isDarkTheme,
        float dpiScale)
    {
        Stop();
        if (items.empty() || totalCount <= 0) return;

        m_dpiScale = std::clamp(dpiScale, 1.0f, 3.0f);
        EnsureWindowClass();
        EnsureD2D();
        if (!m_dcTarget) return;

        if (!m_hwnd)
        {
            m_hwnd = CreateWindowExW(
                WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                kOverlayClassName,
                L"",
                WS_POPUP,
                0, 0, 1, 1,
                nullptr, nullptr, GetModuleHandleW(nullptr), this);
            if (!m_hwnd) return;
        }

        m_ownerHwnd = ownerHwnd;
        m_startCursor = startCursorScreen;
        m_isListMode = isListMode;
        m_isDarkTheme = isDarkTheme;
        m_dpiScale = std::clamp(dpiScale, 1.0f, 3.0f);
        m_totalCount = totalCount;
        m_flocking = (totalCount <= 1);
        m_flockProgress = m_flocking ? 1.0f : 0.0f;
        m_visibilityAlpha = 1.0f;
        m_lastTickMs = GetTickCount64();

        // Sort items by distance from drag-start cursor so the grabbed item is on top of the flocked stack
        std::sort(items.begin(), items.end(), [](DragFlockItem const& a, DragFlockItem const& b)
        {
            float ax = a.startOffsetX + a.width * 0.5f;
            float ay = a.startOffsetY + a.height * 0.5f;
            float bx = b.startOffsetX + b.width * 0.5f;
            float by = b.startOffsetY + b.height * 0.5f;
            return (ax * ax + ay * ay) < (bx * bx + by * by);
        });

        // Cap rendered items for silky 60fps performance; totalCount badge always shows true count
        constexpr size_t kMaxVisualItems = 14;
        if (items.size() > kMaxVisualItems)
            items.resize(kMaxVisualItems);

        // Pre-defined Finder-style subtle fan offsets & angles for stacked pile
        static constexpr float kFanX[] = { 0.0f, -5.0f, 5.0f, -8.0f, 8.0f };
        static constexpr float kFanY[] = { 0.0f, -4.0f, 4.0f, 5.0f, -5.0f };
        static constexpr float kFanDeg[] = { 0.0f, -3.2f, 2.8f, -5.0f, 4.5f };

        float stackCardW = 68.0f * m_dpiScale;
        float stackCardH = 68.0f * m_dpiScale;

        m_items.clear();
        m_items.reserve(items.size());
        for (size_t i = 0; i < items.size(); ++i)
        {
            RuntimeItem rt;
            rt.spec = std::move(items[i]);
            rt.stackRank = static_cast<int>(i);
            int fanIdx = std::min<int>(static_cast<int>(i), 4);
            rt.stackOffsetX = -stackCardW * 0.5f + kFanX[fanIdx] * m_dpiScale;
            rt.stackOffsetY = -stackCardH * 0.5f + kFanY[fanIdx] * m_dpiScale;
            rt.stackAngleDeg = kFanDeg[fanIdx];

            if (rt.spec.thumbnail && rt.spec.thumbnail->width > 0 && rt.spec.thumbnail->height > 0 &&
                rt.spec.thumbnail->bgraPixels.size() >= static_cast<size_t>(rt.spec.thumbnail->width * rt.spec.thumbnail->height * 4))
            {
                D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                m_dcTarget->CreateBitmap(
                    D2D1::SizeU(static_cast<UINT32>(rt.spec.thumbnail->width), static_cast<UINT32>(rt.spec.thumbnail->height)),
                    rt.spec.thumbnail->bgraPixels.data(),
                    static_cast<UINT32>(rt.spec.thumbnail->width * 4),
                    bp,
                    rt.bitmap.put());
            }
            m_items.push_back(std::move(rt));
        }

        m_active = true;
        RenderFrame();
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        SetTimer(m_hwnd, kAnimTimerId, kAnimIntervalMs, nullptr);
    }

    void DragFlockOverlay::Stop()
    {
        if (!m_active) return;
        m_active = false;
        if (m_hwnd)
        {
            KillTimer(m_hwnd, kAnimTimerId);
            ShowWindow(m_hwnd, SW_HIDE);
        }
        m_items.clear();
        m_ownerHwnd = nullptr;
    }

    void DragFlockOverlay::OnTimerTick()
    {
        if (!m_active) return;

        // Auto-stop if left mouse button is no longer held (covers external drop / Escape / cancel)
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0)
        {
            Stop();
            return;
        }

        uint64_t now = GetTickCount64();
        float dt = std::clamp(static_cast<float>(now - m_lastTickMs) / 1000.0f, 0.001f, 0.05f);
        m_lastTickMs = now;

        POINT cur{};
        GetCursorPos(&cur);
        float dx = static_cast<float>(cur.x - m_startCursor.x);
        float dy = static_cast<float>(cur.y - m_startCursor.y);
        float dist = std::hypot(dx, dy);

        // macOS Finder threshold: once dragged away ~44 DIP, flock items into a tight stack
        if (!m_flocking && dist >= 44.0f * m_dpiScale)
            m_flocking = true;

        if (m_flocking && m_flockProgress < 1.0f)
            m_flockProgress = std::min(1.0f, m_flockProgress + dt / 0.24f);

        // Hide smoothly if cursor leaves our process windows so Explorer's native drag preview takes over cleanly
        HWND under = WindowFromPoint(cur);
        DWORD underPid = 0;
        if (under) GetWindowThreadProcessId(under, &underPid);
        bool inOurProcess = (underPid == GetCurrentProcessId());
        float targetAlpha = inOurProcess ? 1.0f : 0.0f;
        m_visibilityAlpha += (targetAlpha - m_visibilityAlpha) * std::min(1.0f, dt * 18.0f);

        RenderFrame();
    }

    void DragFlockOverlay::RenderFrame()
    {
        if (!m_active || !m_hwnd || !m_dcTarget || m_items.empty()) return;

        POINT cur{};
        GetCursorPos(&cur);

        float t = EaseOutCubic(m_flockProgress);
        float s = m_dpiScale;
        float stackCardW = 68.0f * s;
        float stackCardH = 68.0f * s;

        // Compute dynamic bounding box of all rendered items relative to cursor
        float minX = -stackCardW * 0.7f - 28.0f * s;
        float minY = -stackCardH * 0.7f - 28.0f * s;
        float maxX = stackCardW * 0.7f + 36.0f * s;
        float maxY = stackCardH * 0.7f + 28.0f * s;

        for (auto const& it : m_items)
        {
            float w = Lerp(it.spec.width, stackCardW, t);
            float h = Lerp(it.spec.height, stackCardH, t);
            float x = Lerp(it.spec.startOffsetX, it.stackOffsetX, t);
            float y = Lerp(it.spec.startOffsetY, it.stackOffsetY, t);
            minX = std::min(minX, x - 16.0f * s);
            minY = std::min(minY, y - 16.0f * s);
            maxX = std::max(maxX, x + w + 24.0f * s);
            maxY = std::max(maxY, y + h + 16.0f * s);
        }

        // Clamp surface size around cursor so huge selections don't allocate gigantic bitmaps
        float halfMaxW = 480.0f * s;
        float halfMaxH = 380.0f * s;
        minX = std::max(minX, -halfMaxW);
        minY = std::max(minY, -halfMaxH);
        maxX = std::min(maxX, halfMaxW);
        maxY = std::min(maxY, halfMaxH);

        int surfW = std::max(64, static_cast<int>(std::ceil(maxX - minX)));
        int surfH = std::max(64, static_cast<int>(std::ceil(maxY - minY)));
        EnsureSurface(surfW, surfH);
        if (!m_memDC || !m_dibBits) return;

        // Clear DIB to full transparent
        memset(m_dibBits, 0, static_cast<size_t>(m_surfaceW) * static_cast<size_t>(m_surfaceH) * 4);

        RECT rc{ 0, 0, m_surfaceW, m_surfaceH };
        if (FAILED(m_dcTarget->BindDC(m_memDC, &rc))) return;

        m_dcTarget->BeginDraw();
        m_dcTarget->Clear(D2D1::ColorF(0, 0, 0, 0));

        float originX = -minX;
        float originY = -minY;

        winrt::com_ptr<ID2D1SolidColorBrush> cardBgBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> cardStrokeBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> folderBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> fileBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> textBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> badgeBgBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> badgeBorderBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> badgeTextBrush;

        D2D1_COLOR_F cardBgColor = m_isDarkTheme
            ? D2D1::ColorF(0.18f, 0.19f, 0.21f, 0.84f)
            : D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.88f);
        D2D1_COLOR_F cardStrokeColor = m_isDarkTheme
            ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f)
            : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f);
        D2D1_COLOR_F textColor = m_isDarkTheme
            ? D2D1::ColorF(0.96f, 0.96f, 0.98f, 0.95f)
            : D2D1::ColorF(0.12f, 0.12f, 0.14f, 0.95f);

        m_dcTarget->CreateSolidColorBrush(cardBgColor, cardBgBrush.put());
        m_dcTarget->CreateSolidColorBrush(cardStrokeColor, cardStrokeBrush.put());
        m_dcTarget->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.62f, 0.98f, 0.92f), folderBrush.put());
        m_dcTarget->CreateSolidColorBrush(D2D1::ColorF(0.55f, 0.60f, 0.68f, 0.88f), fileBrush.put());
        m_dcTarget->CreateSolidColorBrush(textColor, textBrush.put());
        m_dcTarget->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.24f, 0.21f, 0.96f), badgeBgBrush.put());
        m_dcTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.90f), badgeBorderBrush.put());
        m_dcTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), badgeTextBrush.put());

        // Draw back-to-front so rank 0 (item under cursor) renders on top of the stack
        for (int idx = static_cast<int>(m_items.size()) - 1; idx >= 0; --idx)
        {
            auto const& it = m_items[static_cast<size_t>(idx)];
            // Items deeper than rank 4 fade out cleanly as they converge into the stack
            float itemAlpha = 0.88f;
            if (it.stackRank >= 4)
                itemAlpha *= (1.0f - t);
            if (itemAlpha <= 0.02f) continue;

            float w = Lerp(it.spec.width, stackCardW, t);
            float h = Lerp(it.spec.height, stackCardH, t);
            float x = originX + Lerp(it.spec.startOffsetX, it.stackOffsetX, t);
            float y = originY + Lerp(it.spec.startOffsetY, it.stackOffsetY, t);
            float angle = it.stackAngleDeg * t;

            D2D1_POINT_2F center = D2D1::Point2F(x + w * 0.5f, y + h * 0.5f);
            m_dcTarget->SetTransform(D2D1::Matrix3x2F::Rotation(angle, center));

            float cornerR = (m_isListMode ? Lerp(6.0f, 10.0f, t) : 10.0f) * s;
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(x, y, x + w, y + h), cornerR, cornerR);

            if (cardBgBrush)
            {
                cardBgBrush->SetOpacity(itemAlpha);
                m_dcTarget->FillRoundedRectangle(rr, cardBgBrush.get());
            }
            if (cardStrokeBrush)
            {
                cardStrokeBrush->SetOpacity(itemAlpha);
                m_dcTarget->DrawRoundedRectangle(rr, cardStrokeBrush.get(), 1.0f * s);
            }

            // Draw thumbnail or clean vector icon
            float iconSize = m_isListMode
                ? Lerp(std::min(20.0f * s, h - 8.0f * s), stackCardW * 0.68f, t)
                : Lerp(std::min(56.0f * s, w * 0.72f), stackCardW * 0.72f, t);

            float iconX = m_isListMode
                ? Lerp(x + 10.0f * s, x + (w - iconSize) * 0.5f, t)
                : x + (w - iconSize) * 0.5f;
            float iconY = m_isListMode
                ? Lerp(y + (h - iconSize) * 0.5f, y + (h - iconSize) * 0.5f, t)
                : Lerp(y + 8.0f * s, y + (h - iconSize) * 0.5f, t);

            D2D1_RECT_F iconRect = D2D1::RectF(iconX, iconY, iconX + iconSize, iconY + iconSize);
            if (it.bitmap)
            {
                auto bmpSize = it.bitmap->GetSize();
                if (bmpSize.width > 0 && bmpSize.height > 0)
                {
                    float aspect = bmpSize.width / bmpSize.height;
                    float drawW = iconSize;
                    float drawH = iconSize;
                    if (aspect > 1.0f) drawH = iconSize / aspect;
                    else drawW = iconSize * aspect;
                    float dx = iconX + (iconSize - drawW) * 0.5f;
                    float dy = iconY + (iconSize - drawH) * 0.5f;
                    m_dcTarget->DrawBitmap(
                        it.bitmap.get(),
                        D2D1::RectF(dx, dy, dx + drawW, dy + drawH),
                        itemAlpha,
                        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }
            }
            else
            {
                auto* b = it.spec.isDirectory ? folderBrush.get() : fileBrush.get();
                if (b)
                {
                    b->SetOpacity(itemAlpha);
                    m_dcTarget->FillRoundedRectangle(
                        D2D1::RoundedRect(iconRect, 4.0f * s, 4.0f * s), b);
                }
            }

            // Draw filename while spread out (fades out cleanly as items stack)
            float labelAlpha = itemAlpha * std::max(0.0f, 1.0f - t * 1.45f);
            if (labelAlpha > 0.04f && m_labelFormat && textBrush && !it.spec.displayName.empty())
            {
                textBrush->SetOpacity(labelAlpha);
                D2D1_RECT_F textRc{};
                if (m_isListMode)
                {
                    m_labelFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                    m_labelFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    textRc = D2D1::RectF(iconX + iconSize + 8.0f * s, y + 2.0f * s, x + w - 10.0f * s, y + h - 2.0f * s);
                }
                else
                {
                    m_labelFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    m_labelFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                    textRc = D2D1::RectF(x + 4.0f * s, iconY + iconSize + 4.0f * s, x + w - 4.0f * s, y + h - 4.0f * s);
                }
                if (textRc.right > textRc.left + 8.0f && textRc.bottom > textRc.top + 8.0f)
                {
                    m_dcTarget->DrawTextW(
                        it.spec.displayName.c_str(),
                        static_cast<UINT32>(it.spec.displayName.size()),
                        m_labelFormat.get(),
                        textRc,
                        textBrush.get(),
                        D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
            }
        }

        // Reset transform for the Finder count badge
        m_dcTarget->SetTransform(D2D1::Matrix3x2F::Identity());
        if (m_totalCount > 1 && badgeBgBrush && badgeBorderBrush && badgeTextBrush && m_badgeFormat)
        {
            std::wstring countStr = std::to_wstring(m_totalCount);
            float badgeH = 22.0f * s;
            float badgeW = std::max(badgeH, (12.0f + 7.5f * static_cast<float>(countStr.size())) * s);
            float bx = originX + stackCardW * 0.36f;
            float by = originY - stackCardH * 0.52f;
            D2D1_ROUNDED_RECT badgeRr = D2D1::RoundedRect(
                D2D1::RectF(bx, by, bx + badgeW, by + badgeH),
                badgeH * 0.5f,
                badgeH * 0.5f);

            m_dcTarget->FillRoundedRectangle(badgeRr, badgeBgBrush.get());
            m_dcTarget->DrawRoundedRectangle(badgeRr, badgeBorderBrush.get(), 1.5f * s);
            m_dcTarget->DrawTextW(
                countStr.c_str(),
                static_cast<UINT32>(countStr.size()),
                m_badgeFormat.get(),
                badgeRr.rect,
                badgeTextBrush.get());
        }

        m_dcTarget->EndDraw();

        POINT wndPos{ cur.x + static_cast<LONG>(std::floor(minX)), cur.y + static_cast<LONG>(std::floor(minY)) };
        SIZE wndSize{ m_surfaceW, m_surfaceH };
        POINT ptSrc{ 0, 0 };
        BLENDFUNCTION blend{};
        blend.BlendOp = AC_SRC_OVER;
        blend.SourceConstantAlpha = static_cast<BYTE>(std::clamp(m_visibilityAlpha, 0.0f, 1.0f) * 255.0f);
        blend.AlphaFormat = AC_SRC_ALPHA;

        HDC screenDC = GetDC(nullptr);
        UpdateLayeredWindow(m_hwnd, screenDC, &wndPos, &wndSize, m_memDC, &ptSrc, 0, &blend, ULW_ALPHA);
        ReleaseDC(nullptr, screenDC);
    }

    LRESULT CALLBACK DragFlockOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        if (msg == WM_CREATE)
        {
            auto cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return 0;
        }
        auto* self = reinterpret_cast<DragFlockOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_TIMER && wParam == kAnimTimerId && self)
        {
            self->OnTimerTick();
            return 0;
        }
        if (msg == WM_MOUSEACTIVATE)
            return MA_NOACTIVATE;
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}
