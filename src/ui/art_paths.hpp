#pragma once

#include <filesystem>
#include <string>
#include <system_error>

namespace pat::ui::detail {

/// RmlUi resolves inline image decorators and SVG sources against the document URL.
/// The document may be a hot-reload copy on a different drive from the assets.
inline std::string relative_dir(const std::filesystem::path& dir, const std::filesystem::path& document) {
    std::error_code ec;
    const auto target = std::filesystem::absolute(dir);
    const auto path =
        std::filesystem::relative(target, std::filesystem::absolute(document).parent_path(), ec);
    return ec || path.empty() ? target.generic_string() : path.generic_string();
}

}  // namespace pat::ui::detail
