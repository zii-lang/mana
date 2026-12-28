#include <Z/Mana/Check/Checker.hpp>

#include "ModuleChecker.hpp"

namespace Z::Mana::Check {
    TypedModule check_main(const Zaban::Langs::ZLang::ParsedFile& file,
                           const Collect::Resolution& names, Context& context) {
        return ModuleChecker(file, names, context).run();
    }
}  // namespace Z::Mana::Check
