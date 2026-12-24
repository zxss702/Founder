#pragma once
#include <string>
#include <functional>
#include <memory>
#include <atomic>
#include <thread>
#include <mutex>
#include <optional>
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include "PreviewHost.h"
#include "ThumbnailCache.h"

namespace FounderCore
{
    class QuickLookWin32
    {
    public:
        QuickLookWin32();
        ~QuickLookWin32();

        void ShowForPath(
            std::wstring const& filePath,
            std::function<void(int)> onStepCallback,
            std::function<void()> onClosedCallback,
            std::optional<RECT> originRect = std::nullopt);

        void UpdatePath(std::wstring const& filePath);
        void CloseWithAnimation();
        void DestroyImmediate();
        bool IsOpen() const { return m_hwnd != nullptr && IsWindow(m_hwnd); }
        HWND Hwnd() const { return m_hwnd; }

    private:
        enum class HitButton
        {
            None,
            OpenWith,
            Share,
            MaxRestore,
            Close
        };

        enum class ContentMode
        {
            Image,
            Video,
            Folder,
            Text,
            ShellPreview,
            GenericFile
        };

        static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
        LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

        bool EnsureWindowCreated(int x, int y, int widthPx, int heightPx);
        void ApplyDwmFluentChrome();
        bool ReadSystemDarkMode() const;
        void EnsureD2DResources();
        void EnsureBackBuffer(int widthPx, int heightPx);
        void DiscardD2DResources();
        void RebuildContentBitmap();

        void LoadContent(std::wstring const& filePath, bool computeTargetRect);
        RECT ComputeCenteredTargetRect(int targetWDip, int targetHDip, POINT anchorPt) const;
        void CancelFolderStats();
        void SetLayeredMode(bool enabled, BYTE alpha = 255);
        void StartAnimation(bool opening);
        void StepAnimation();

        void UpdateButtonRects(float widthDip, float heightDip);
        HitButton HitTestButton(float xDip, float yDip) const;
        void Paint(HDC paintDc);
        void LayoutPreviewChild();

        HWND m_hwnd{ nullptr };
        HWND m_previewHostHwnd{ nullptr };
        UINT m_dpi{ 96 };
        bool m_isDark{ false };
        bool m_isMaximized{ false };

        std::wstring m_filePath;
        std::wstring m_displayName;
        std::wstring m_openWithLabel;
        std::wstring m_metaKind;
        std::wstring m_metaSize;
        std::wstring m_metaModified;
        std::wstring m_metaCreated;
        std::wstring m_textContent;
        bool m_isDirectory{ false };
        ContentMode m_mode{ ContentMode::GenericFile };

        float m_textScrollY{ 0.0f };
        float m_textMaxScrollY{ 0.0f };

        std::shared_ptr<DecodedThumbnail> m_decodedVisual;
        PreviewHost m_previewHost;

        // Async folder stats
        std::shared_ptr<std::atomic<bool>> m_statsCancel;
        std::wstring m_folderStatsLine;
        std::mutex m_statsMutex;

        // Callbacks
        std::function<void(int)> m_onStep;
        std::function<void()> m_onClosed;

        // Titlebar button rects (in DIPs)
        D2D1_RECT_F m_rcOpenWith{};
        D2D1_RECT_F m_rcShare{};
        D2D1_RECT_F m_rcMaxRestore{};
        D2D1_RECT_F m_rcClose{};
        HitButton m_hoverBtn{ HitButton::None };
        HitButton m_pressedBtn{ HitButton::None };
        bool m_trackingMouse{ false };

        // True zoom-from-icon-rect open & close animation
        bool m_hasOriginRect{ false };
        RECT m_originRect{};
        RECT m_targetRect{};
        RECT m_animStartRect{};
        RECT m_animEndRect{};
        bool m_animating{ false };
        bool m_animOpening{ true };
        uint64_t m_animStartTick{ 0 };
        double m_animDurationMs{ 180.0 };
        bool m_isLayered{ false };

        // Direct2D / DirectWrite / 32-bit premultiplied DIB backbuffer (for real DWM Mica)
        winrt::com_ptr<ID2D1Factory> m_d2dFactory;
        winrt::com_ptr<IDWriteFactory> m_dwriteFactory;
        winrt::com_ptr<ID2D1DCRenderTarget> m_dcRt;
        winrt::com_ptr<ID2D1Bitmap> m_contentBitmap;
        HDC m_memDc{ nullptr };
        HBITMAP m_dibBmp{ nullptr };
        HGDIOBJ m_oldBmp{ nullptr };
        int m_dibW{ 0 };
        int m_dibH{ 0 };

        winrt::com_ptr<IDWriteTextFormat> m_tfTitle;
        winrt::com_ptr<IDWriteTextFormat> m_tfButton;
        winrt::com_ptr<IDWriteTextFormat> m_tfGlyph;
        winrt::com_ptr<IDWriteTextFormat> m_tfCaptionGlyph;
        winrt::com_ptr<IDWriteTextFormat> m_tfHeading;
        winrt::com_ptr<IDWriteTextFormat> m_tfMeta;
        winrt::com_ptr<IDWriteTextFormat> m_tfMono;
    };
}
