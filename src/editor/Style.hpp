// SPDX-License-Identifier: MS-PL
#pragma once

#include <string>

namespace CNA::Studio::Editor
{
    /** @brief The editor's style sheet, dark or light, as an address CNAUI loads. */
    [[nodiscard]] std::string styleSheet(bool light);
}
