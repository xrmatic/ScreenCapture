// OverlayWindow.h
// Win32 layered-window overlay with a Direct2D rendering surface.
// Provides "marching ants" selection, a magnifying-glass loupe,
// and DPI-aware coordinate handling.
#pragma once
#include "pch.h"

namespace ScreenCapture
{
    // Fired when the user finishes selecting a region.
    // Coordinates are in virtual-screen space (multi-monitor aware).
    using SelectionCallback = std::function<void(RECT)>;

    // Fired when the user presses Escape (cancel).
    using CancelCallback = std::function<void()>;

    // ---------------------------------------------------------------
    // OverlayWindow
    // ---------------------------------------------------------------
    class OverlayWindow
    {
    public:
        OverlayWindow();
        ~OverlayWindow();

        // Create the overlay HWND (spans the virtual screen / all monitors).
        bool Create(HINSTANCE hInstance);

        // Show / hide the overlay.
        void Show();
        void Hide();

        // Register result callbacks.
        void SetSelectionCallback(SelectionCallback cb) { m_selectionCb = std::move(cb); }
        void SetCancelCallback(CancelCallback cb)       { m_cancelCb    = std::move(cb); }

        HWND GetHwnd() const noexcept { return m_hwnd; }

    private:
        // ---------- Win32 window boilerplate ----------
        static constexpr const wchar_t* kClassName = L"SC_OverlayWindow";

        static LRESULT CALLBACK WndProc(
            HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept;

        LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) noexcept;

        // ---------- Direct2D initialisation ----------
        bool InitialiseDirect2D();
        void DiscardDirect2D();

        // ---------- Rendering ----------
        void Render();
        void RenderBackground();     // semi-transparent dim
        void RenderSelection();      // clear hole + marching-ants border
        void RenderLoupe();          // magnifying-glass at cursor
        void RenderInstructions();   // overlay text (first frame)
        void AnimateDashOffset();    // advance marching-ants phase

        // ---------- Mouse handling ----------
        void OnLButtonDown(POINT pt);
        void OnMouseMove(POINT pt);
        void OnLButtonUp(POINT pt);

        // ---------- Coordinate helpers ----------
        // Convert POINT (screen) to D2D1_POINT_2F (local DIP space)
        D2D1_POINT_2F ScreenToDIP(POINT pt) const noexcept;
        // Current selection as D2D1_RECT_F
        D2D1_RECT_F SelectionDIPRect() const noexcept;
        // Current selection as RECT (screen pixels)
        RECT SelectionScreenRect() const noexcept;

        // ---------- Data members ----------
        HWND m_hwnd = nullptr;

        // Virtual-screen geometry (covers all monitors)
        int m_vsLeft   = 0;
        int m_vsTop    = 0;
        int m_vsWidth  = 0;
        int m_vsHeight = 0;

        // DPI of the overlay window
        float m_dpiScale = 1.0f;

        // D2D resources
        winrt::com_ptr<ID2D1Factory3>        m_d2dFactory;
        winrt::com_ptr<ID2D1HwndRenderTarget> m_renderTarget;
        winrt::com_ptr<ID2D1SolidColorBrush> m_dimBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> m_selBrush;        // selection clear
        winrt::com_ptr<ID2D1SolidColorBrush> m_whiteBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> m_blackBrush;
        winrt::com_ptr<ID2D1SolidColorBrush> m_loupeBorderBrush;
        winrt::com_ptr<ID2D1StrokeStyle>     m_marchingStroke;
        winrt::com_ptr<IDWriteFactory3>       m_dwriteFactory;
        winrt::com_ptr<IDWriteTextFormat>     m_textFormat;

        // Selection state
        bool   m_selecting  = false;
        bool   m_hasRegion  = false;
        POINT  m_startPt{}; // screen coords
        POINT  m_currentPt{};

        // Marching-ants animation
        float  m_dashOffset   = 0.0f;
        UINT_PTR m_timerId    = 0;

        // Loupe (magnifier) – captures a screenshot of the area around
        // the cursor and renders it scaled up.
        winrt::com_ptr<ID2D1Bitmap> m_loupeBitmap;

        // Callbacks
        SelectionCallback m_selectionCb;
        CancelCallback    m_cancelCb;

        // Reference to the full-screen captured screenshot bitmap
        // (provided externally so the loupe can show actual content)
        winrt::com_ptr<ID2D1Bitmap> m_screenshotBitmap;

        // Timer period (ms) for marching-ants animation
        static constexpr UINT kAnimTimerMs = 30;
        // Loupe size in pixels (overlay-local)
        static constexpr float kLoupeRadius = 80.0f;
        static constexpr float kLoupeMagnify = 4.0f;
    };

} // namespace ScreenCapture
