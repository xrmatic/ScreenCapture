// App.xaml.h
#pragma once
#include "App.xaml.g.h"
#include "pch.h"

namespace winrt::ScreenCapture::implementation
{
    class App : public AppT<App>
    {
    public:
        App();

        void OnLaunched(
            winrt::Microsoft::UI::Xaml::LaunchActivatedEventArgs const&) override;

        // Power-efficiency: handle Suspend / Resume for Microsoft Store
        void OnSuspending(
            winrt::Windows::Foundation::IInspectable const& sender,
            winrt::Windows::ApplicationModel::SuspendingEventArgs const& e);

        void OnResuming(
            winrt::Windows::Foundation::IInspectable const& sender,
            winrt::Windows::Foundation::IInspectable const& e);

    private:
        winrt::Microsoft::UI::Xaml::Window m_window{ nullptr };
    };
}

namespace winrt::ScreenCapture::factory_implementation
{
    struct App : AppT<App, implementation::App> {};
}
