#pragma once

#include "data_management.hpp"

#include "imgui.h"
#include "ui/binder/binder.hpp"

namespace getero
{
    struct Config
    {
        declare_variable( bool, espRect, false );

        declare_variable( bool, uiEnableGlowLogo, true );
        declare_variable( bool, uiEnableGlowMain, true );

        std::vector< alice::BindBool > espRectBinds { };
    };
} // namespace getero