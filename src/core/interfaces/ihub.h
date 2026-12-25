#pragma once

#include "utility/thread_checker.h"

namespace AqualinkAutomate::Interfaces
{

    class IHub
    {
    public:
        IHub() = default;
        virtual ~IHub() = default;

    protected:
        // Hubs have no locks: they are used only on the thread that creates them.
        Utility::ThreadChecker m_ThreadChecker;
    };

}
// namespace AqualinkAutomate::Interfaces
