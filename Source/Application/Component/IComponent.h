#pragma once

#include <concepts>

namespace SasamiEngine::Application
{
    class IComponent
    {
    public:
        virtual ~IComponent() = default;
    };

    template<typename T>
    concept ComponentType = std::derived_from<T, IComponent>;
}
namespace SasamiEngine { using namespace Application; }
