// OverlayWindow.cpp
// Transparent layered-window overlay with Direct2D marching-ants selection
// and a magnifying-glass loupe for precision region picking.
#include "pch.h"
#include "OverlayWindow.h"

namespace ScreenCapture
{

// ================================================================
//  Construction / destruction
// ================================================================
OverlayWindow::OverlayWindow() = default;

OverlayWindow::~OverlayWindow()
{
    if (m_timerId)
    {
        KillTimer(m_hwnd, m_timerId);
        m_timerId = 0;
    }
    DiscardDirect2D();
    if (m_hwnd) DestroyWindow(m_hwnd);
}

// ================================================================
//  Create
// ================================================================
bool OverlayWindow::Create(HINSTANCE hInstance)
{
    // Register window class once
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = kClassName;
    wc.hCursor       = LoadCursor(nullptr, IDC_CROSS);
    wc.hbrBackground = nullptr;
    RegisterClassExW(&wc); // ok if it was already registered

    // Virtual screen dimensions (all monitors)
    m_vsLeft   = GetSystemMetrics(SM_XVIRTUALSCREEN);
    m_vsTop    = GetSystemMetrics(SM_YVIRTUALSCREEN);
    m_vsWidth  = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    m_vsHeight = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kClassName,
        L"ScreenCapture Overlay",
        WS_POPUP,
        m_vsLeft, m_vsTop, m_vsWidth, m_vsHeight,
        nullptr, nullptr, hInstance,
        static_cast<LPVOID>(this));

    if (!m_hwnd) return false;

    // Make the layered window visible but with full alpha pass-through by
    // default; we draw with D2D on a non-per-pixel-alpha RenderTarget and
    // use SetLayeredWindowAttributes for the overall window transparency.
    SetLayeredWindowAttributes(m_hwnd, 0, 255, LWA_ALPHA);

    // Get DPI for the overlay window
    m_dpiScale = static_cast<float>(GetDpiForWindow(m_hwnd)) / 96.0f;

    return InitialiseDirect2D();
}

// ================================================================
//  Show / Hide
// ================================================================
void OverlayWindow::Show()
{
    m_selecting  = false;
    m_hasRegion  = false;
    m_dashOffset = 0.0f;

    // Refresh virtual-screen size in case displays changed
    m_vsLeft   = GetSystemMetrics(SM_XVIRTUALSCREEN);
    m_vsTop    = GetSystemMetrics(SM_YVIRTUALSCREEN);
    m_vsWidth  = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    m_vsHeight = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    ShowWindow(m_hwnd, SW_SHOWNA);
    SetForegroundWindow(m_hwnd);

    // Start animation timer
    m_timerId = SetTimer(m_hwnd, 1, kAnimTimerMs, nullptr);
}

void OverlayWindow::Hide()
{
    if (m_timerId) { KillTimer(m_hwnd, m_timerId); m_timerId = 0; }
    ShowWindow(m_hwnd, SW_HIDE);
}

