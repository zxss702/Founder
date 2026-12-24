#pragma once
#include "App.xaml.g.h"

namespace winrt::Founder::implementation
{
    struct App : AppT<App>
    {
        App();
        void OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&);
    };
}
