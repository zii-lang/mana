#pragma once

#include <Z/Mana/Check/TypedTree.hpp>
#include <Z/Mana/Collect/Resolution.hpp>
#include <Z/Mana/Context.hpp>
#include <Z/Zaban/Langs/ZLang/ParsedFile.hpp>

namespace Z::Mana::Check {
    /** @brief Infers and checks the types in `main.z`.
     *
     * So far this handles literals, `let`, operators, places and assignment.
     * Anything else is reported as DiagnosticCode::Unsupported.
     */
    [[nodiscard]]
    TypedModule check_main(const Zaban::Langs::ZLang::ParsedFile& file,
                           const Collect::Resolution& names, Context& context);
}  // namespace Z::Mana::Check