// ================================================================
//  Window procedure
// ================================================================
LRESULT CALLBACK OverlayWindow::WndProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) noexcept
{
    OverlayWindow* self = nullptr;

    if (msg == WM_NCCREATE)
    {
        auto cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<OverlayWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    }
    else
    {
        self = reinterpret_cast<OverlayWindow*>(
            GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) return self->HandleMessage(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT OverlayWindow::HandleMessage(
    UINT msg, WPARAM wParam, LPARAM lParam) noexcept
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        BeginPaint(m_hwnd, &ps);
        Render();
        EndPaint(m_hwnd, &ps);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1; // handled by D2D

    case WM_LBUTTONDOWN:
    {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        // Convert to screen coords (overlay covers virtual screen)
        pt.x += m_vsLeft;
        pt.y += m_vsTop;
        OnLButtonDown(pt);
        SetCapture(m_hwnd);
        return 0;
    }

    case WM_MOUSEMOVE:
    {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        pt.x += m_vsLeft;
        pt.y += m_vsTop;
        OnMouseMove(pt);
        return 0;
    }

    case WM_LBUTTONUP:
    {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        pt.x += m_vsLeft;
        pt.y += m_vsTop;
        ReleaseCapture();
        OnLButtonUp(pt);
        return 0;
    }

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE)
        {
            Hide();
            if (m_cancelCb) m_cancelCb();
        }
        return 0;

    case WM_TIMER:
        AnimateDashOffset();
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;

    case WM_SIZE:
        // Recreate render target on resize
        if (m_renderTarget)
        {
            D2D1_SIZE_U newSize{
                LOWORD(lParam), HIWORD(lParam) };
            m_renderTarget->Resize(newSize);
        }
        return 0;

    case WM_DESTROY:
        if (m_timerId) { KillTimer(m_hwnd, m_timerId); m_timerId = 0; }
        DiscardDirect2D();
        m_hwnd = nullptr;
        return 0;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

// ================================================================
//  Direct2D initialisation
// ================================================================
bool OverlayWindow::InitialiseDirect2D()
{
    // D2D factory
    winrt::check_hresult(D2D1CreateFactory(
        D2D1_FACTORY_TYPE_SINGLE_THREADED,
        m_d2dFactory.put()));

    // HwndRenderTarget covering the full overlay
    RECT rc{};
    GetClientRect(m_hwnd, &rc);

    D2D1_RENDER_TARGET_PROPERTIES rtProps =
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(
                DXGI_FORMAT_B8G8R8A8_UNORM,
                D2D1_ALPHA_MODE_PREMULTIPLIED));

    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps =
        D2D1::HwndRenderTargetProperties(
            m_hwnd,
            D2D1::SizeU(rc.right, rc.bottom));

    winrt::check_hresult(m_d2dFactory->CreateHwndRenderTarget(
        rtProps, hwndProps, m_renderTarget.put()));

    // Brushes
    winrt::check_hresult(m_renderTarget->CreateSolidColorBrush(
        D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.45f),  m_dimBrush.put()));
    winrt::check_hresult(m_renderTarget->CreateSolidColorBrush(
        D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f),   m_whiteBrush.put()));
    winrt::check_hresult(m_renderTarget->CreateSolidColorBrush(
        D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f),   m_blackBrush.put()));
    winrt::check_hresult(m_renderTarget->CreateSolidColorBrush(
        D2D1::ColorF(0.1f, 0.6f, 1.0f, 1.0f),   m_loupeBorderBrush.put()));

    // Selection brush (same dim colour but acts as a "fill" for corners)
    winrt::check_hresult(m_renderTarget->CreateSolidColorBrush(
        D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f),   m_selBrush.put()));

    // Marching-ants stroke style (custom dash pattern)
    float dashes[]  = { 6.0f, 4.0f };
    D2D1_STROKE_STYLE_PROPERTIES ssProps =
        D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
            D2D1_LINE_JOIN_MITER, 10.0f,
            D2D1_DASH_STYLE_CUSTOM,
            0.0f);  // dashOffset animated at runtime

    winrt::check_hresult(m_d2dFactory->CreateStrokeStyle(
        ssProps, dashes, ARRAYSIZE(dashes), m_marchingStroke.put()));

    // DWrite factory + text format for instructions
    winrt::check_hresult(DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory3),
        reinterpret_cast<IUnknown**>(m_dwriteFactory.put())));

    winrt::check_hresult(m_dwriteFactory->CreateTextFormat(
        L"Segoe UI", nullptr,
        DWRITE_FONT_WEIGHT_REGULAR,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        18.0f, L"en-US",
        m_textFormat.put()));
    m_textFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    m_textFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    return true;
}

void OverlayWindow::DiscardDirect2D()
{
    m_marchingStroke  = nullptr;
    m_dimBrush        = nullptr;
    m_selBrush        = nullptr;
    m_whiteBrush      = nullptr;
    m_blackBrush      = nullptr;
    m_loupeBorderBrush= nullptr;
    m_loupeBitmap     = nullptr;
    m_textFormat      = nullptr;
    m_dwriteFactory   = nullptr;
    m_renderTarget    = nullptr;
    m_d2dFactory      = nullptr;
}

// ================================================================
//  Rendering
// ================================================================
void OverlayWindow::Render()
{
    if (!m_renderTarget) return;

    m_renderTarget->BeginDraw();

    // 1. Background dim
    RenderBackground();

    // 2. Selection rect + marching ants
    if (m_selecting || m_hasRegion)
        RenderSelection();

    // 3. Loupe
    RenderLoupe();

    // 4. Instruction text (only before first drag)
    if (!m_selecting && !m_hasRegion)
        RenderInstructions();

    HRESULT hr = m_renderTarget->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET)
    {
        DiscardDirect2D();
        InitialiseDirect2D();
    }
}

