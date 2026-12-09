#pragma once
#include <stop_token>
#include <string_view>

namespace album
{
    // Verify XML structure and bound recursive SVG work before invoking LunaSVG.
    void validateSvg(std::string_view xml, std::stop_token stop);
}
