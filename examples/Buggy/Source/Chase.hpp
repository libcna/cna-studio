#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @brief Follows an entity from behind and above, as if on a rubber band. */
class Chase final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Chase>& type);

    CNA::Gameplay::EntityRef target;
    float distance = 7.0f;
    float height = 2.8f;
    float quickness = 4.0f;

protected:
    void onLateUpdate(float elapsed) override;
};