void OverlayWindow::RenderBackground()
{
    auto size = m_renderTarget->GetSize();
    D2D1_RECT_F full{ 0.0f, 0.0f, size.width, size.height };
    m_renderTarget->FillRectangle(full, m_dimBrush.get());
}

void OverlayWindow::RenderSelection()
{
    auto selRect = SelectionDIPRect();
    if (selRect.right <= selRect.left || selRect.bottom <= selRect.top)
        return;

    // Clear the selected region (punch a "hole" in the dim overlay)
    m_renderTarget->PushAxisAlignedClip(selRect, D2D1_ANTIALIAS_MODE_ALIASED);
    m_renderTarget->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    m_renderTarget->PopAxisAlignedClip();

    // Recreate stroke style with the animated offset each frame
    winrt::com_ptr<ID2D1StrokeStyle> animStroke;
    float dashes[] = { 6.0f, 4.0f };
    D2D1_STROKE_STYLE_PROPERTIES ssProps =
        D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
            D2D1_LINE_JOIN_MITER, 10.0f,
            D2D1_DASH_STYLE_CUSTOM,
            m_dashOffset);

    m_d2dFactory->CreateStrokeStyle(ssProps, dashes, 2, animStroke.put());

    // White outer border (marching ants)
    m_renderTarget->DrawRectangle(selRect, m_whiteBrush.get(), 2.0f, animStroke.get());

    // Black inner shadow border (shifts by one dash cycle for contrast)
    D2D1_STROKE_STYLE_PROPERTIES ssProps2 = ssProps;
    ssProps2.dashOffset = m_dashOffset + 5.0f;
    winrt::com_ptr<ID2D1StrokeStyle> animStroke2;
    m_d2dFactory->CreateStrokeStyle(ssProps2, dashes, 2, animStroke2.put());
    m_renderTarget->DrawRectangle(selRect, m_blackBrush.get(), 1.0f, animStroke2.get());

    // Size label (WxH) below the selection
    RECT sRect = SelectionScreenRect();
    int w = sRect.right  - sRect.left;
    int h = sRect.bottom - sRect.top;

    std::wstring label = std::format(L"{} × {}", w, h);
    D2D1_RECT_F labelRect{
        selRect.left,
        selRect.bottom + 4.0f,
        selRect.right,
        selRect.bottom + 28.0f };

    m_renderTarget->DrawText(
        label.c_str(), static_cast<UINT32>(label.size()),
        m_textFormat.get(), labelRect,
        m_whiteBrush.get());
}

void OverlayWindow::RenderLoupe()
{
    if (!m_screenshotBitmap) return;

    // Show loupe only while the mouse hasn't been released
    if (!m_selecting && !m_hasRegion) return;

    // Position loupe near cursor, ensuring it stays on screen
    POINT cursorScreen = m_currentPt;
    D2D1_POINT_2F cursorDIP = ScreenToDIP(cursorScreen);

    float lx = cursorDIP.x + 20.0f;
    float ly = cursorDIP.y + 20.0f;

    auto rtSize = m_renderTarget->GetSize();
    // Flip if near right / bottom edge
    if (lx + kLoupeRadius * 2 > rtSize.width)  lx = cursorDIP.x - kLoupeRadius * 2 - 20.0f;
    if (ly + kLoupeRadius * 2 > rtSize.height) ly = cursorDIP.y - kLoupeRadius * 2 - 20.0f;

    D2D1_ELLIPSE loupeEllipse{
        { lx + kLoupeRadius, ly + kLoupeRadius },
        kLoupeRadius, kLoupeRadius };

    // Build source rect in screenshot bitmap coords
    float srcHalfW = kLoupeRadius / kLoupeMagnify;
    float srcHalfH = kLoupeRadius / kLoupeMagnify;

    auto bmpSize = m_screenshotBitmap->GetSize();
    float srcLeft   = std::max(0.0f, cursorDIP.x - srcHalfW);
    float srcTop    = std::max(0.0f, cursorDIP.y - srcHalfH);
    float srcRight  = std::min(bmpSize.width,  cursorDIP.x + srcHalfW);
    float srcBottom = std::min(bmpSize.height, cursorDIP.y + srcHalfH);

    D2D1_RECT_F dstRect{
        lx, ly,
        lx + kLoupeRadius * 2,
        ly + kLoupeRadius * 2 };

    D2D1_RECT_F srcRect{ srcLeft, srcTop, srcRight, srcBottom };

    // Clip to circular region
    winrt::com_ptr<ID2D1EllipseGeometry> clipGeom;
    m_d2dFactory->CreateEllipseGeometry(loupeEllipse, clipGeom.put());
    winrt::com_ptr<ID2D1Layer> layer;
    m_renderTarget->CreateLayer(nullptr, layer.put());
    m_renderTarget->PushLayer(
        D2D1::LayerParameters(D2D1::InfiniteRect(), clipGeom.get()),
        layer.get());

    m_renderTarget->DrawBitmap(
        m_screenshotBitmap.get(), dstRect, 1.0f,
        D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR, srcRect);

    m_renderTarget->PopLayer();

    // Loupe border
    m_renderTarget->DrawEllipse(loupeEllipse, m_loupeBorderBrush.get(), 2.0f);

    // Crosshair lines in the loupe centre
    float cx = lx + kLoupeRadius;
    float cy = ly + kLoupeRadius;
    m_renderTarget->DrawLine(
        { cx - 8.0f, cy }, { cx + 8.0f, cy }, m_loupeBorderBrush.get(), 1.0f);
    m_renderTarget->DrawLine(
        { cx, cy - 8.0f }, { cx, cy + 8.0f }, m_loupeBorderBrush.get(), 1.0f);
}

