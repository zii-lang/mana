#pragma once

#include <Z/Mana/Collect/Resolution.hpp>
#include <Z/Mana/Context.hpp>
#include <Z/Zaban/Langs/ZLang/ParsedFile.hpp>

namespace Z::Mana::Collect {
    /** @brief Declares and looks up every name in `main.z`.
     *
     * The result points into the syntax tree of `file`.
     */
    [[nodiscard]]
    Resolution resolve_main(const Zaban::Langs::ZLang::ParsedFile& file,
                            Context&                               context);
}  // namespace Z::Mana::Collect
