// App.xaml.cpp – WinUI 3 Application entry point
#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;

namespace winrt::ScreenCapture::implementation
{
    App::App()
    {
        // Hook suspend/resume for Store power-efficiency
        Suspending({ this, &App::OnSuspending });
        Resuming({ this, &App::OnResuming });

#ifdef _DEBUG
        // In Debug builds, show unhandled exceptions in a dialog
        UnhandledException(
            [](IInspectable const&, UnhandledExceptionEventArgs const& e)
            {
                if (IsDebuggerPresent())
                {
                    auto errorMessage = e.Message();
                    __debugbreak();
                }
            });
#endif
    }

    void App::OnLaunched(LaunchActivatedEventArgs const&)
    {
        m_window = make<ScreenCapture::implementation::MainWindow>();
        m_window.Activate();
    }

    void App::OnSuspending(
        IInspectable const& /*sender*/,
        winrt::Windows::ApplicationModel::SuspendingEventArgs const& e)
    {
        // Acquire a deferral to perform async work on suspend
        auto deferral = e.SuspendingOperation().GetDeferral();

        // Release GPU resources to free memory for other apps
        // (CaptureManager will be notified via the window)
        deferral.Complete();
    }

    void App::OnResuming(
        IInspectable const& /*sender*/,
        IInspectable const& /*e*/)
    {
        // Re-initialise any resources released during suspend
        // (CaptureManager re-init is handled lazily on next capture)
    }
}
