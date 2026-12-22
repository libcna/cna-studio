// SPDX-License-Identifier: MS-PL
/**
 * @file StudioHostRenderer.cpp
 * @brief Which CNA renderer this binary was compiled against.
 */

#include "CNA/Studio/UiRenderer/StudioHostRenderer.hpp"

#include "CNA/GraphicsRendererSelection.hpp"
#include "CNA/GraphicsRendererType.hpp"

namespace CNA::Studio
{
    std::string studioHostCnaRendererName()
    {
        // One executable can hold several renderers, so this is a question for run time: the one the
        // device took, or before there is a device the one it will ask for.
        using Selection = CNA::GraphicsRendererSelection;
        return std::string{CNA::getGraphicsRendererName(Selection::IsLatched() ? Selection::GetActive() : Selection::GetSelected())};
    }
} // namespace CNA::Studio
