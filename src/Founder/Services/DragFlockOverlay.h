#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <winrt/base.h>
#include <memory>
#include <string>
#include <vector>
#include "ThumbnailCache.h"

namespace FounderCore
{
    struct DragFlockItem
    {
        std::wstring displayName;
        bool isDirectory{ false };
        // Initial top-left offset relative to drag-start cursor (physical screen px)
        float startOffsetX{ 0.0f };
        float startOffsetY{ 0.0f };
        float width{ 84.0f };
        float height{ 96.0f };
        std::shared_ptr<DecodedThumbnail> thumbnail;
    };

    // macOS Finder-style flocking drag overlay:
    // Shows dragged items in their initial layout (spread out), and once the cursor
    // moves away from the drag origin, smoothly flocks/stacks them together under the
    // cursor with a crisp count badge showing the full selection count.
    class DragFlockOverlay
    {
    public:
        static DragFlockOverlay& Instance();

        void Start(
            HWND ownerHwnd,
            POINT startCursorScreen,
            std::vector<DragFlockItem> items,
            int totalCount,
            bool isListMode,
            bool isDarkTheme,
            float dpiScale);

        void Stop();
        bool IsActive() const noexcept { return m_active; }

    private:
        DragFlockOverlay() = default;
        ~DragFlockOverlay();

        void EnsureWindowClass();
        void EnsureD2D();
        void ReleaseSurface();
        void EnsureSurface(int width, int height);
        void RenderFrame();
        void OnTimerTick();

        static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

        struct RuntimeItem
        {
            DragFlockItem spec;
            float stackOffsetX{ 0.0f };
            float stackOffsetY{ 0.0f };
            float stackAngleDeg{ 0.0f };
            int stackRank{ 0 };
            winrt::com_ptr<ID2D1Bitmap> bitmap;
        };

        HWND m_hwnd{ nullptr };
        HWND m_ownerHwnd{ nullptr };
        bool m_classRegistered{ false };
        bool m_active{ false };
        bool m_isListMode{ false };
        bool m_isDarkTheme{ false };
        float m_dpiScale{ 1.0f };
        float m_textFormatScale{ 0.0f };
        int m_totalCount{ 0 };

        POINT m_startCursor{ 0, 0 };
        bool m_flocking{ false };
        float m_flockProgress{ 0.0f };
        float m_visibilityAlpha{ 1.0f };
        uint64_t m_lastTickMs{ 0 };

        std::vector<RuntimeItem> m_items;

        winrt::com_ptr<ID2D1Factory> m_d2dFactory;
        winrt::com_ptr<IDWriteFactory> m_dwriteFactory;
        winrt::com_ptr<IDWriteTextFormat> m_labelFormat;
        winrt::com_ptr<IDWriteTextFormat> m_badgeFormat;
        winrt::com_ptr<ID2D1DCRenderTarget> m_dcTarget;

        HDC m_memDC{ nullptr };
        HBITMAP m_dib{ nullptr };
        HBITMAP m_oldBmp{ nullptr };
        void* m_dibBits{ nullptr };
        int m_surfaceW{ 0 };
        int m_surfaceH{ 0 };
    };
}