void OverlayWindow::RenderInstructions()
{
    auto rtSize = m_renderTarget->GetSize();
    D2D1_RECT_F rect{ 0, rtSize.height * 0.4f, rtSize.width, rtSize.height * 0.6f };
    static const std::wstring kMsg =
        L"Click and drag to select a region\nPress Esc to cancel";
    m_renderTarget->DrawText(
        kMsg.c_str(), static_cast<UINT32>(kMsg.size()),
        m_textFormat.get(), rect, m_whiteBrush.get());
}

void OverlayWindow::AnimateDashOffset()
{
    m_dashOffset += 0.5f;
    if (m_dashOffset > 10.0f) m_dashOffset -= 10.0f;
}

// ================================================================
//  Mouse handlers
// ================================================================
void OverlayWindow::OnLButtonDown(POINT pt)
{
    m_startPt   = pt;
    m_currentPt = pt;
    m_selecting = true;
    m_hasRegion = false;
}

void OverlayWindow::OnMouseMove(POINT pt)
{
    m_currentPt = pt;
    if (m_selecting)
    {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void OverlayWindow::OnLButtonUp(POINT pt)
{
    m_currentPt = pt;
    m_selecting = false;

    RECT sel = SelectionScreenRect();
    int w = sel.right  - sel.left;
    int h = sel.bottom - sel.top;

    if (w < 4 || h < 4)
    {
        // Too small – treat as cancel
        m_hasRegion = false;
        Hide();
        if (m_cancelCb) m_cancelCb();
        return;
    }

    m_hasRegion = true;
    Hide();
    if (m_selectionCb) m_selectionCb(sel);
}

// ================================================================
//  Coordinate helpers
// ================================================================
D2D1_POINT_2F OverlayWindow::ScreenToDIP(POINT pt) const noexcept
{
    return {
        static_cast<float>(pt.x - m_vsLeft) / m_dpiScale,
        static_cast<float>(pt.y - m_vsTop)  / m_dpiScale
    };
}

D2D1_RECT_F OverlayWindow::SelectionDIPRect() const noexcept
{
    D2D1_POINT_2F a = ScreenToDIP(m_startPt);
    D2D1_POINT_2F b = ScreenToDIP(m_currentPt);
    return {
        std::min(a.x, b.x),
        std::min(a.y, b.y),
        std::max(a.x, b.x),
        std::max(a.y, b.y)
    };
}

RECT OverlayWindow::SelectionScreenRect() const noexcept
{
    return {
        std::min(m_startPt.x,   m_currentPt.x),
        std::min(m_startPt.y,   m_currentPt.y),
        std::max(m_startPt.x,   m_currentPt.x),
        std::max(m_startPt.y,   m_currentPt.y)
    };
}

} // namespace ScreenCapture
